// serial.cpp -- the serial reference solver (--decomp serial)
//
// This is the reference every parallel version is compared with (bit for bit).
// One time step = apply the stencil at every interior node, then swap the levels.
#include "common.hpp"

#include <mpi.h>

#include <utility>
#include <vector>

Timing run_serial(const Params& p, std::vector<double>& u, Snapshots& snap)
{
    const int N = p.N;
    const int nx = N + 1;                   // values per row (boundary included)
    const double r = p.r_eff;               // the r actually used (dt/h^2)

    // Two time levels: u_old = level n (read), u_new = level n+1 (written).
    // An explicit scheme needs only the previous level, so two arrays are enough.
    // Boundary values are set in both and never updated.
    std::vector<double> u_old;
    init_field(p, u_old);
    std::vector<double> u_new = u_old;

    // write the snapshots due after n steps (live demo only; not timed)
    auto take_snapshots = [&](long n) {
        while (snap.due(n)) {
            const double ts = MPI_Wtime();
            std::fwrite(u_old.data(), sizeof(double), u_old.size(), snap.file);
            snap.seconds += MPI_Wtime() - ts;
            ++snap.next;
        }
    };

    const double t0 = MPI_Wtime();          // MPI_Wtime: wall-clock time in seconds
    for (long n = 0; n < p.steps; ++n) {    // ---- one time step ----
        take_snapshots(n);
        // interior only: j and i from 1 to N-1 (0 and N are the fixed edges).
        // Inner loop over i = the contiguous direction -> memory is read in order
        // (cache-friendly). The stencil is memory-bound: ~16 bytes moved per
        // 7 flops, so its speed is set by memory bandwidth, not by the CPU.
        for (int j = 1; j < N; ++j) {
            for (int i = 1; i < N; ++i) {
                u_new[idx(i, j, nx)] = stencil(u_old[idx(i, j, nx)],      // c
                                               u_old[idx(i - 1, j, nx)],  // w
                                               u_old[idx(i + 1, j, nx)],  // e
                                               u_old[idx(i, j - 1, nx)],  // s
                                               u_old[idx(i, j + 1, nx)], r); // n
            }
        }
        std::swap(u_old, u_new);            // swap the two levels: pointer swap, no copy
    }
    take_snapshots(p.steps);
    const double t_loop = MPI_Wtime() - t0 - snap.seconds;  // demo I/O not counted

    u = std::move(u_old);                   // after the last swap u_old holds the newest level

    Timing t;                               // serial: all time is computation
    t.total = t_loop;
    t.comp = t_loop;
    t.comm = 0.0;
    t.my_total = t.total;
    t.my_comp = t.comp;
    t.my_comm = t.comm;
    return t;
}
