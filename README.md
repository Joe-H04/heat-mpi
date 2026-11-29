# heat-mpi — Parallel 2D heat diffusion with MPI over Tailscale
 
**Team:** Joe Houeiss (230435), Kevin Boutros (231291), Rawad El Naameh (232253)
 
**Documents:** [final report](docs/report.pdf) · [2-page summary](docs/summary.pdf) ·
[slides](docs/slides.pdf) · [background-notes solutions](docs/background_solutions.pdf)
 
A C++17 / Open MPI solver for the 2D heat equation, run on a home-made cluster of
three Ubuntu VMs (one ARM64, two x86-64) joined into one private network with Tailscale.
It contains a serial reference solver, a 1D strip and a 2D block decomposition, a
performance study with a model of the run time, and a live demo with a 2D heat-map viewer.
 
**Highlights**
 
- **Correct:** second-order convergence (observed order 2.000), and every parallel run writes
  a field file **bit-identical** to the serial one, including on the mixed ARM + x86 cluster.
- **Fast on one machine:** up to **3.2×** on the 4 cores of one VM.
- **Honest across machines:** with 1.4–3.3 ms of network latency, using several machines only
  pays off for large grids: blocks at N = 8192 reach **1.43×**; below that, about 90 % or more of the
  time goes into the halo exchange. A performance model built from the measured latency,
  bandwidth and compute rate explains when and why.
---
 
## Contents
 
