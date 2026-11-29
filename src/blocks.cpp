// blocks.cpp -- 2D block decomposition (--decomp blocks, Part 3)
//
// The P processes form a Py x Px Cartesian grid (MPI_Dims_create, MPI_Cart_create,
// non-periodic). Dimension 0 of the grid is y (rows j), dimension 1 is x (columns i).
// The N-1 interior rows are split among the Py process rows and the N-1 interior
// columns among the Px process columns, as evenly as possible (same rule as strips).
//
// Each rank stores its block of ny x nx interior nodes plus one ghost layer on each
// side: a local array of (ny+2) rows of (nx+2) values. Local node (a, k) is global
// node (i, j) = (i0 - 1 + a, j0 - 1 + k). On blocks at the plate's edge the ghost
// layer outside the plate holds the boundary values, which never change.
//
// Halo exchange each step, four MPI_Sendrecv shifts:
//   rows    (contiguous)              : up, then down
//   columns (MPI_Type_vector, stride) : right, then left
// Corner ghost values are never exchanged: the 5-point stencil does not use them.
#include "common.hpp"

#include <mpi.h>

#include <utility>
#include <vector>

void block_dims(int P, int& Py, int& Px)
{
    int dims[2] = {0, 0};
    MPI_Dims_create(P, 2, dims);            // dims[0] >= dims[1]
    Py = dims[0];
    Px = dims[1];
}

