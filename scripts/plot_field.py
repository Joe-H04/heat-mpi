#!/usr/bin/env python3
"""Heat map of a field file written with --out.

usage: python3 scripts/plot_field.py <file.bin> <N> [output.png]
The file holds (N+1)x(N+1) little-endian doubles, row j = line y = y_j, i fastest.
"""
import sys

import numpy as np
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

if len(sys.argv) < 3:
    sys.exit(__doc__)
path, N = sys.argv[1], int(sys.argv[2])
png = sys.argv[3] if len(sys.argv) > 3 else path.rsplit(".", 1)[0] + ".png"

u = np.fromfile(path, dtype="<f8")
if u.size != (N + 1) ** 2:
    sys.exit(f"{path} holds {u.size} values, expected {(N + 1) ** 2} for N = {N}")
u = u.reshape(N + 1, N + 1)          # u[j, i]

plt.figure(figsize=(5.2, 4.4))
plt.imshow(u, origin="lower", extent=[0, 1, 0, 1], cmap="inferno", interpolation="nearest")
plt.colorbar(label="u")
plt.xlabel("x")
plt.ylabel("y")
plt.title(f"{path}  (min {u.min():.3g}, max {u.max():.3g})")
plt.tight_layout()
plt.savefig(png, dpi=150)
print(f"wrote {png}")