1. [The problem](#1-the-problem)
2. [The cluster](#2-the-cluster)
3. [Build](#3-build)
4. [Run](#4-run)
5. [How the solver works](#5-how-the-solver-works)
6. [Correctness](#6-correctness)
7. [Performance](#7-performance)
8. [Live demo](#8-live-demo)
9. [Repository layout](#9-repository-layout)
10. [Reproducing every result](#10-reproducing-every-result)
11. [Use of AI](#11-use-of-ai)
---
 
## 1. The problem
 
The heat equation u_t = α (u_xx + u_yy) on the unit square, α = 1, on a grid of N × N
intervals (h = 1/N), with the explicit 5-point scheme
 
```
u[i,j]^(n+1) = u[i,j]^n + r · ( u[i-1,j] + u[i+1,j] + u[i,j-1] + u[i,j+1] - 4·u[i,j] )^n,   r = α·Δt / h²
```
 
The scheme is first order in time and second order in space, and stable for **r ≤ 1/4**
(von Neumann analysis; the program refuses larger r).
 
| Case | Initial value | Edges |
|---|---|---|
| `1` | u = 0 | all four edges held at u = 1 |
| `2` | u = 0 | top and bottom (corners included) at u = 1, left and right at u = 0 |
| `V` | sin(πx)·sin(πy) | all edges at 0; exact solution sin(πx)·sin(πy)·e^(−2π²t), used for verification |
 
The derivations (finite differences, truncation error, stability, cost, communication model)
are in [`docs/background_solutions.pdf`](docs/background_solutions.pdf).
 
## 2. The cluster
 
| VM | Host | Arch | vCPUs | RAM | Network |
|---|---|---|---|---|---|
| heat-mac | MacBook Pro (Apple M5) | ARM64 | 4 | 4 GB | Wi-Fi, VM bridged to the LAN |
| heat-win1 | Windows laptop | x86-64 | 2 | 4 GB | Wi-Fi, VM behind NAT |
| heat-win2 | Windows PC | x86-64 | 2 | 4 GB | Ethernet, VM bridged to the LAN |
 
- Ubuntu Server 24.04.5 LTS, Open MPI 4.1.6, g++ 13 and CMake on every VM, under the same
  user `mpi`, with passwordless SSH between all VMs. The VMs run under Multipass.
- **Tailscale** gives every VM a stable private address and a name (`heat-mac`, …). With NAT
  on every VM, traffic was relayed through Tailscale's DERP server in Paris (≈ 55 ms one-way);
  bridging heat-mac and heat-win2 onto the LAN made **every pair direct**.
- All MPI traffic is pinned to the Tailscale interface:
  `--mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 --mca btl tcp,self`.
- Hostfile (`~/hosts` on heat-mac, the VM you launch from, listed first; copy it with
  `cp hosts.example ~/hosts`):
```
heat-mac slots=4
heat-win1 slots=2
heat-win2 slots=2
```
 
**Measured network** (ping-pong, `pingpong.cpp`, fit t(m) = t_s + m·t_w):
 
| Pair | Path | Latency t_s | Bandwidth |
|---|---|---|---|
| same VM (TCP loopback) | local | 2.6–3.7 µs | 7.4–12.5 GB/s |
| heat-win1 ↔ heat-win2 | direct, Wi-Fi ↔ cable | 1.36 ms | 29.5 MB/s |
| heat-mac ↔ heat-win2 | direct, Wi-Fi ↔ cable | 2.16 ms | 68.5 MB/s |
| heat-mac ↔ heat-win1 | direct, Wi-Fi ↔ Wi-Fi | 3.28 ms | 21.4 MB/s |
| heat-mac ↔ heat-win1, before bridging | DERP relay | ≈ 55 ms | — |
 
## 3. Build
 
Prerequisites (Ubuntu 24.04; the Python packages are only needed for the scripts and plots):
 
```bash
sudo apt install build-essential cmake git openmpi-bin libopenmpi-dev python3-numpy python3-matplotlib
```
 
On **every** VM, at the same path (`~/heat`), because each architecture needs its own binary:
 
```bash
cmake -S . -B build && cmake --build build
mpicxx -O2 -o hello hello.cpp && mpicxx -O2 -o pingpong pingpong.cpp   # helper programs (optional)
```
 
This builds `build/heat` with `-O2 -ffp-contract=off`. The flag stops the ARM compiler from
fusing multiply–adds, so ARM and x86 compute exactly the same numbers.
 
To keep the VMs in sync, commit on heat-mac, then run `git pull && cmake --build build` on the
others (they clone from heat-mac over SSH: `git clone heat-mac:heat ~/heat`).
 
## 4. Run
 
```bash
# serial, one VM
./build/heat --case 2 --N 512 --r 0.24 --steps 500 --out u.bin
 
# parallel, one VM (4 processes on heat-mac; on a 2-vCPU VM use -np 2 or add --oversubscribe)
mpirun -np 4 ./build/heat --decomp strips --case 2 --N 512 --r 0.24 --steps 500 --out u4.bin
cmp u.bin u4.bin && echo identical          # same field as the serial run, bit for bit
 
# parallel, all three VMs (run from ~/heat on heat-mac, with ~/hosts from hosts.example)
mpirun --hostfile ~/hosts -np 8 \
  --mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 --mca btl tcp,self \
  ./build/heat --decomp blocks --case 2 --N 2048 --r 0.24 --steps 500
```
 
| Option | Meaning | Example |
|---|---|---|
| `--case` | `1`, `2` or `V` (see above) | `--case 2` |
| `--N` | number of intervals per direction | `--N 1024` |
| `--r` | α·Δt/h²; refused above the stability limit 0.25 | `--r 0.24` |
| `--T` | final time; Δt is chosen so T/Δt is an integer and r is not exceeded | `--T 0.05` |
| `--steps` | fixed number of steps instead of `--T` (Δt = r·h²) | `--steps 500` |
| `--out` | write the final field | `--out u.bin` |
| `--decomp` | `serial` (default), `strips`, `blocks` | `--decomp blocks` |
| `--force` | run even with an unstable r (only for the Task 6.7 experiment) | |
| `--snap`, `--frames` | live demo: write F+1 snapshots to a file (not timed), plus `<file>.json` | `--snap s.snap --frames 60` |
 
Exactly one of `--T` and `--steps` is required.
 
**Output.** The field file is the full (N+1)×(N+1) grid, boundary included, as raw
little-endian doubles in row-major order (row j is the line y = y_j, i varies fastest), with no
header, written by rank 0. Standard output is one `key=value` line, for example:
 
```
decomp=strips P=8 Py=8 Px=1 case=1 N=128 steps=6827 r=0.239988 dt=1.464772e-05 T=0.1 t_total=52.23 t_comp=0.023 t_comm=52.22 nodes=3 hosts=heat-mac:4,heat-win1:2,heat-win2:2
```
 
Times cover the time-stepping loop only and are the maximum over ranks. `err_inf` and `err_l2`
are added for test V, and `hosts` records how many ranks ran on each machine.
 
## 5. How the solver works
 
**One update for every version.** The grid is one contiguous `std::vector<double>` per time
level, indexed by `idx(i, j) = j·(N+1) + i`, and the two levels are swapped (not copied) after
each step. Every version calls the same `stencil()` function with its operands in the same order,
which is why the parallel output matches the serial output bit for bit.
 
**1D strips** (`--decomp strips`, `src/strips.cpp`)
- The N−1 interior rows are split into P contiguous strips; the first (N−1) mod P ranks get one
  extra row. Each rank stores its rows plus one ghost row above and one below.
- Each step starts with two `MPI_Sendrecv` shifts: top row up and bottom ghost row from below,
  then bottom row down and top ghost row from above. Neighbours outside the plate are
  `MPI_PROC_NULL`, so every rank runs the same code. A row is one message of N+1 doubles, sent
  straight from the array.
- Rank 0 assembles the result with `MPI_Gatherv`.
**2D blocks** (`--decomp blocks`, `src/blocks.cpp`)
- `MPI_Dims_create` chooses a Py × Px process grid (4 → 2 × 2, 8 → 4 × 2), `MPI_Cart_create`
  builds it (non-periodic), and `MPI_Cart_shift` finds the four neighbours.
- Each block has a ghost layer on all four sides. Rows are exchanged directly; columns use the
  derived type `MPI_Type_vector(ny, 1, nx+2, MPI_DOUBLE)`. The 5-point stencil never reads the
  corner ghosts, so they are not exchanged.
**Why `MPI_Sendrecv`.** If every rank first called a blocking `MPI_Send`, rows larger than
Open MPI's eager limit would wait for receives that no rank has posted yet: deadlock.
`MPI_Sendrecv` posts both sides together.
 
## 6. Correctness
 
| Check | Result |
|---|---|
| Convergence study (test V, T = 0.05, r = 0.2, N = 16 … 256) | observed order **2.000** in both norms ([plot](results/convergence.png)) |
| Strips vs serial (cases 1, 2, V; N = 8 … 256; P = 1–4), one VM | **72 / 72 bit-identical** |
| Blocks vs serial, one VM | **72 / 72 bit-identical** |
| Strips and blocks vs serial on all three VMs (ARM64 + x86-64) | **72 / 72 each, bit-identical** |
| r 5 % above the limit (`--force`) | checkerboard instability growing from the corners ([image](results/unstable.png)) |
 
`scripts/check_decomp.sh strips|blocks` runs these checks. A deliberately broken halo exchange
makes them fail on differences as small as 10⁻¹¹.
 
## 7. Performance
 
363 runs (case 2, 500 steps, r = 0.24, 3 repeats each, medians) from `scripts/perf_runs.py`,
analysed by `scripts/perf_analyze.py`. Tables and plots are in [`results/perf/`](results/perf/).
 
| | N = 512 | N = 2048 | N = 8192 |
|---|---|---|---|
| Best speed-up, one VM (4 processes) | 2.78 | 3.18 | 2.71 |
| Best speed-up across machines | 0.018 | 0.21 | **1.43** (blocks, P = 6) |
| Time in halo exchange, across machines | > 90 % | ≈ 90 % | 70–90 % |
 
- **Compute rate:** about 0.5 ns per grid node and step on heat-mac and heat-win2, and about
  1 ns on heat-win1, so every step waits for heat-win1.
- **Small grids are latency-bound:** strips (2 messages per step) beat blocks (4 messages).
  **Large grids are bandwidth-bound:** at N = 8192 the run time follows the bytes that cross
  between machines, and blocks, which send about 40 % fewer, are 37–45 % faster.
- **The model** (Task 8.2): time per step = (nodes of the largest block) × (per-node time of the
  slowest VM) + Σ over messages (t_s + 8·m·t_w) on the slowest link. It puts the crossover at
  N ≈ 8192. With t_s = 1 µs (a real cluster) it predicts 3.7–5.4× on 8 processes, then limited
  by the slow node.
- **Placement matters:** `--map-by slot` (fill a VM first) beats `--map-by node` (round robin),
  because fewer neighbouring ranks sit on different machines.
## 8. Live demo
 
```bash
scripts/demo.sh                                       # cases 1 and 2, N = 128, T = 0.1, P = 8, strips, map-by node
scripts/demo.sh --N 256 --P 6 --decomp blocks --map slot
```
 
For each case the script runs the solver **on the cluster** with 60 snapshots, reruns it on one
process and checks the final fields with `cmp`, and draws the plate in the terminal. It then
serves `demo/` on port 8000: open the printed `http://192.168.x.x:8000/` address on the Mac for
the **2D heat map** (plain HTML canvas, no libraries, no internet needed). The plate is drawn
from above, one square per grid node coloured by temperature, animated over time with play and a
time slider. Dashed lines show which process computed which part (the same strips or blocks split
as the MPI run), each part is labelled and coloured by the machine it ran on (read from `mpirun`
before the run), and hovering reads off u. Beside it: the run's processes, machines, times,
communication share and the bit-identical check. The browser only draws the files the cluster wrote.
 
A typical run: case 1 at N = 128 with 8 processes on 3 VMs takes about 50–60 s, against 0.06 s
on one process. At this size each step computes for microseconds and waits milliseconds for the
network.
 
Other options: `--T`, `--frames`, `--cases "1 2"`, `--port`, `--no-serve`; the environment
variables `HOSTFILE` (default `~/hosts`) and `MCA` override the hostfile and the network options.
 
To show earlier results without rerunning: `cd demo && python3 -m http.server 8000`.
 
## 9. Repository layout
 
| Path | Contents |
|---|---|
| `CMakeLists.txt` | the build (`-O2 -ffp-contract=off`) |
| `hosts.example` | Open MPI hostfile for the three VMs |
| `src/common.hpp` | parameters, `idx()`, the shared `stencil()`, snapshot helper |
| `src/field.cpp` | initial and boundary values of cases 1, 2, V; exact solution of V |
| `src/serial.cpp` | serial reference solver |
| `src/strips.cpp` | 1D strip decomposition |
| `src/blocks.cpp` | 2D block decomposition |
| `src/main.cpp` | options, stability check, output, summary line |
| `hello.cpp`, `pingpong.cpp` | MPI hello-world and the latency/bandwidth benchmark |
| `membw.cpp` | memory bandwidth of a VM (STREAM-style copy and triad) |
| `results/` | raw outputs and plots: ping-pong, convergence, cluster checks, `perf/` |
| `demo/` | the 2D heat-map viewer (`index.html`, `viewer.js`) and its `data/` |
| `docs/` | `report.pdf` (final report), `summary.pdf` (2-page summary), `slides.pdf` (3 slides), `background_solutions.pdf` (background-notes Tasks), `study_guide.pdf`, and their sources |
| `llm_log/` | all AI conversations and the instruction files used (see below) |
| `CLAUDE.md`, `AGENTS.md` | instructions to the AI assistants (logging rules) |
 
| Script | What it does |
|---|---|
| `scripts/check_decomp.sh` | bit-for-bit comparison of strips or blocks against serial |
| `scripts/compare_fields.py` | largest difference between two field files |
| `scripts/convergence.py` | convergence study on test V (table and log–log plot) |
| `scripts/fit_pingpong.py` | latency and bandwidth from the ping-pong files |
| `scripts/perf_runs.py` | every performance run, resumable, raw lines in `results/perf/runs.csv` |
| `scripts/perf_analyze.py` | medians, speed-up, efficiency, communication share, model, plots |
| `scripts/plot_field.py`, `scripts/show_field.py` | heat map of a field file (PNG; terminal) |
| `scripts/demo.sh` | the live demo |
| `scripts/tasks_numeric.py` | numerical experiments of background-notes Tasks 3.2(c), 3.5 and 4.1 |
 
## 10. Reproducing every result
 
From `~/heat` on heat-mac, as `mpi` (cluster commands need heat-mac first in `~/hosts`):
 
| Result | Command |
|---|---|
| Ping-pong | `mpirun --host heat-mac:1,heat-win1:1 -np 2 <tailscale options> ./pingpong > results/pp_mac_win1.csv`, then `python3 scripts/fit_pingpong.py results/pp_*.csv` |
| Convergence study | `python3 scripts/convergence.py` |
| Bit-identical checks | `scripts/check_decomp.sh strips` (and `blocks`); across the cluster: `MPIRUN="mpirun --hostfile ~/hosts --map-by node <tailscale options>" scripts/check_decomp.sh strips` |
| Performance study (≈ 1 h) | `python3 scripts/perf_runs.py` (resumable), then `python3 scripts/perf_analyze.py` |
| Memory bandwidth | `g++ -O2 -fopenmp -o membw membw.cpp && OMP_NUM_THREADS=1 ./membw && ./membw` |
| Background Tasks 3.2(c), 3.5, 4.1 | `python3 scripts/tasks_numeric.py` |
| Live demo | `scripts/demo.sh` |
 
## 11. Use of AI
 
Code, scripts and documents were written with help from an AI assistant (Claude, Anthropic),
following Section 12 of the project rules. The complete conversations, including the agentic
sessions in which the assistant ran commands and wrote files, are in [`llm_log/`](llm_log/).
Every team member has checked the code and the results and can explain them.
 
