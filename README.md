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
| `--snap`, `--frames` | live demo: write F+1 snapshots of the field to a file (not timed), plus `<file>.json` | `--snap s.snap --frames 60` |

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
| `scripts/check_decomp.sh [strips\|blocks]` | runs serial and the parallel version for cases 1, 2, V, several N and P = 1–4, and checks with `cmp` that the field files are bit-for-bit identical (set `MPIRUN` to run across the cluster; see the script's header) |
| `scripts/compare_fields.py a.bin b.bin` | largest difference between two field files |
| `scripts/perf_runs.py` | Part 4: all performance runs (baseline, strong and weak scaling, 3 repeats), resumable, raw lines in `results/perf/runs.csv` |
| `scripts/perf_analyze.py` | Part 4: medians, spread, speed-up, efficiency, communication share, performance model, plots → `results/perf/` |
| `scripts/convergence.py [exe] [r]` | Task 7.2 convergence study on test V → `results/convergence.csv`, `results/convergence.png` |
| `scripts/plot_field.py file.bin N [out.png]` | heat map of a field file |
| `scripts/fit_pingpong.py results/pp_*.csv` | latency t_s and bandwidth from the ping-pong runs |

## Code layout

| File | Contents |
|---|---|
| `src/common.hpp` | parameters, the indexing function `idx`, the update `stencil` (shared by every decomposition) |
| `src/field.cpp` | initial and boundary conditions of cases 1, 2 and V, exact solution of V |
| `src/serial.cpp` | serial time loop with two swapped arrays |
| `src/strips.cpp` | 1D strip decomposition: halo exchange with `MPI_Sendrecv`, `MPI_Gatherv` of the result |
| `src/blocks.cpp` | 2D block decomposition: Cartesian process grid, rows and `MPI_Type_vector` columns, gather of the blocks |
| `src/main.cpp` | command line, stability check, output, summary line |
| `pingpong.cpp`, `hello.cpp` | Part 0 programs |

## 1D strip decomposition (`--decomp strips`)

- The N−1 interior rows are split into P contiguous strips; when N−1 is not
  divisible by P, the first (N−1) mod P ranks get one extra row. Rank 0 owns the
  bottom strip, rank P−1 the top one. P may be at most N−1.
- Each rank stores its rows plus a ghost row below and above (local array of
  nlocal+2 rows of N+1 values). On ranks 0 and P−1 the outer ghost row is the
  plate's boundary row.
- Every step starts with the halo exchange, two `MPI_Sendrecv` shifts:
  (1) send the top owned row up, receive the bottom ghost row from below;
  (2) send the bottom owned row down, receive the top ghost row from above.
  The neighbours outside the plate are `MPI_PROC_NULL`, so every rank runs the same code.
- Each row is one message of N+1 doubles sent straight from the array (no packing).
- Exchange and computation are timed separately; the summary line reports the
  maximum over ranks of each (`MPI_Reduce` with `MPI_MAX`).
- Rank 0 assembles the field with `MPI_Gatherv` (only when `--out` is given or
  for test V) and writes the same file as the serial version.
- All versions call the same `stencil()` function, so the output is bit-for-bit
  identical to serial (`scripts/check_decomp.sh strips`).

## 2D block decomposition (`--decomp blocks`)

- The P processes form a Py × Px grid chosen by `MPI_Dims_create` (Py ≥ Px; e.g.
  4 → 2×2, 6 → 3×2, 8 → 4×2), built with `MPI_Cart_create` (non-periodic, no
  reordering, so rank 0 stays rank 0). Neighbours come from `MPI_Cart_shift`;
  at the plate's edges they are `MPI_PROC_NULL`.
- Interior rows are split among the Py process rows and interior columns among
  the Px process columns, with the same rule as the strips.
- Each block has a ghost layer on all four sides: (ny+2) rows of (nx+2) values.
- Halo exchange each step, four `MPI_Sendrecv` shifts: rows up and down (rows are
  contiguous, sent directly), then columns right and left with a derived datatype
  `MPI_Type_vector(ny, 1, nx+2, MPI_DOUBLE)` (no hand-made buffer).
- Corner ghost values are never exchanged: the 5-point stencil only reads the
  four direct neighbours.
- For the output, each rank packs its block, rank 0 gathers them with
  `MPI_Gatherv` and places each block in the full field. The file is bit-for-bit
  identical to serial (`scripts/check_decomp.sh blocks`).
- The summary line gives the grid as `Py=… Px=…`.

## Performance study (Part 4)

Run from `~/heat` on heat-mac, with heat-mac first in `~/hosts`, laptops plugged
in, heavy applications closed, nothing else running in the VMs:

```bash
python3 scripts/perf_runs.py --quick        # 1-minute smoke test (results/perf_quick)
python3 scripts/perf_runs.py                # the full study (hours); Ctrl+C and rerun to resume
python3 scripts/perf_analyze.py             # tables, model and plots in results/perf/
```

- Every run uses case 2, `--steps 500`, `--r 0.24`, and is repeated 3 times;
  tables report the median and the spread ((max − min) / median).
- Strong scaling: N = 512, 2048, 8192, P = 1 … 8, strips and blocks,
  `--map-by node` (round robin over the VMs) and `--map-by slot` (fill each VM first).
- Weak scaling: about 1024 × 1024 nodes per process, N = 1024·√P.
- The summary line of every run records the machines it ran on (`hosts=`),
  which the model uses.
- The model (Task 8.2): time per step = (nodes of the largest block) × (time per
  node of the slowest VM taking part, from the baseline) + Σ over messages
  (t_s + 8·m·t_w) with t_s, t_w of the slowest link taking part (ping-pong).

## Live demo

On heat-mac, as `mpi`, from `~/heat` (heat-mac first in `~/hosts`, `heat` rebuilt on every VM):

```bash
scripts/demo.sh                                   # cases 1 and 2, N = 128, T = 0.1, P = 8, strips, map-by node
scripts/demo.sh --N 256 --P 6 --decomp blocks --map slot
```

For each case the script runs the solver on the cluster with snapshots, runs it again on
one process and checks with `cmp` that the final fields are bit-identical, and draws the
plate in the terminal (`scripts/show_field.py`). It then serves `demo/` on port 8000:
open the printed `http://192.168.x.x:8000/` address on the Mac to see the 3D view
(`demo/index.html`, WebGL with three.js bundled in `demo/vendor/`, no internet needed).
The browser only draws the snapshot files; all computation happens on the cluster.

## Other files

| File | Contents |
|---|---|
| `membw.cpp` | memory bandwidth of a VM (STREAM-style copy and triad): `g++ -O2 -fopenmp -o membw membw.cpp && ./membw` |
| `scripts/tasks_numeric.py` | numerical experiments of background-notes Tasks 3.2(c), 3.5 and 4.1 |
| `docs/background_solutions.tex`, `.pdf` | solutions to the background-notes Tasks |
