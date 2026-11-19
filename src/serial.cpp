// serial.cpp -- the serial reference solver (--decomp serial)
#include "common.hpp"

#include <mpi.h>

#include <utility>
#include <vector>

Timing run_serial(const Params& p, std::vector<double>& u)
{
    const int N = p.N;
    const int nx = N + 1;
    const double r = p.r_eff;

    // Two time levels; boundary values are set in both and never updated.
    std::vector<double> u_old;
    init_field(p, u_old);
    std::vector<double> u_new = u_old;

    const double t0 = MPI_Wtime();
    for (long n = 0; n < p.steps; ++n) {
        for (int j = 1; j < N; ++j) {
            for (int i = 1; i < N; ++i) {
                u_new[idx(i, j, nx)] = stencil(u_old[idx(i, j, nx)],
                                               u_old[idx(i - 1, j, nx)],
                                               u_old[idx(i + 1, j, nx)],
                                               u_old[idx(i, j - 1, nx)],
                                               u_old[idx(i, j + 1, nx)], r);
            }
        }
        std::swap(u_old, u_new);            // swap the two levels, no copy
    }
    const double t_loop = MPI_Wtime() - t0;

    u = std::move(u_old);                   // after the last swap u_old holds the newest level

    Timing t;
    t.total = t_loop;
    t.comp = t_loop;
    t.comm = 0.0;
    return t;
}
