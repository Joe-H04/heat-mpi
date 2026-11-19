#!/usr/bin/env python3
"""Part 4 analysis: tables, performance model and plots.

Reads results/perf/runs.csv (from perf_runs.py) and the ping-pong files
results/pp_*.csv, and writes into results/perf/:
  baseline.csv      time per step and per grid node on each VM
  strong.csv        medians, spread, speed-up, efficiency, communication share, model
  weak.csv          the same for weak scaling
  model.txt         model parameters, crossover points, real-cluster prediction
  *.png             the plots

Speed-up S(P) = T1 / TP, where T1 is the P = 1 run of the same decomposition.

Performance model (per time step, Task 8.2 of the background notes):
  T_step = W_max * tau  +  sum over messages (t_s + 8 m t_w)
  W_max  = interior nodes of the largest block or strip
  tau    = time per node per step of the slowest VM taking part (from the baseline)
  t_s, t_w = latency and time per byte of the slowest link taking part (ping-pong)
  strips: 2 messages of N+1 doubles; blocks: 2 messages of a block row and
  2 of a block column (only in the directions where the grid has neighbours).

usage: python3 scripts/perf_analyze.py [--runs results/perf/runs.csv] [--hostfile ~/hosts]
"""
import argparse
import csv
import glob
import math
import os
import statistics
import sys
from collections import defaultdict

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt


# ---------------------------------------------------------------- helpers
def parse_line(line):
    return dict(t.split("=", 1) for t in line.split() if "=" in t)


def short(host):
    return host[5:] if host.startswith("heat-") else host


def dims_create(P):
    """What MPI_Dims_create(P, 2) returns: (Py, Px), as square as possible, Py >= Px."""
    px = max(d for d in range(1, int(math.isqrt(P)) + 1) if P % d == 0)
    return P // px, px


def hosts_of(line_kv):
    """{'heat-mac': 4, ...} from the hosts= field."""
    out = {}
    for part in line_kv.get("hosts", "").split(","):
        if ":" in part:
            h, c = part.rsplit(":", 1)
            out[h] = int(c)
    return out


def med_spread(xs):
    m = statistics.median(xs)
    spread = (max(xs) - min(xs)) / m if m > 0 and len(xs) > 1 else 0.0
    return m, spread


# ---------------------------------------------------------------- inputs
def load_runs(path):
    if not os.path.exists(path):
        sys.exit(f"{path} not found: run scripts/perf_runs.py first")
    runs = []
    with open(path) as f:
        for row in csv.DictReader(f):
            if row["status"] != "ok":
                continue
            kv = parse_line(row["line"])
            runs.append({
                "exp": row["experiment"], "decomp": row["decomp"], "N": int(row["N"]),
                "P": int(row["P"]), "map": row["map"], "host": row["host"], "rep": int(row["rep"]),
                "steps": int(kv["steps"]), "t_total": float(kv["t_total"]),
                "t_comp": float(kv["t_comp"]), "t_comm": float(kv["t_comm"]),
                "hosts": hosts_of(kv),
            })
    return runs


def load_pingpong(pattern):
    """{frozenset({'mac','win1'}): (ts, tw_per_byte), frozenset({'mac'}): (...)}"""
    links = {}
    for f in sorted(glob.glob(pattern)):
        name = os.path.basename(f)[3:-4]            # pp_mac_win1.csv -> mac_win1
        parts = name.split("_")
        if len(parts) != 2:
            continue                                # e.g. pp_mac_win1_DERP.csv
        try:
            d = np.atleast_2d(np.loadtxt(f, delimiter=",", skiprows=2))
        except Exception:
            continue
        m, t = d[:, 0], d[:, 3] * 1e-6
        big = m >= (1 << 20)
        if big.sum() < 2:
            continue
        ts = float(t[m <= 64].mean())
        tw = float(np.polyfit(m[big], t[big], 1)[0])
        links[frozenset(parts)] = (ts, tw)
    return links


