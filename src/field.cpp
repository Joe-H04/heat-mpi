// field.cpp -- initial conditions, boundary conditions and the exact solution of test V
//
// The three test cases (all on the unit square, alpha = 1):
//   case 1: cold plate (u = 0), all four edges held at u = 1
//   case 2: cold plate, top and bottom edges at u = 1, left and right at u = 0
//   test V: u(x,y,0) = sin(pi x) sin(pi y), edges at 0; exact solution known,
//           used to measure the error and the order of convergence
// Every version (serial, strips, blocks) fills its arrays with THESE functions,
// so all versions start from exactly the same numbers.
#include "common.hpp"

#include <cmath>

namespace {
const double PI = std::acos(-1.0);          // pi to full double precision
}

// A node is on the boundary if it lies on one of the four edges of the plate
bool is_boundary(int i, int j, int N)
{
    return i == 0 || i == N || j == 0 || j == N;
}

// Dirichlet values on the edges of the plate. They are written once and never
// updated: the time loops only touch interior nodes.
double boundary_value(char test_case, int i, int j, int N)
{
    (void)i;                                // not needed: no case depends on i
    switch (test_case) {
    case '1':                               // all four edges hot
        return 1.0;
    case '2':                               // top and bottom hot (corners included),
        return (j == 0 || j == N) ? 1.0 : 0.0; // left and right cold
    default:                                // 'V': u = 0 on all edges
        return 0.0;
    }
}

// Initial value at an interior node
double initial_value(char test_case, int i, int j, int N)
{
    if (test_case == 'V') {
        const double h = 1.0 / N;
        return std::sin(PI * (i * h)) * std::sin(PI * (j * h));   // x = i h, y = j h
    }
    return 0.0;                             // cases 1 and 2: cold plate
}

// Exact solution of test V: sin(pi x) sin(pi y) exp(-2 pi^2 t).
// Why: sin(pi x) sin(pi y) is an eigenfunction of the Laplacian with eigenvalue
// -2 pi^2, so with alpha = 1 the mode simply decays like exp(-2 pi^2 t); it is
// also 0 on every edge, matching the boundary condition.
double exact_V(double x, double y, double t)
{
    return std::sin(PI * x) * std::sin(PI * y) * std::exp(-2.0 * PI * PI * t);
}

// Fill the whole (N+1)x(N+1) grid: boundary values on the edges, initial values inside
void init_field(const Params& p, std::vector<double>& u)
{
    const int N = p.N;
    const int nx = N + 1;                   // nodes per row, boundary included
    u.assign(static_cast<std::size_t>(nx) * nx, 0.0);
    for (int j = 0; j <= N; ++j)
        for (int i = 0; i <= N; ++i)
            u[idx(i, j, nx)] = is_boundary(i, j, N)
                                   ? boundary_value(p.test_case, i, j, N)
                                   : initial_value(p.test_case, i, j, N);
}
