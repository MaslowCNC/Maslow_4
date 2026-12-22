#!/usr/bin/env python3
"""Per-belt following error on the straight edges of a $BLOG run, split into a speed part and a
constant per-direction part, and the XY error those constant parts alone predict.

Fits, per belt, e = tau*v + c_out (paying out) or tau*v + c_in (reeling in), e = position - target,
over the middle of every axis-aligned cutting stroke (edge_offsets.py's selection).

    python3 belt_offsets.py --config maslow.yaml --blog run-beltlog.csv --gcode job.gcode
"""
import argparse
import re

import numpy as np

import score_run as sr

ap = argparse.ArgumentParser()
ap.add_argument("--config", required=True)
ap.add_argument("--blog", required=True)
ap.add_argument("--gcode", required=True)
ap.add_argument("--trim", type=float, default=10.0)
ap.add_argument("--lines", help="only G-code lines in this range, e.g. 1-35")
a = ap.parse_args()

edges, scale, pos, z = {}, 1.0, [0.0, 0.0], 1.0
for n, raw in enumerate(open(a.gcode), 1):
    s = re.sub(r"\(.*?\)|;.*", "", raw).upper()
    scale = 25.4 if "G20" in s else 1.0 if "G21" in s else scale
    w = dict(re.findall(r"([XYZ])\s*([-+]?[0-9.]+)", s))
    new = [float(w[k]) * scale if k in w else pos[i] for i, k in enumerate("XY")]
    z = float(w["Z"]) * scale if "Z" in w else z
    d = np.subtract(new, pos)
    lo, hi = map(int, a.lines.split("-")) if a.lines else (0, 1 << 30)
    if lo <= n <= hi and re.match(r"G0?1\b", s) and z < 0 and (abs(d[0]) < 1e-6) != (abs(d[1]) < 1e-6):
        edges[n] = d
    pos = new

g = sr.load_geometry(a.config)
t, arm, tgt, P, pwm, line = sr.load_blog(a.blog)
t0, t1 = max(t[arm == k].min() for k in range(4)), min(t[arm == k].max() for k in range(4))
grid = np.arange(t0, t1, 0.002)
T = np.column_stack([np.interp(grid, t[arm == k], tgt[arm == k]) for k in range(4)])
A = np.column_stack([np.interp(grid, t[arm == k], P[arm == k]) for k in range(4)])
k50 = 25
V = np.column_stack([np.convolve(np.gradient(T[:, k], grid), np.ones(k50) / k50, "same") for k in range(4)])
target = sr.solve_xy(g, T)
ln = line[np.clip(np.searchsorted(t, grid), 0, len(t) - 1)]

sel = np.zeros(len(grid), bool)
edge_of = np.full(len(grid), -1)
for n, d in edges.items():
    k = ln == n
    if k.sum() < 20:
        continue
    ax = 0 if abs(d[1]) < 1e-6 else 1
    q = target[k, ax]
    idx = np.flatnonzero(k)[(q > q.min() + a.trim) & (q < q.max() - a.trim)]
    sel[idx] = True
    edge_of[idx] = n

E = A - T
fit = {}
print(f"{'belt':<4} {'tau ms':>7} {'c_out mm':>9} {'c_in mm':>8}   (e = tau*v + c, v > 0 paying out)")
for k in range(4):
    m = sel & (np.abs(V[:, k]) > 1.0)  # moving belts only
    v, e = V[m, k], E[m, k]
    X = np.column_stack([v, v > 0, v < 0]).astype(float)
    tau, c_out, c_in = np.linalg.lstsq(X, e, rcond=None)[0]
    fit[k] = (tau, c_out, c_in)
    print(f"{sr.ARMS[k]:<4} {tau * 1000:>7.1f} {c_out:>+9.3f} {c_in:>+8.3f}")

# XY error per edge: measured, and predicted from the constant per-direction parts only.
print(f"\n{'line':>5} {'dir':>3}  measured across  from c only  from tau*v only")
for n, d in edges.items():
    m = sel & (edge_of == n)
    if m.sum() < 20:
        continue
    ax = 0 if abs(d[1]) < 1e-6 else 1
    dirn = ("+X" if d[0] > 0 else "-X") if ax == 0 else ("+Y" if d[1] > 0 else "-Y")
    meas = sr.offset_from_errors(g, target[m], E[m])[:, 1 - ax].mean()
    Ec = np.column_stack([np.where(V[m, k] > 1, fit[k][1], np.where(V[m, k] < -1, fit[k][2], 0)) for k in range(4)])
    Ev = np.column_stack([fit[k][0] * V[m, k] for k in range(4)])
    pc = sr.offset_from_errors(g, target[m], Ec)[:, 1 - ax].mean()
    pv = sr.offset_from_errors(g, target[m], Ev)[:, 1 - ax].mean()
    print(f"{n:>5} {dirn:>3}  {meas:>+15.3f}  {pc:>+11.3f}  {pv:>+14.3f}")