# ---------------------------------------------------------------- model
class Model:
    def __init__(self, baseline, links):
        self.base = baseline       # {host: {N: tau}}
        self.links = links

    def tau(self, host, N):
        tab = self.base.get(host)
        if not tab:                # unknown host: assume the slowest known
            return max(self.tau(h, N) for h in self.base)
        ns = sorted(tab)
        return float(np.interp(math.log(N), [math.log(n) for n in ns], [tab[n] for n in ns]))

    def link(self, hosts):
        names = [short(h) for h in hosts]
        if len(names) == 1:
            key = frozenset([names[0]])
            if key in self.links:
                return self.links[key]
            same = [v for k, v in self.links.items() if len(k) == 1]
            return max(same) if same else (0.0, 0.0)
        pairs = [frozenset([a, b]) for i, a in enumerate(names) for b in names[i + 1:]]
        known = [self.links[p] for p in pairs if p in self.links]
        if not known:
            known = [v for k, v in self.links.items() if len(k) == 2] or [(0.0, 0.0)]
        return max(k[0] for k in known), max(k[1] for k in known)

    def step(self, decomp, N, P, hosts, ts=None, tw=None):
        """Model time per step (s) and its communication part."""
        if decomp == "strips":
            py, px = P, 1
        elif decomp == "blocks":
            py, px = dims_create(P)
        else:
            py, px = 1, 1
        rows = math.ceil((N - 1) / py)
        cols = math.ceil((N - 1) / px)
        comp = rows * cols * max(self.tau(h, N) for h in hosts)
        lts, ltw = self.link(hosts)
        ts = lts if ts is None else ts
        tw = ltw if tw is None else tw
        comm = 0.0
        if py > 1:
            m = (N + 1) if decomp == "strips" else cols
            comm += 2 * (ts + 8 * m * tw)
        if px > 1:
            comm += 2 * (ts + 8 * rows * tw)
        return comp + comm, comm


def placement(P, mapping, hosts):
    """Which hosts P ranks land on (hosts: [(name, slots)], rank-0 host first)."""
    total = sum(s for _, s in hosts)
    if P > total:
        raise ValueError(f"P = {P} is more than the {total} slots in the hostfile")
    used = defaultdict(int)
    if mapping == "slot":
        left = P
        for h, s in hosts:
            take = min(s, left)
            if take:
                used[h] = take
            left -= take
    else:  # node: round robin
        k = 0
        while sum(used.values()) < P:
            h, s = hosts[k % len(hosts)]
            if used[h] < s:
                used[h] += 1
            k += 1
    return dict(used)


# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--runs", default="results/perf/runs.csv")
    ap.add_argument("--pingpong", default="results/pp_*.csv")
    ap.add_argument("--hostfile", default="~/hosts")
    ap.add_argument("--real-ts", type=float, default=1e-6, help="latency of a real cluster (s)")
    ap.add_argument("--real-bw", type=float, default=10e9, help="bandwidth of a real cluster (bytes/s)")
    a = ap.parse_args()
    out = os.path.dirname(a.runs) or "."

    runs = load_runs(a.runs)
    links = load_pingpong(a.pingpong)
    groups = defaultdict(list)
    for r in runs:
        groups[(r["exp"], r["decomp"], r["N"], r["P"], r["map"], r["host"])].append(r)

    # rank-0 host = host of every P = 1 parallel run; ordered host list for placements
    hostlist = []
    hf = os.path.expanduser(a.hostfile)
    if os.path.exists(hf):
        for raw in open(hf):
            p = raw.split("#", 1)[0].split()
            if p:
                slots = next((int(x.split("=")[1]) for x in p[1:] if x.startswith("slots=")), 1)
                hostlist.append((p[0], slots))
    rank0 = next((list(r["hosts"])[0] for r in runs if r["exp"] != "baseline" and r["hosts"]), None)
    if rank0:
        hostlist.sort(key=lambda hs: hs[0] != rank0)

    # ---------------- baseline
    baseline = defaultdict(dict)                    # host -> N -> tau (s per node per step)
    rows = []
    for (exp, d, N, P, m, host), rs in sorted(groups.items()):
        if exp != "baseline":
            continue
        tt, spread = med_spread([r["t_total"] for r in rs])
        steps = rs[0]["steps"]
        tau = tt / steps / (N - 1) ** 2
        baseline[host][N] = tau
        rows.append({"host": host, "N": N, "reps": len(rs), "t_total_s": tt, "spread": spread,
                     "t_per_step_ms": tt / steps * 1e3, "ns_per_node_per_step": tau * 1e9})
    write_csv(os.path.join(out, "baseline.csv"), rows)
    if not baseline:
        print("note: no baseline runs yet; the model needs them (python3 scripts/perf_runs.py --exp baseline)")
    model = Model(baseline, links) if baseline else None

    # ---------------- strong and weak
    tables = {}
    for exp in ("strong", "weak"):
        rows = []
        t1 = {}
        for (e, d, N, P, m, host), rs in groups.items():
            if e == exp and P == 1:
                t1[(d, N)] = statistics.median(r["t_total"] for r in rs)
        for (e, d, N, P, m, host), rs in sorted(groups.items()):
            if e != exp:
                continue
            tt, spread = med_spread([r["t_total"] for r in rs])
            tc = statistics.median(r["t_comp"] for r in rs)
            tm = statistics.median(r["t_comm"] for r in rs)
            share = statistics.median(r["t_comm"] / r["t_total"] for r in rs if r["t_total"] > 0)
            steps = rs[0]["steps"]
            hosts = rs[0]["hosts"]
            row = {"decomp": d, "N": N, "P": P, "map": m, "reps": len(rs),
                   "hosts": " ".join(f"{h}:{c}" for h, c in hosts.items()),
                   "t_total_s": tt, "spread": spread, "t_comp_s": tc, "t_comm_s": tm, "comm_share": share,
                   "t_step_ms": tt / steps * 1e3}
            base_key = (d, N) if exp == "strong" else (d, None)
            if exp == "strong" and (d, N) in t1:
                row["speedup"] = t1[(d, N)] / tt
                row["efficiency"] = row["speedup"] / P
            if exp == "weak":
                ones = [v for (dd, n), v in t1.items() if dd == d]
                if ones:
                    row["weak_efficiency"] = ones[0] / tt
            if model and hosts:
                ms, mc = model.step(d, N, P, list(hosts))
                row["model_t_step_ms"] = ms * 1e3
                row["model_comm_share"] = mc / ms if ms > 0 else 0.0
                if exp == "strong":
                    m1, _ = model.step(d, N, 1, [list(hosts)[0]])
                    row["model_speedup"] = m1 / ms
            rows.append(row)
        tables[exp] = rows
        write_csv(os.path.join(out, f"{exp}.csv"), rows)

    # ---------------- plots
    plot_baseline(out, baseline)
    plot_strong(out, tables["strong"])
    plot_comm(out, tables["strong"])
    plot_weak(out, tables["weak"])
    plot_model_vs_measured(out, tables["strong"] + tables["weak"])

    # ---------------- model report
    lines = []
    lines.append("Performance model parameters")
    for k, (ts, tw) in sorted(links.items(), key=lambda kv: (len(kv[0]), sorted(kv[0]))):
        lines.append(f"  link {'<->'.join(sorted(k)) if len(k) == 2 else list(k)[0] + ' (same VM)':22s}"
                     f" t_s = {ts * 1e6:9.1f} us   bandwidth = {1 / tw / 1e6:9.1f} MB/s")
    for h, tab in sorted(baseline.items()):
        lines.append(f"  {h:12s} tau (ns/node/step): " + "  ".join(f"N={n}:{v * 1e9:.2f}" for n, v in sorted(tab.items())))
    if model and hostlist:
        lines.append("")
        lines.append("Crossover (model): smallest N for which P processes beat P = 1")
        Ns = [2 ** k for k in range(7, 16)]
        for d in ("strips", "blocks"):
            for mapping in ("node", "slot"):
                pall = sum(s for _, s in hostlist)
                for P in sorted({p for p in (2, 4, pall) if p <= pall}):
                    hosts = list(placement(P, mapping, hostlist))
                    cross = next((N for N in Ns if model.step(d, N, P, hosts)[0]
                                  < model.step(d, N, 1, [hostlist[0][0]])[0]), None)
                    lines.append(f"  {d:6s} map={mapping:4s} P={P} on {','.join(short(h) for h in hosts):16s}"
                                 f" -> {('N >= ' + str(cross)) if cross else 'never for N <= 32768'}")
        lines.append("")
        lines.append(f"Real cluster prediction (t_s = {a.real_ts * 1e6:g} us, bandwidth = {a.real_bw / 1e9:g} GB/s,"
                     " same compute speed), speed-up with all slots, map=node:")
        P = sum(s for _, s in hostlist)
        hosts = list(placement(P, "node", hostlist))
        for d in ("strips", "blocks"):
            for N in (512, 2048, 8192):
                t1m = model.step(d, N, 1, [hostlist[0][0]])[0]
                here = t1m / model.step(d, N, P, hosts)[0]
                real = t1m / model.step(d, N, P, hosts, ts=a.real_ts, tw=1 / a.real_bw)[0]
                lines.append(f"  {d:6s} N={N:<5d} P={P}: your cluster S = {here:6.2f}   real cluster S = {real:6.2f}")
        plot_real_cluster(out, model, hostlist, a.real_ts, 1 / a.real_bw)
    text = "\n".join(lines)
    print(text)
    with open(os.path.join(out, "model.txt"), "w") as f:
        f.write(text + "\n")
    print(f"\nwrote tables, model.txt and plots to {out}/")


