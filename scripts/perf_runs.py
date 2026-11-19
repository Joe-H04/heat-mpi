#!/usr/bin/env python3
"""Part 4 performance runs -- resumable.

Runs every experiment of Section 8.2 and appends one row per run to
results/perf/runs.csv (the raw summary line of each run is kept). Runs that are
already in the file with status "ok" are skipped, so the script can be stopped
(Ctrl+C) and started again at any time.

Experiments (all case 2, fixed number of steps, r close to the limit):
  baseline  serial on each VM, N = 512 ... 8192
  strong    strips and blocks, N = 512, 2048, 8192, P = 1 ... all slots,
            --map-by node and --map-by slot
  weak      strips and blocks, about WEAK x WEAK nodes per process, P = 1 ... all slots

Every configuration is repeated REPS times. Cheap runs go first; the N >= 8192
runs come last.

usage (from ~/heat on heat-mac, with heat-mac first in the hostfile):
  python3 scripts/perf_runs.py                    # everything
  python3 scripts/perf_runs.py --exp baseline     # one experiment
  python3 scripts/perf_runs.py --dry-run          # list the runs only
  python3 scripts/perf_runs.py --quick            # short smoke test (results/perf_quick)
"""
import argparse
import csv
import math
import os
import shlex
import subprocess
import sys
import time

MCA_DEFAULT = ("--mca oob_tcp_if_include tailscale0 --mca btl_tcp_if_include tailscale0 "
               "--mca btl tcp,self")
FIELDS = ["experiment", "decomp", "N", "P", "map", "host", "rep", "status", "wall_s", "line"]


def read_hostfile(path):
    hosts = []
    with open(os.path.expanduser(path)) as f:
        for raw in f:
            line = raw.split("#", 1)[0].strip()
            if not line:
                continue
            parts = line.split()
            slots = 1
            for p in parts[1:]:
                if p.startswith("slots="):
                    slots = int(p.split("=", 1)[1])
            hosts.append((parts[0], slots))
    if not hosts:
        sys.exit(f"no hosts in {path}")
    return hosts


def plan(a, hosts):
    max_p = sum(s for _, s in hosts)
    runs = []
    for rep in range(1, a.reps + 1):
        if "baseline" in a.exp:
            for N in a.baseline_N:
                for h, _ in hosts:
                    runs.append(dict(experiment="baseline", decomp="serial", N=N, P=1, map="-", host=h, rep=rep))
        if "strong" in a.exp:
            for N in a.strong_N:
                for d in a.decomps:
                    for P in range(1, max_p + 1):
                        for m in (["node"] if P == 1 else a.maps):
                            runs.append(dict(experiment="strong", decomp=d, N=N, P=P, map=m, host="", rep=rep))
        if "weak" in a.exp:
            for P in range(1, max_p + 1):
                N = int(round(a.weak * math.sqrt(P)))
                for d in a.decomps:
                    runs.append(dict(experiment="weak", decomp=d, N=N, P=P, map="node", host="", rep=rep))
    # cheap first: everything with N < 8192 (all reps), then the big ones
    order = {"baseline": 0, "strong": 1, "weak": 2}
    runs.sort(key=lambda r: (r["N"] >= 8192, r["rep"], order[r["experiment"]], r["N"]))
    return runs


def key(r):
    return (r["experiment"], r["decomp"], str(r["N"]), str(r["P"]), r["map"], r["host"], str(r["rep"]))


def command(a, r):
    exe = os.path.abspath(a.exe)
    cmd = ["mpirun"] + shlex.split(a.mca)
    if r["experiment"] == "baseline":
        cmd += ["--host", f"{r['host']}:1", "-np", "1"]
    else:
        cmd += ["--hostfile", os.path.expanduser(a.hostfile), "--map-by", r["map"], "-np", str(r["P"])]
    cmd += [exe, "--decomp", r["decomp"], "--case", "2", "--N", str(r["N"]),
            "--r", str(a.r), "--steps", str(a.steps)]
    return cmd


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--exp", nargs="+", default=["baseline", "strong", "weak"],
                    choices=["baseline", "strong", "weak"])
    ap.add_argument("--hostfile", default="~/hosts")
    ap.add_argument("--exe", default="build/heat")
    ap.add_argument("--mca", default=MCA_DEFAULT, help="extra mpirun options (default: use tailscale0)")
    ap.add_argument("--steps", type=int, default=500)
    ap.add_argument("--r", type=float, default=0.24)
    ap.add_argument("--reps", type=int, default=3)
    ap.add_argument("--baseline-N", type=int, nargs="+", default=[512, 1024, 2048, 4096, 8192])
    ap.add_argument("--strong-N", type=int, nargs="+", default=[512, 2048, 8192])
    ap.add_argument("--weak", type=int, default=1024, help="nodes per process in each direction")
    ap.add_argument("--decomps", nargs="+", default=["strips", "blocks"])
    ap.add_argument("--maps", nargs="+", default=["node", "slot"])
    ap.add_argument("--out", default="results/perf/runs.csv")
    ap.add_argument("--timeout", type=int, default=3600, help="seconds per run")
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--quick", action="store_true",
                    help="smoke test: few steps, 1 rep, small N, output in results/perf_quick")
    a = ap.parse_args()
    if a.quick:
        a.steps, a.reps = 50, 1
        a.baseline_N, a.strong_N, a.weak = [256, 512], [256, 512], 256
        if a.out == "results/perf/runs.csv":
            a.out = "results/perf_quick/runs.csv"

    hosts = read_hostfile(a.hostfile)
    runs = plan(a, hosts)

    done = set()
    if os.path.exists(a.out):
        with open(a.out) as f:
            for row in csv.DictReader(f):
                if row["status"] == "ok":
                    done.add(key(row))
    todo = [r for r in runs if key(r) not in done]
    print(f"hosts: {', '.join(f'{h}:{s}' for h, s in hosts)}   steps={a.steps} r={a.r} reps={a.reps}")
    print(f"{len(runs)} runs planned, {len(runs) - len(todo)} already done, {len(todo)} to go -> {a.out}")
    if a.dry_run:
        for r in todo:
            print(" ".join(command(a, r)))
        return

    os.makedirs(os.path.dirname(a.out) or ".", exist_ok=True)
    new_file = not os.path.exists(a.out)
    with open(a.out, "a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=FIELDS)
        if new_file:
            w.writeheader()
        for k, r in enumerate(todo, 1):
            label = (f"{r['experiment']:8s} {r['decomp']:6s} N={r['N']:<5d} P={r['P']} "
                     f"map={r['map']:4s} {r['host'] or '':10s} rep={r['rep']}")
            print(f"[{k}/{len(todo)}] {label}", end=" ... ", flush=True)
            t0 = time.time()
            try:
                p = subprocess.run(command(a, r), capture_output=True, text=True, timeout=a.timeout)
                lines = [l for l in p.stdout.splitlines() if l.startswith("decomp=")]
                ok = p.returncode == 0 and lines
                line = lines[-1] if lines else (p.stderr.strip().splitlines() or ["no output"])[-1]
                status = "ok" if ok else f"error({p.returncode})"
            except subprocess.TimeoutExpired:
                line, status = "timeout", "timeout"
            wall = time.time() - t0
            w.writerow({**r, "status": status, "wall_s": f"{wall:.2f}", "line": line})
            f.flush()
            short = " ".join(t for t in line.split() if t.startswith(("t_total", "t_comm", "hosts")))
            print(f"{status} {wall:.1f}s  {short}")


if __name__ == "__main__":
    main()
