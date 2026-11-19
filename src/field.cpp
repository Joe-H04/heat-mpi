// field.cpp -- initial conditions, boundary conditions and the exact solution of test V
#include "common.hpp"

#include <cmath>

namespace {
const double PI = std::acos(-1.0);
}

bool is_boundary(int i, int j, int N)
{
    return i == 0 || i == N || j == 0 || j == N;
}

// Dirichlet values on the edges of the plate
double boundary_value(char test_case, int i, int j, int N)
{
    (void)i;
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
        return std::sin(PI * (i * h)) * std::sin(PI * (j * h));
    }
    return 0.0;                             // cases 1 and 2: cold plate
}

// Exact solution of test V: sin(pi x) sin(pi y) exp(-2 pi^2 t)
double exact_V(double x, double y, double t)
{
    return std::sin(PI * x) * std::sin(PI * y) * std::exp(-2.0 * PI * PI * t);
}

void init_field(const Params& p, std::vector<double>& u)
{
    const int N = p.N;
    const int nx = N + 1;
    u.assign(static_cast<std::size_t>(nx) * nx, 0.0);
    for (int j = 0; j <= N; ++j)
        for (int i = 0; i <= N; ++i)
            u[idx(i, j, nx)] = is_boundary(i, j, N)
                                   ? boundary_value(p.test_case, i, j, N)
                                   : initial_value(p.test_case, i, j, N);
}