def write_csv(path, rows):
    if not rows:
        return
    keys = []
    for r in rows:
        for k in r:
            if k not in keys:
                keys.append(k)
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=keys)
        w.writeheader()
        for r in rows:
            w.writerow({k: (f"{v:.6g}" if isinstance(v, float) else v) for k, v in r.items()})


# ---------------------------------------------------------------- plots
STYLE = {("strips", "node"): ("C0", "o"), ("strips", "slot"): ("C1", "s"),
         ("blocks", "node"): ("C2", "^"), ("blocks", "slot"): ("C3", "D")}


def plot_baseline(out, baseline):
    if not baseline:
        return
    plt.figure(figsize=(5.5, 4))
    for h, tab in sorted(baseline.items()):
        ns = sorted(tab)
        plt.plot(ns, [tab[n] * 1e9 for n in ns], "o-", label=h)
    plt.xscale("log", base=2)
    plt.xlabel("N")
    plt.ylabel("ns per node per step")
    plt.title("Single-node baseline (serial)")
    plt.grid(True, alpha=0.3)
    plt.legend()
    plt.tight_layout()
    plt.savefig(os.path.join(out, "baseline.png"), dpi=150)
    plt.close()


def series(rows, d, m, N=None):
    pts = [r for r in rows if r["decomp"] == d and (r["map"] == m or r["P"] == 1) and (N is None or r["N"] == N)]
    return sorted(pts, key=lambda r: r["P"])


def plot_strong(out, rows):
    for N in sorted({r["N"] for r in rows}):
        fig, ax = plt.subplots(1, 2, figsize=(10, 4))
        pmax = max(r["P"] for r in rows if r["N"] == N)
        for (d, m), (c, mk) in STYLE.items():
            pts = series(rows, d, m, N)
            if len(pts) < 2 or "speedup" not in pts[0]:
                continue
            P = [r["P"] for r in pts]
            ax[0].plot(P, [r["speedup"] for r in pts], marker=mk, color=c, label=f"{d}, map={m}")
            ax[1].plot(P, [r["efficiency"] for r in pts], marker=mk, color=c, label=f"{d}, map={m}")
            if "model_speedup" in pts[0]:
                ax[0].plot(P, [r["model_speedup"] for r in pts], "--", color=c, alpha=0.6)
                ax[1].plot(P, [r["model_speedup"] / r["P"] for r in pts], "--", color=c, alpha=0.6)
        ax[0].plot([1, pmax], [1, pmax], "k:", label="ideal")
        ax[0].axhline(1, color="gray", lw=0.8)
        ax[0].set_ylabel("speed-up S(P)")
        ax[1].set_ylabel("efficiency E(P)")
        for x in ax:
            x.set_xlabel("P")
            x.grid(True, alpha=0.3)
        ax[0].legend(fontsize=8)
        fig.suptitle(f"Strong scaling, N = {N}  (solid: measured median, dashed: model)")
        fig.tight_layout()
        fig.savefig(os.path.join(out, f"strong_N{N}.png"), dpi=150)
        plt.close(fig)


