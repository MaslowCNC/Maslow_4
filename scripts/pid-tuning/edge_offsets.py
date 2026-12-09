#!/usr/bin/env python3
"""Mean cross-track error on each straight edge of a $BLOG run.

For every axis-aligned cutting G1 line, averages the spool-side error (actual - commanded) across
the stroke: Y for horizontal edges, X for vertical ones, leaving out `--trim` mm at each end so
corners don't count. Rows are labelled with the last "; label" comment before the line (as
rect_cw_ccw.py writes them).

    python3 edge_offsets.py --config maslow.yaml --blog run-beltlog.csv --gcode rect-cw-ccw.gcode
"""
import argparse
import re

import numpy as np

import score_run as sr

ap = argparse.ArgumentParser()
ap.add_argument("--config", required=True)
ap.add_argument("--blog", required=True)
ap.add_argument("--gcode", required=True)
ap.add_argument("--trim", type=float, default=10.0, help="mm left out at each end of a stroke")
a = ap.parse_args()

# G-code: each line's start and end point (mm, work) and label.
edges, label, scale, pos, z = {}, "", 1.0, [0.0, 0.0], 1.0
for n, raw in enumerate(open(a.gcode), 1):
    m = re.match(r"\s*;\s*(.*)", raw)
    if m:
        label = m.group(1).strip()
        continue
    s = re.sub(r"\(.*?\)|;.*", "", raw).upper()
    scale = 25.4 if "G20" in s else 1.0 if "G21" in s else scale
    w = dict(re.findall(r"([XYZ])\s*([-+]?[0-9.]+)", s))
    new = [float(w[k]) * scale if k in w else pos[i] for i, k in enumerate("XY")]
    z = float(w["Z"]) * scale if "Z" in w else z
    if re.match(r"G0?1\b", s) and z < 0 and new != pos:
        edges[n] = (label, np.array(pos), np.array(new))
    pos = new

g = sr.load_geometry(a.config)
t, arm, tgt, P, pwm, line = sr.load_blog(a.blog)
t0, t1 = max(t[arm == k].min() for k in range(4)), min(t[arm == k].max() for k in range(4))
grid = np.arange(t0, t1, 0.002)
T = np.column_stack([np.interp(grid, t[arm == k], tgt[arm == k]) for k in range(4)])
A = np.column_stack([np.interp(grid, t[arm == k], P[arm == k]) for k in range(4)])
target = sr.solve_xy(g, T)
err = sr.offset_from_errors(g, target, A - T)
ln = line[np.clip(np.searchsorted(t, grid), 0, len(t) - 1)]

rows = []
for n, (lab, p0, p1) in edges.items():
    d = p1 - p0
    horizontal = abs(d[1]) < 1e-6
    if not (horizontal or abs(d[0]) < 1e-6):
        continue
    k = ln == n
    if k.sum() < 20:
        continue
    ax = 0 if horizontal else 1
    q = target[k, ax]
    lo, hi = sorted((q.min(), q.max()))
    keep = (q > lo + a.trim) & (q < hi - a.trim)
    if keep.sum() < 20:
        continue
    e = err[k][keep, 1 - ax]
    edge = ("+X" if d[0] > 0 else "-X") if horizontal else ("+Y" if d[1] > 0 else "-Y")
    rows.append((lab, n, edge, float(np.median(target[k, 1 - ax])), float(e.mean()), float(e.std()), int(keep.sum())))

print(f"{'label':<14}{'line':>5} {'dir':>3} {'across (mm)':>12} {'mean err':>9} {'sd':>6} {'n':>5}")
for r in rows:
    print(f"{r[0]:<14}{r[1]:>5} {r[2]:>3} {r[3]:>12.1f} {r[4]:>+9.3f} {r[5]:>6.3f} {r[6]:>5}")

print("\nHorizontal edges, mean Y error by height and direction (mm):")
for h in sorted({r[0].split()[0] for r in rows}):
    hs = [r for r in rows if r[0].split()[0] == h and r[2] in ("+X", "-X")]
    for edge_y in sorted({round(r[3]) for r in hs}):
        for dirn in ("+X", "-X"):
            v = [r[4] for r in hs if round(r[3]) == edge_y and r[2] == dirn]
            if v:
                print(f"  {h:<5} Y={edge_y:>7} {dirn}: {np.mean(v):+.3f}  ({', '.join(f'{x:+.3f}' for x in v)})")
print("\nVertical edges, mean X error by height and direction (mm):")
for h in sorted({r[0].split()[0] for r in rows}):
    vs = [r for r in rows if r[0].split()[0] == h and r[2] in ("+Y", "-Y")]
    for edge_x in sorted({round(r[3]) for r in vs}):
        for dirn in ("+Y", "-Y"):
            v = [r[4] for r in vs if round(r[3]) == edge_x and r[2] == dirn]
            if v:
                print(f"  {h:<5} X={edge_x:>7} {dirn}: {np.mean(v):+.3f}  ({', '.join(f'{x:+.3f}' for x in v)})")
