import sys
import numpy as np

print(f"{'file':26s} {'ts (us)':>10s} {'bandwidth (MB/s)':>18s}")
for f in sys.argv[1:]:
    d = np.atleast_2d(np.loadtxt(f, delimiter=",", skiprows=2))
    m, t = d[:, 0], d[:, 3] * 1e-6
    small = m <= 64
    big = m >= (1 << 20)
    ts = t[small].mean() if small.any() else float("nan")
    if big.sum() >= 2:
        bw = 1.0 / np.polyfit(m[big], t[big], 1)[0] / 1e6
        bw_s = f"{bw:18.1f}"
    else:
        bw_s = f"{'(incomplete)':>18s}"
    print(f"{f.split('/')[-1]:26s} {ts*1e6:10.1f} {bw_s}")
