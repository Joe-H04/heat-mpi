#!/usr/bin/env python3
"""Compare two field files: largest absolute difference and number of differing values.

usage: python3 scripts/compare_fields.py a.bin b.bin
"""
import sys

import numpy as np

if len(sys.argv) != 3:
    sys.exit(__doc__)
a = np.fromfile(sys.argv[1], dtype="<f8")
b = np.fromfile(sys.argv[2], dtype="<f8")
if a.size != b.size:
    print(f"different sizes: {a.size} vs {b.size} values")
    sys.exit(1)
d = np.abs(a - b)
n = int(np.count_nonzero(a != b))
print(f"max_abs_diff={d.max():.3e} differing_values={n} of {a.size}")
sys.exit(0 if n == 0 else 1)
