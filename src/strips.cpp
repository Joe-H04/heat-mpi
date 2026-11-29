// strips.cpp -- 1D strip decomposition (--decomp strips, Part 2)
//
// The N-1 interior rows (j = 1 .. N-1) are split into P contiguous strips.
// Rank 0 owns the bottom strip, rank P-1 the top one. Each rank stores its own
// rows plus one ghost row below and one above:
//
//   local row k = nloc+1   ghost row  (copy of the rank above's bottom row,
//                                      or the plate's top edge j = N on rank P-1)
//   local rows k = 1..nloc owned rows (global rows j0 .. j0+nloc-1)
//   local row k = 0        ghost row  (copy of the rank below's top row,
//                                      or the plate's bottom edge j = 0 on rank 0)
//
// Local row k is global row j = j0 - 1 + k. Rows are contiguous, so each halo
// row is sent as one message of N+1 doubles straight from the array.
#include "common.hpp"

#include <mpi.h>

#include <algorithm>
#include <utility>
#include <vector>

void strip_rows(int N, int P, int rank, int& first_row, int& row_count)
{
    const int M = N - 1;                    // interior rows
    const int base = M / P;
    const int extra = M % P;                // the first `extra` ranks get one more row
    row_count = base + (rank < extra ? 1 : 0);
    first_row = 1 + rank * base + std::min(rank, extra);
}

Timing run_strips(const Params& p, std::vector<double>& u, bool gather, Snapshots& snap)
{
    int rank = 0, P = 1;
    MPI_Comm_rank(MPI_COMM_WORLD, &rank);
    MPI_Comm_size(MPI_COMM_WORLD, &P);

    const int N = p.N;
    const int nx = N + 1;                   // values per row
    const double r = p.r_eff;

    int j0 = 0, nloc = 0;
    strip_rows(N, P, rank, j0, nloc);

    // Neighbours; MPI_PROC_NULL at the plate's edges, so every rank runs the
    // same code: a send to / receive from MPI_PROC_NULL does nothing.
    const int up = (rank + 1 < P) ? rank + 1 : MPI_PROC_NULL;   // owns the rows above
    const int down = (rank > 0) ? rank - 1 : MPI_PROC_NULL;     // owns the rows below

    // Local arrays: nloc owned rows + 2 ghost rows, both time levels.
    // Filled from the same functions as the serial version; on ranks 0 and P-1
    // the outer ghost row is the plate's boundary row and is never changed.
    std::vector<double> u_old(static_cast<std::size_t>(nloc + 2) * nx);
    for (int k = 0; k <= nloc + 1; ++k) {
        const int j = j0 - 1 + k;
        for (int i = 0; i <= N; ++i)
            u_old[idx(i, k, nx)] = is_boundary(i, j, N)
                                       ? boundary_value(p.test_case, i, j, N)
                                       : initial_value(p.test_case, i, j, N);
    }
    std::vector<double> u_new = u_old;

    // Rank 0 assembles the full field (collective): each rank's owned rows go
    // straight to their place in the (N+1)x(N+1) array; rows 0 and N are the boundary.
    auto assemble = [&](std::vector<double>& full) {
        std::vector<int> counts, displs;
        if (rank == 0) {
            counts.resize(P);
            displs.resize(P);
            for (int q = 0; q < P; ++q) {
                int jq = 0, nq = 0;
                strip_rows(N, P, q, jq, nq);
                counts[q] = nq * nx;
                displs[q] = jq * nx;
            }
            full.assign(static_cast<std::size_t>(nx) * nx, 0.0);
            for (int i = 0; i <= N; ++i) {
                full[idx(i, 0, nx)] = boundary_value(p.test_case, i, 0, N);
                full[idx(i, N, nx)] = boundary_value(p.test_case, i, N, N);
            }
        }
        MPI_Gatherv(&u_old[idx(0, 1, nx)], nloc * nx, MPI_DOUBLE,
                    rank == 0 ? full.data() : nullptr, counts.data(), displs.data(), MPI_DOUBLE,
                    0, MPI_COMM_WORLD);
    };

    // write the snapshots due after n steps (live demo only; not timed)
    std::vector<double> frame;
    auto take_snapshots = [&](long n) {
        while (snap.due(n)) {
            const double ts = MPI_Wtime();
            assemble(frame);
            if (rank == 0) std::fwrite(frame.data(), sizeof(double), frame.size(), snap.file);
            snap.seconds += MPI_Wtime() - ts;
            ++snap.next;
        }
    };

    double t_comp = 0.0, t_comm = 0.0;
    MPI_Barrier(MPI_COMM_WORLD);
    const double t_start = MPI_Wtime();

    for (long s = 0; s < p.steps; ++s) {
        take_snapshots(s);
        const double t0 = MPI_Wtime();

        // Halo exchange, as two shifts so that all ranks exchange at the same time:
        // 1) every rank sends its top owned row up and receives its bottom ghost row from below
        MPI_Sendrecv(&u_old[idx(0, nloc, nx)], nx, MPI_DOUBLE, up, 0,
                     &u_old[idx(0, 0, nx)], nx, MPI_DOUBLE, down, 0,
                     MPI_COMM_WORLD, MPI_STATUS_IGNORE);
        // 2) every rank sends its bottom owned row down and receives its top ghost row from above
        MPI_Sendrecv(&u_old[idx(0, 1, nx)], nx, MPI_DOUBLE, down, 1,
                     &u_old[idx(0, nloc + 1, nx)], nx, MPI_DOUBLE, up, 1,
                     MPI_COMM_WORLD, MPI_STATUS_IGNORE);

        const double t1 = MPI_Wtime();

        // Same update, same operand order as the serial version -> identical results
        for (int k = 1; k <= nloc; ++k) {
            for (int i = 1; i < N; ++i) {
                u_new[idx(i, k, nx)] = stencil(u_old[idx(i, k, nx)],
                                               u_old[idx(i - 1, k, nx)],
                                               u_old[idx(i + 1, k, nx)],
                                               u_old[idx(i, k - 1, nx)],
                                               u_old[idx(i, k + 1, nx)], r);
            }
        }
        std::swap(u_old, u_new);

        const double t2 = MPI_Wtime();
        t_comm += t1 - t0;
        t_comp += t2 - t1;
    }
    take_snapshots(p.steps);
    const double t_total = MPI_Wtime() - t_start - snap.seconds;

    // Report the maximum over ranks of each time
    const double mine[3] = {t_total, t_comp, t_comm};
    double worst[3] = {0.0, 0.0, 0.0};
    MPI_Reduce(mine, worst, 3, MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD);

    // Rank 0 assembles the final field
    if (gather) assemble(u);

    Timing t;
    t.total = worst[0];
    t.comp = worst[1];
    t.comm = worst[2];
    return t;
}
