#!/usr/bin/env python3
"""Numerical parts of the background-notes Tasks.

  Task 3.2(c)  second difference D2 of sin x at x = 1, h = 0.1 ... 0.0125
  Task 3.5     the same for h = 1e-1 ... 1e-10 (where round-off takes over)
  Task 4.1     forward and backward Euler for u' = -50 u, u(0) = 1, on [0, 1]

usage: python3 tasks_numeric.py      (prints every table used in the solutions)
"""
import math

f, x = math.sin, 1.0
exact2 = -math.sin(1.0)                     # f''(1) for f = sin


def d2(h):
    return (f(x - h) - 2.0 * f(x) + f(x + h)) / (h * h)


# ---------------------------------------------------------------- Task 3.2(c)
print("Task 3.2(c): |D2 f - f''| for f = sin x at x = 1")
print(f"{'h':>8} {'error':>12} {'ratio':>7} {'p':>6} {'(h^2/12)|f4|':>13}")
prev = None
for h in (0.1, 0.05, 0.025, 0.0125):
    e = abs(d2(h) - exact2)
    pred = h * h / 12 * abs(math.sin(1.0))  # leading error term, f'''' = sin
    if prev is None:
        print(f"{h:8.4f} {e:12.4e} {'-':>7} {'-':>6} {pred:13.4e}")
    else:
        print(f"{h:8.4f} {e:12.4e} {prev / e:7.3f} {math.log2(prev / e):6.3f} {pred:13.4e}")
    prev = e

# ---------------------------------------------------------------- Task 3.5
print("\nTask 3.5: |D2 f - f''| for h = 1e-1 ... 1e-10")
eps = 2.0 ** -52
rows = []
for k in range(1, 11):
    h = 10.0 ** -k
    e = abs(d2(h) - exact2)
    model = h * h / 12 * abs(math.sin(1.0)) + 4 * eps * abs(math.sin(1.0)) / (h * h)
    rows.append((h, e, model))
    print(f"h = 1e-{k:<2d}  error = {e:.3e}   model h^2|f4|/12 + 4 eps|f|/h^2 = {model:.3e}")
hopt = (48 * eps) ** 0.25
print(f"optimal h from the model: (48 eps)^(1/4) = {hopt:.2e}")
print("pgfplots coordinates (h, error):")
print(" ".join(f"({h:.0e},{e:.3e})" for h, e, _ in rows))
print("pgfplots coordinates (h, model):")
print(" ".join(f"({h:.0e},{m:.3e})" for h, _, m in rows))

# ---------------------------------------------------------------- Task 4.1
lam = 50.0
print("\nTask 4.1(b): forward Euler, |u(1)| for dt = 1/n (theory: stable iff dt <= 2/lambda = 0.04)")
for n in (20, 23, 24, 25, 26, 30, 50):
    dt = 1.0 / n
    g = 1.0 - lam * dt
    u = g ** n
    print(f"n = {n:3d}  dt = {dt:.5f}  g = 1 - lambda dt = {g:+.4f}   u(1) = {u:+.3e}")

print("\nTask 4.1(c): forward Euler, relative error at t = 1 (exact e^-50 = %.4e)" % math.exp(-lam))
prev = None
for n in (1000, 2000, 4000, 8000, 16000, 32000):
    dt = 1.0 / n
    u = (1.0 - lam * dt) ** n
    rel = abs(u - math.exp(-lam)) / math.exp(-lam)
    p = "-" if prev is None else f"{math.log2(prev / rel):.3f}"
    print(f"dt = {dt:.3e}  u(1) = {u:.4e}  relative error = {rel:.4e}  p = {p}")
    prev = rel

print("\nTask 4.1(c): forward Euler, max abs error over [0, 1]")
prev = None
for n in (1000, 2000, 4000, 8000, 16000, 32000):
    dt = 1.0 / n
    u, err = 1.0, 0.0
    for k in range(1, n + 1):
        u *= 1.0 - lam * dt
        err = max(err, abs(u - math.exp(-lam * k * dt)))
    p = "-" if prev is None else f"{math.log2(prev / err):.3f}"
    print(f"dt = {dt:.3e}  max error = {err:.4e}  p = {p}")
    prev = err

print("\nTask 4.1(d): backward Euler, u(1) for large dt")
for n in (1, 2, 5, 10, 20, 24, 25, 100):
    dt = 1.0 / n
    g = 1.0 / (1.0 + lam * dt)
    print(f"n = {n:3d}  dt = {dt:.4f}  g = 1/(1 + lambda dt) = {g:.4f}  u(1) = {g ** n:.3e}")
