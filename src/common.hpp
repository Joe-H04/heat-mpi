// common.hpp -- shared definitions for every decomposition (serial, strips, blocks)
#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Stability limit of the explicit 2D scheme with dx = dy = h (Task 6.3): r <= 1/4
constexpr double R_MAX = 0.25;

struct Params {
    char test_case = '1';          // '1', '2' or 'V'
    int N = 64;                    // number of intervals per direction
    double r = 0.2;                // requested r = alpha*dt/h^2 (alpha = 1)
    double T = -1.0;               // final time, if --T was given
    long steps = -1;               // number of steps, if --steps was given
    std::string out;               // output file for the final field ("" = none)
    std::string decomp = "serial"; // serial, strips or blocks
    bool force = false;            // run even if r is unstable (only for Task 6.7)

    // derived in main()
    double h = 0.0;                // grid spacing 1/N
    double dt = 0.0;               // time step actually used
    double r_eff = 0.0;            // r actually used = dt/h^2
};

// The single indexing function: node (i, j) in a row-major array whose rows
// (lines of constant y) have nx entries. i varies fastest.
inline std::size_t idx(int i, int j, int nx)
{
    return static_cast<std::size_t>(j) * static_cast<std::size_t>(nx)
         + static_cast<std::size_t>(i);
}

// The explicit update at one interior node (Task 5.2), with
// c = u(i,j), w = u(i-1,j), e = u(i+1,j), s = u(i,j-1), n = u(i,j+1).
// Every decomposition calls this same function, so every version performs the
// same operations in the same order -> bit-for-bit identical results.
inline double stencil(double c, double w, double e, double s, double n, double r)
{
    return c + r * (w + e + s + n - 4.0 * c);
}

// field.cpp
bool is_boundary(int i, int j, int N);
double boundary_value(char test_case, int i, int j, int N);
double initial_value(char test_case, int i, int j, int N);
double exact_V(double x, double y, double t);
void init_field(const Params& p, std::vector<double>& u); // full (N+1)x(N+1) grid

// Times of the time-stepping loop, in seconds (for parallel runs: maximum over ranks)
struct Timing {
    double total = 0.0; // whole loop
    double comp = 0.0;  // computing the update
    double comm = 0.0;  // halo exchange
};

// serial.cpp: runs the time loop and leaves the final (N+1)x(N+1) field in u
Timing run_serial(const Params& p, std::vector<double>& u);

// strips.cpp: 1D strip decomposition (Part 2). If gather is true, rank 0 receives
// the final (N+1)x(N+1) field in u. The returned times are valid on rank 0.
Timing run_strips(const Params& p, std::vector<double>& u, bool gather);

// blocks.cpp: 2D block decomposition (Part 3); same contract as run_strips
Timing run_blocks(const Params& p, std::vector<double>& u, bool gather);

// blocks.cpp: process grid Py x Px chosen by MPI_Dims_create (Py >= Px)
void block_dims(int P, int& Py, int& Px);

// strips.cpp: interior rows owned by `rank` when the N-1 interior rows are split
// among P processes (the first (N-1) mod P ranks get one extra row)
void strip_rows(int N, int P, int rank, int& first_row, int& row_count);
