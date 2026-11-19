# heat-mpi — Parallel 2D heat diffusion with MPI over Tailscale

Explicit finite-difference solver for u_t = u_xx + u_yy on the unit square
(alpha = 1), on an N x N grid of intervals (h = 1/N).

## Build

On every VM, from the repository root (same path on every VM):

```bash
cmake -S . -B build && cmake --build build
```

This builds `build/heat` with `-O2 -ffp-contract=off` (identical results on
x86-64 and ARM64).

## Run

On one VM (serial reference):

```bash
./build/heat --case 2 --N 512 --r 0.24 --steps 500 --out u.bin
```

On the cluster (parallel versions, Parts 2 and 3):

```bash
mpirun --hostfile ~/hosts -np 8 \
  --mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 --mca btl tcp,self \
  ./build/heat --decomp strips --case 2 --N 2048 --r 0.24 --steps 500
```

## Options

| Option | Meaning | Example |
|---|---|---|
| `--case` | `1` (four hot edges), `2` (hot top and bottom), `V` (verification test) | `--case 2` |
| `--N` | number of intervals per direction | `--N 1024` |
| `--r` | alpha·dt/h²; refused if above the stability limit 0.25 | `--r 0.2` |
| `--T` | final time; dt is chosen so T/dt is an integer and r is not exceeded | `--T 0.05` |
| `--steps` | fixed number of steps instead of `--T` (dt = r·h²) | `--steps 500` |
| `--out` | output file for the final field (optional) | `--out u.bin` |
| `--decomp` | `serial` (default), `strips`, `blocks` | `--decomp blocks` |
| `--force` | run even with an unstable r (only for the Task 6.7 experiment) | |

Exactly one of `--T` and `--steps` must be given.

### Output

- **Field file** (`--out`): the full (N+1)×(N+1) grid, boundary included, as raw
  little-endian doubles in row-major order (row j is the line y = y_j, i varies
  fastest). No header.
- **Standard output**: one `key=value` summary line, for example
  `decomp=serial P=1 case=V N=64 steps=1024 r=0.2 dt=4.882813e-05 T=0.05 t_total=0.0030 t_comp=0.0030 t_comm=0.0 err_inf=1.03e-04 err_l2=5.17e-05`
  (`err_inf` and `err_l2` only for test V). Times cover the time-stepping loop only.

## Scripts

| Script | What it does |
|---|---|
| `scripts/convergence.py [exe] [r]` | Task 7.2 convergence study on test V → `results/convergence.csv`, `results/convergence.png` |
| `scripts/plot_field.py file.bin N [out.png]` | heat map of a field file |
| `scripts/fit_pingpong.py results/pp_*.csv` | latency t_s and bandwidth from the ping-pong runs |

## Code layout

| File | Contents |
|---|---|
| `src/common.hpp` | parameters, the indexing function `idx`, the update `stencil` (shared by every decomposition) |
| `src/field.cpp` | initial and boundary conditions of cases 1, 2 and V, exact solution of V |
| `src/serial.cpp` | serial time loop with two swapped arrays |
| `src/main.cpp` | command line, stability check, output, summary line |
| `pingpong.cpp`, `hello.cpp` | Part 0 programs |