def plot_comm(out, rows):
    Ns = sorted({r["N"] for r in rows})
    if not Ns:
        return
    fig, ax = plt.subplots(1, len(Ns), figsize=(4.2 * len(Ns), 3.8), squeeze=False)
    for k, N in enumerate(Ns):
        for (d, m), (c, mk) in STYLE.items():
            pts = [r for r in series(rows, d, m, N) if r["P"] > 1]
            if pts:
                ax[0][k].plot([r["P"] for r in pts], [100 * r["comm_share"] for r in pts], marker=mk, color=c,
                              label=f"{d}, {m}")
        ax[0][k].set_title(f"N = {N}")
        ax[0][k].set_xlabel("P")
        ax[0][k].set_ylim(0, 100)
        ax[0][k].grid(True, alpha=0.3)
    ax[0][0].set_ylabel("time in halo exchange (%)")
    ax[0][0].legend(fontsize=8)
    fig.suptitle("Communication share")
    fig.tight_layout()
    fig.savefig(os.path.join(out, "comm_share.png"), dpi=150)
    plt.close(fig)


def plot_weak(out, rows):
    if not rows:
        return
    plt.figure(figsize=(5.5, 4))
    for d, c in (("strips", "C0"), ("blocks", "C2")):
        pts = sorted([r for r in rows if r["decomp"] == d], key=lambda r: r["P"])
        if not pts:
            continue
        P = [r["P"] for r in pts]
        plt.plot(P, [r["t_step_ms"] for r in pts], "o-", color=c, label=f"{d} (measured)")
        if "model_t_step_ms" in pts[0]:
            plt.plot(P, [r["model_t_step_ms"] for r in pts], "--", color=c, alpha=0.6, label=f"{d} (model)")
    plt.xlabel("P")
    plt.ylabel("time per step (ms)")
    plt.title("Weak scaling (fixed work per process, map=node)")
    plt.grid(True, alpha=0.3)
    plt.legend()
    plt.ylim(bottom=0)
    plt.tight_layout()
    plt.savefig(os.path.join(out, "weak.png"), dpi=150)
    plt.close()


def plot_model_vs_measured(out, rows):
    pts = [r for r in rows if "model_t_step_ms" in r]
    if not pts:
        return
    plt.figure(figsize=(5, 5))
    for (d, m), (c, mk) in STYLE.items():
        sel = [r for r in pts if r["decomp"] == d and r["map"] == m]
        if sel:
            plt.loglog([r["model_t_step_ms"] for r in sel], [r["t_step_ms"] for r in sel], mk, color=c,
                       label=f"{d}, {m}", alpha=0.8)
    lo = min(min(r["model_t_step_ms"], r["t_step_ms"]) for r in pts)
    hi = max(max(r["model_t_step_ms"], r["t_step_ms"]) for r in pts)
    plt.plot([lo, hi], [lo, hi], "k--", label="model = measured")
    plt.xlabel("model time per step (ms)")
    plt.ylabel("measured time per step (ms)")
    plt.title("Model vs measurement")
    plt.grid(True, which="both", alpha=0.3)
    plt.legend(fontsize=8)
    plt.tight_layout()
    plt.savefig(os.path.join(out, "model_vs_measured.png"), dpi=150)
    plt.close()


def plot_real_cluster(out, model, hostlist, ts, tw):
    pmax = sum(s for _, s in hostlist)
    fig, ax = plt.subplots(1, 2, figsize=(10, 4), sharey=True)
    for k, (title, kw) in enumerate((("your cluster (model)", {}), (f"real cluster, t_s = {ts * 1e6:g} us (model)",
                                                                   {"ts": ts, "tw": tw}))):
        for N, c in ((512, "C0"), (2048, "C1"), (8192, "C2")):
            t1 = model.step("strips", N, 1, [hostlist[0][0]])[0]
            P = list(range(1, pmax + 1))
            S = [t1 / model.step("strips", N, p, list(placement(p, "node", hostlist)), **kw)[0] for p in P]
            ax[k].plot(P, S, "o-", color=c, label=f"N = {N}")
        ax[k].plot([1, pmax], [1, pmax], "k:", label="ideal")
        ax[k].axhline(1, color="gray", lw=0.8)
        ax[k].set_title(title)
        ax[k].set_xlabel("P (strips, map=node)")
        ax[k].grid(True, alpha=0.3)
    ax[0].set_ylabel("speed-up")
    ax[0].legend()
    fig.tight_layout()
    fig.savefig(os.path.join(out, "real_cluster.png"), dpi=150)
    plt.close(fig)


if __name__ == "__main__":
    main()
