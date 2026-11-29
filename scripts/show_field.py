#!/usr/bin/env python3
"""Draw a field file written with --out as a colour heat map in the terminal
(and optionally save a PNG).

usage: python3 scripts/show_field.py <file.bin> <N> [--cells 32] [--png out.png] [--title "..."]

The plate is shown with y = 1 (top edge) at the top. Each cell on screen is the
average of a block of grid nodes; colours go from black/blue (u = 0) through
red and orange to yellow/white (u = 1). Uses the 256-colour palette, which the
macOS Terminal and Windows Terminal both support.
"""
import argparse
import sys

import numpy as np

# 256-colour palette indices from cold to hot (black, blues, purples, reds, oranges, yellows, white)
PALETTE = [16, 17, 18, 19, 20, 21, 57, 93, 129, 165, 201, 200, 199, 198, 197, 196,
           202, 208, 214, 220, 226, 227, 228, 229, 230, 231]


def colour(v):
    k = int(round(min(max(v, 0.0), 1.0) * (len(PALETTE) - 1)))
    return PALETTE[k]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("N", type=int)
    ap.add_argument("--cells", type=int, default=32, help="cells per side on screen")
    ap.add_argument("--png", default=None, help="also save a PNG heat map")
    ap.add_argument("--title", default=None)
    a = ap.parse_args()

    u = np.fromfile(a.file, dtype="<f8")
    if u.size != (a.N + 1) ** 2:
        sys.exit(f"{a.file} holds {u.size} values, expected {(a.N + 1) ** 2} for N = {a.N}")
    u = u.reshape(a.N + 1, a.N + 1)                 # u[j, i], row j = line y = y_j

    # average blocks of nodes into cells x cells screen cells
    c = max(1, min(a.cells, a.N + 1))
    edges = np.linspace(0, a.N + 1, c + 1).astype(int)
    cells = np.array([[u[edges[r]:edges[r + 1], edges[s]:edges[s + 1]].mean()
                       for s in range(c)] for r in range(c)])

    title = a.title or a.file
    print(f"\n  {title}")
    print(f"  min {u.min():.3f}   max {u.max():.3f}   centre {u[a.N // 2, a.N // 2]:.3f}")
    print("  y=1 " + "-" * (2 * c))
    for r in range(c - 1, -1, -1):                  # top row (y = 1) first
        line = "".join(f"\033[48;5;{colour(v)}m  " for v in cells[r])
        print("      " + line + "\033[0m")
    print("  y=0 " + "-" * (2 * c))
    legend = "".join(f"\033[48;5;{p}m  " for p in PALETTE)
    print("  u = 0 " + legend + "\033[0m u = 1\n")

    if a.png:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
        plt.figure(figsize=(5.2, 4.4))
        plt.imshow(u, origin="lower", extent=[0, 1, 0, 1], cmap="inferno", vmin=0, vmax=1,
                   interpolation="nearest")
        plt.colorbar(label="u")
        plt.xlabel("x")
        plt.ylabel("y")
        plt.title(title)
        plt.tight_layout()
        plt.savefig(a.png, dpi=150)
        print(f"  saved {a.png}")


if __name__ == "__main__":
    main()
