// common.hpp -- shared definitions for every decomposition (serial, strips, blocks)
//
// Everything that must be IDENTICAL in all versions lives here: the parameters,
// the indexing of the grid and the update formula. Keeping one copy is what makes
// the parallel results bit-for-bit equal to the serial ones.
#pragma once

#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

// Stability limit of the explicit 2D scheme with dx = dy = h (Task 6.3): r <= 1/4.
// Why 1/4: von Neumann analysis gives the amplification factor
//   G = 1 - 4r (sin^2(theta/2) + sin^2(phi/2)).
// The worst mode is the checkerboard (theta = phi = pi), where G = 1 - 8r;
// |G| <= 1 needs 1 - 8r >= -1, i.e. r <= 1/4. (In 1D the limit is 1/2.)
constexpr double R_MAX = 0.25;

// All run parameters, filled from the command line in main.cpp (parse()).
struct Params {
    char test_case = '1';          // '1', '2' or 'V'
    int N = 64;                    // number of intervals per direction: h = 1/N,
                                   // (N+1) x (N+1) nodes, (N-1) x (N-1) unknowns inside
    double r = 0.2;                // requested r = alpha*dt/h^2 (we use alpha = 1)
    double T = -1.0;               // final time, if --T was given
    long steps = -1;               // number of steps, if --steps was given
    std::string out;               // output file for the final field ("" = none)
    std::string decomp = "serial"; // serial, strips or blocks
    bool force = false;            // run even if r is unstable (only for Task 6.7)
    std::string snap;              // live demo: file for snapshots ("" = none)
    int frames = 0;                // live demo: number of snapshot intervals

    // derived in main() from N, r and T/steps
    double h = 0.0;                // grid spacing 1/N
    double dt = 0.0;               // time step actually used
    double r_eff = 0.0;            // r actually used = dt/h^2 (<= requested r)
};

// The single indexing function: node (i, j) in a ROW-MAJOR array whose rows
// (lines of constant y) have nx entries; i (the x index) varies fastest.
//   -> a row (fixed j) is contiguous in memory: strips can send it as one block;
//   -> a column (fixed i) is NOT contiguous: its values are nx apart, which is why
//      blocks.cpp needs an MPI_Type_vector to send columns.
// size_t: at N = 8192 the array has 67 million entries, so j*nx must not be an int.
inline std::size_t idx(int i, int j, int nx)
{
    return static_cast<std::size_t>(j) * static_cast<std::size_t>(nx)
         + static_cast<std::size_t>(i);
}

// The explicit update at one interior node (FTCS, Task 5.2):
//   u_new(i,j) = u(i,j) + r * (u(i-1,j) + u(i+1,j) + u(i,j-1) + u(i,j+1) - 4 u(i,j))
// with c = u(i,j), w = u(i-1,j), e = u(i+1,j), s = u(i,j-1), n = u(i,j+1).
// It comes from a forward difference in time and central differences in x and y;
// truncation error O(dt) + O(h^2). Cost: 7 floating-point operations per node.
//
// Every decomposition calls THIS function with the operands in THIS order.
// Floating-point addition is not associative, so a different order could change
// the last bit; with one shared function every version does exactly the same
// operations -> bit-for-bit identical results (checked with cmp).
inline double stencil(double c, double w, double e, double s, double n, double r)
{
    return c + r * (w + e + s + n - 4.0 * c);
}

// field.cpp: boundary values, initial values and the exact solution of test V
bool is_boundary(int i, int j, int N);
double boundary_value(char test_case, int i, int j, int N);
double initial_value(char test_case, int i, int j, int N);
double exact_V(double x, double y, double t);
void init_field(const Params& p, std::vector<double>& u); // full (N+1)x(N+1) grid

// Snapshots for the live demo (--snap FILE --frames F): the full field after
// steps floor(k*steps/F), k = 0..F, is appended to FILE by rank 0, as raw
// little-endian doubles. Gathering them is collective (every rank takes part);
// the time it takes is subtracted from the reported times. With frames = 0
// nothing is done, so normal and timing runs are not affected.
struct Snapshots {
    std::FILE* file = nullptr;     // open on rank 0 only
    int frames = 0;
    long steps = 0;
    int next = 0;                  // index k of the next frame to write
    double seconds = 0.0;          // time spent on snapshots on this rank

    // true if the field after n steps is the next frame. Every rank computes the
    // same answer from the same numbers, so all ranks join the collective gather
    // together (otherwise the program would hang).
    bool due(long n) const
    {
        return frames > 0 && next <= frames
               && static_cast<long long>(next) * steps / frames == n;
    }
};

// Times of the time-stepping loop, in seconds. For parallel runs these are the
// MAXIMUM over ranks: the slowest rank decides how long the run takes.
struct Timing {
    double total = 0.0; // whole loop
    double comp = 0.0;  // computing the update (stencil loop + swap)
    double comm = 0.0;  // halo exchange (includes WAITING for slower neighbours)

    // this rank's own times (not the maximum), for the per-rank bars of the demo
    double my_total = 0.0, my_comp = 0.0, my_comm = 0.0;
};

// serial.cpp: runs the time loop and leaves the final (N+1)x(N+1) field in u
Timing run_serial(const Params& p, std::vector<double>& u, Snapshots& snap);

// strips.cpp: 1D strip decomposition (Part 2). If gather is true, rank 0 receives
// the final (N+1)x(N+1) field in u. The returned times are valid on rank 0.
Timing run_strips(const Params& p, std::vector<double>& u, bool gather, Snapshots& snap);

// blocks.cpp: 2D block decomposition (Part 3); same contract as run_strips
Timing run_blocks(const Params& p, std::vector<double>& u, bool gather, Snapshots& snap);

// blocks.cpp: process grid Py x Px chosen by MPI_Dims_create (Py >= Px)
void block_dims(int P, int& Py, int& Px);

// strips.cpp: interior rows owned by `rank` when the N-1 interior rows are split
// among P processes (the first (N-1) mod P ranks get one extra row).
// Also used by blocks.cpp, once for the rows and once for the columns.
void strip_rows(int N, int P, int rank, int& first_row, int& row_count);