Timing run_blocks(const Params& p, std::vector<double>& u, bool gather, Snapshots& snap)
{
    int P = 1;
    MPI_Comm_size(MPI_COMM_WORLD, &P);

    // ---- process grid ----
    int Py = 1, Px = 1;
    block_dims(P, Py, Px);
    int dims[2] = {Py, Px};
    int periods[2] = {0, 0};                // non-periodic: plate edges are MPI_PROC_NULL
    MPI_Comm cart;
    MPI_Cart_create(MPI_COMM_WORLD, 2, dims, periods, 0 /* no reorder: rank 0 stays rank 0 */, &cart);

    int rank = 0;
    MPI_Comm_rank(cart, &rank);
    int coords[2] = {0, 0};                 // coords[0] = process row (y), coords[1] = process column (x)
    MPI_Cart_coords(cart, rank, 2, coords);

    int down = MPI_PROC_NULL, up = MPI_PROC_NULL, left = MPI_PROC_NULL, right = MPI_PROC_NULL;
    MPI_Cart_shift(cart, 0, 1, &down, &up);       // y direction
    MPI_Cart_shift(cart, 1, 1, &left, &right);    // x direction

    // ---- my block ----
    const int N = p.N;
    const double r = p.r_eff;
    int j0 = 0, ny = 0, i0 = 0, nx = 0;
    strip_rows(N, Py, coords[0], j0, ny);   // interior rows j0 .. j0+ny-1
    strip_rows(N, Px, coords[1], i0, nx);   // interior columns i0 .. i0+nx-1
    const int lx = nx + 2;                  // local row length, ghost columns included

    std::vector<double> u_old(static_cast<std::size_t>(ny + 2) * lx);
    for (int k = 0; k <= ny + 1; ++k) {
        const int j = j0 - 1 + k;
        for (int a = 0; a <= nx + 1; ++a) {
            const int i = i0 - 1 + a;
            u_old[idx(a, k, lx)] = is_boundary(i, j, N)
                                       ? boundary_value(p.test_case, i, j, N)
                                       : initial_value(p.test_case, i, j, N);
        }
    }
    std::vector<double> u_new = u_old;

    // A column of my block: ny values, one per row, lx apart in memory
    MPI_Datatype column;
    MPI_Type_vector(ny, 1, lx, MPI_DOUBLE, &column);
    MPI_Type_commit(&column);

    // ---- assemble the full field on rank 0 (collective) ----
    // A block is not contiguous in the global array, so every rank packs its
    // owned nodes row by row, rank 0 gathers the packed blocks with MPI_Gatherv
    // and copies each one to its place.
    auto assemble = [&](std::vector<double>& full) {
        std::vector<double> mine_packed(static_cast<std::size_t>(nx) * ny);
        for (int k = 1; k <= ny; ++k)
            for (int a = 1; a <= nx; ++a)
                mine_packed[static_cast<std::size_t>(k - 1) * nx + (a - 1)] = u_old[idx(a, k, lx)];

        std::vector<int> counts, displs;
        std::vector<double> all;
        if (rank == 0) {
            counts.resize(P);
            displs.resize(P);
            int offset = 0;
            for (int q = 0; q < P; ++q) {
                int c[2];
                MPI_Cart_coords(cart, q, 2, c);
                int jq, nyq, iq, nxq;
                strip_rows(N, Py, c[0], jq, nyq);
                strip_rows(N, Px, c[1], iq, nxq);
                counts[q] = nxq * nyq;
                displs[q] = offset;
                offset += counts[q];
            }
            all.resize(static_cast<std::size_t>(offset));
        }
        MPI_Gatherv(mine_packed.data(), nx * ny, MPI_DOUBLE,
                    rank == 0 ? all.data() : nullptr, counts.data(), displs.data(), MPI_DOUBLE,
                    0, cart);

        if (rank == 0) {
            const int gx = N + 1;
            init_field(p, full);            // boundary values (interior is overwritten below)
            for (int q = 0; q < P; ++q) {
                int c[2];
                MPI_Cart_coords(cart, q, 2, c);
                int jq, nyq, iq, nxq;
                strip_rows(N, Py, c[0], jq, nyq);
                strip_rows(N, Px, c[1], iq, nxq);
                const double* src = all.data() + displs[q];
                for (int k = 0; k < nyq; ++k)
                    for (int a = 0; a < nxq; ++a)
                        full[idx(iq + a, jq + k, gx)] = src[static_cast<std::size_t>(k) * nxq + a];
            }
        }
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
    MPI_Barrier(cart);
    const double t_start = MPI_Wtime();

    for (long s = 0; s < p.steps; ++s) {
        take_snapshots(s);
        const double t0 = MPI_Wtime();

        // rows: my top owned row up / bottom ghost row from below
        MPI_Sendrecv(&u_old[idx(1, ny, lx)], nx, MPI_DOUBLE, up, 0,
                     &u_old[idx(1, 0, lx)], nx, MPI_DOUBLE, down, 0, cart, MPI_STATUS_IGNORE);
        //       my bottom owned row down / top ghost row from above
        MPI_Sendrecv(&u_old[idx(1, 1, lx)], nx, MPI_DOUBLE, down, 1,
                     &u_old[idx(1, ny + 1, lx)], nx, MPI_DOUBLE, up, 1, cart, MPI_STATUS_IGNORE);
        // columns: my rightmost owned column right / left ghost column from the left
        MPI_Sendrecv(&u_old[idx(nx, 1, lx)], 1, column, right, 2,
                     &u_old[idx(0, 1, lx)], 1, column, left, 2, cart, MPI_STATUS_IGNORE);
        //          my leftmost owned column left / right ghost column from the right
        MPI_Sendrecv(&u_old[idx(1, 1, lx)], 1, column, left, 3,
                     &u_old[idx(nx + 1, 1, lx)], 1, column, right, 3, cart, MPI_STATUS_IGNORE);

        const double t1 = MPI_Wtime();

        // Same update, same operand order as the serial version -> identical results
        for (int k = 1; k <= ny; ++k) {
            for (int a = 1; a <= nx; ++a) {
                u_new[idx(a, k, lx)] = stencil(u_old[idx(a, k, lx)],
                                               u_old[idx(a - 1, k, lx)],
                                               u_old[idx(a + 1, k, lx)],
                                               u_old[idx(a, k - 1, lx)],
                                               u_old[idx(a, k + 1, lx)], r);
            }
        }
        std::swap(u_old, u_new);

        const double t2 = MPI_Wtime();
        t_comm += t1 - t0;
        t_comp += t2 - t1;
    }
    take_snapshots(p.steps);
    const double t_total = MPI_Wtime() - t_start - snap.seconds;

    const double mine[3] = {t_total, t_comp, t_comm};
    double worst[3] = {0.0, 0.0, 0.0};
    MPI_Reduce(mine, worst, 3, MPI_DOUBLE, MPI_MAX, 0, cart);

    // ---- assemble the final field on rank 0 ----
    if (gather) assemble(u);

    MPI_Type_free(&column);
    MPI_Comm_free(&cart);

    Timing t;
    t.total = worst[0];
    t.comp = worst[1];
    t.comm = worst[2];
    return t;
}
