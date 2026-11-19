#!/usr/bin/env python3
"""Convergence study (background notes, Task 7.2).

Runs the serial solver on test V to T = 0.05 for N = 16 ... 256 with r fixed,
prints the table, and writes results/convergence.csv and results/convergence.png.

usage: python3 scripts/convergence.py [path/to/heat] [r]
"""
import csv
import math
import os
import subprocess
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

EXE = sys.argv[1] if len(sys.argv) > 1 else "./build/heat"
R = float(sys.argv[2]) if len(sys.argv) > 2 else 0.2   # r = 0.2 makes T/dt an integer for every even N
T = 0.05
NS = [16, 32, 64, 128, 256]

os.makedirs("results", exist_ok=True)
rows = []
for N in NS:
    cmd = [EXE, "--case", "V", "--N", str(N), "--r", str(R), "--T", str(T)]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    line = [l for l in out.splitlines() if l.startswith("decomp=")][-1]
    kv = dict(tok.split("=", 1) for tok in line.split())
    rows.append({"N": N, "h": 1.0 / N, "steps": int(kv["steps"]), "r": float(kv["r"]),
                 "err_inf": float(kv["err_inf"]), "err_l2": float(kv["err_l2"])})

print(f"{'N':>5} {'h':>10} {'steps':>7} {'r':>8} {'err_inf':>12} {'err_l2':>12} {'p_inf':>6} {'p_l2':>6}")
for k, row in enumerate(rows):
    if k == 0:
        row["p_inf"] = row["p_l2"] = None
        p_inf = p_l2 = "  —"
    else:
        row["p_inf"] = math.log2(rows[k - 1]["err_inf"] / row["err_inf"])
        row["p_l2"] = math.log2(rows[k - 1]["err_l2"] / row["err_l2"])
        p_inf, p_l2 = f"{row['p_inf']:6.3f}", f"{row['p_l2']:6.3f}"
    print(f"{row['N']:5d} {row['h']:10.6f} {row['steps']:7d} {row['r']:8.4f} "
          f"{row['err_inf']:12.4e} {row['err_l2']:12.4e} {p_inf:>6} {p_l2:>6}")

with open("results/convergence.csv", "w", newline="") as f:
    w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
    w.writeheader()
    w.writerows(rows)

h = [r["h"] for r in rows]
e2 = [r["err_l2"] for r in rows]
einf = [r["err_inf"] for r in rows]
ref = [e2[0] * (x / h[0]) ** 2 for x in h]
plt.figure(figsize=(5.5, 4.2))
plt.loglog(h, e2, "o-", label=r"$\|e\|_{2,h}$")
plt.loglog(h, einf, "s-", label=r"$\|e\|_\infty$")
plt.loglog(h, ref, "k--", label=r"slope 2 ($h^2$)")
plt.xlabel("h")
plt.ylabel("error at T = 0.05")
plt.title(f"Convergence, test V, r = {R}")
plt.grid(True, which="both", alpha=0.3)
plt.legend()
plt.tight_layout()
plt.savefig("results/convergence.png", dpi=150)
print("wrote results/convergence.csv and results/convergence.png")
