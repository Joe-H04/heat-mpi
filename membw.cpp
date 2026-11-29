// membw.cpp -- memory bandwidth of this VM (STREAM-style copy and triad)
//
// build:  g++ -O2 -fopenmp -o membw membw.cpp
// run:    ./membw            (uses all vCPUs; OMP_NUM_THREADS=1 ./membw for one core)
//
// Three arrays of 20 million doubles (160 MB each) are far larger than any cache,
// so the result is the bandwidth of main memory. Best of 10 repetitions.
//
// Why it matters: the heat stencil does 7 flops per node but moves at least
// 16 bytes (read u_old, write u_new), so it is MEMORY-BOUND. The best possible
// time per node is about 16 B / bandwidth, e.g. 0.16 ns on heat-mac (100 GB/s)
// and 0.84 ns on heat-win1 (19 GB/s) -- which is why heat-win1 is the slowest VM.
#include <omp.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>

int main()
{
    const long n = 20'000'000;
    std::vector<double> a(n), b(n), c(n);
#pragma omp parallel for                    // first touch by the same threads that use the data later
    for (long i = 0; i < n; ++i) { a[i] = 1.0; b[i] = 2.0; c[i] = 0.0; }

    double best_copy = 1e30, best_triad = 1e30;
    for (int rep = 0; rep < 10; ++rep) {
        auto t0 = std::chrono::steady_clock::now();
#pragma omp parallel for
        for (long i = 0; i < n; ++i) c[i] = a[i];                 // copy: 16 bytes per element
        auto t1 = std::chrono::steady_clock::now();
#pragma omp parallel for
        for (long i = 0; i < n; ++i) a[i] = b[i] + 3.0 * c[i];    // triad: 24 bytes per element
        auto t2 = std::chrono::steady_clock::now();
        best_copy = std::min(best_copy, std::chrono::duration<double>(t1 - t0).count());
        best_triad = std::min(best_triad, std::chrono::duration<double>(t2 - t1).count());
    }
    const double copy_gbs = 16.0 * n / best_copy / 1e9;
    const double triad_gbs = 24.0 * n / best_triad / 1e9;
    std::printf("threads=%d copy=%.1f GB/s triad=%.1f GB/s (check %.1f)\n",
                omp_get_max_threads(), copy_gbs, triad_gbs, a[n / 2]);
    return 0;
}
