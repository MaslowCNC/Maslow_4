#!/usr/bin/env python3
"""One row per $BLOG run: edge offsets by direction, cross-track, lag, corners, overshoot, hold.

    python3 compare_runs.py --config m.yaml --gcode job.gcode run1 run2 ...   (run = <name>-beltlog.csv prefix)
"""
import argparse
import contextlib
import io
import os
import subprocess
import sys

import numpy as np

import score_run as sr

ap = argparse.ArgumentParser()
ap.add_argument("--config", required=True)
ap.add_argument("--gcode", required=True)
ap.add_argument("runs", nargs="+")
a = ap.parse_args()
g = sr.load_geometry(a.config)
zline = sr.gcode_line_z(a.gcode)
here = sys.path[0]

print(f"{'run':<16}{'+X':>7}{'-X':>7}{'+Y':>7}{'-Y':>7} | {'xt med':>6}{'p90':>6}{'max':>6} | {'lag':>6} | "
      f"{'crn med':>7}{'p90':>6}{'max':>6} | {'ovs med':>7}{'p90':>6} | hold p90")
for run in a.runs:
    out = subprocess.run([sys.executable, f"{here}/edge_offsets.py", "--config", a.config, "--blog",
                          f"{run}-beltlog.csv", "--gcode", a.gcode], capture_output=True, text=True).stdout
    by = {}
    for line in out.splitlines():
        parts = line.split()
        for i, p in enumerate(parts):
            if p in ("+X", "-X", "+Y", "-Y") and i + 2 < len(parts):
                try:
                    by.setdefault(p, []).append(float(parts[i + 2]))
                except ValueError:
                    pass
                break
    with contextlib.redirect_stdout(io.StringIO()):
        r = sr.score_blog(g, f"{run}-beltlog.csv", zline)
    xt, lag, crn, ovs = r["cross_track"], r["lag"], r["corner"], r["overshoot_all"]
    hold = [r["hold"][k].get("err_p90", r["hold"][k].get("abs_err_p90", float("nan"))) for k in sr.ARMS]
    d = lambda k: f"{np.mean(by[k]):+7.3f}" if k in by else f"{'-':>7}"
    print(f"{os.path.basename(run):<16}{d('+X')}{d('-X')}{d('+Y')}{d('-Y')} | {xt['median']:6.3f}{xt['p90']:6.3f}{xt['max']:6.3f} | "
          f"{lag['median']:+6.2f} | {crn['median']:7.3f}{crn['p90']:6.3f}{crn['max']:6.3f} | "
          f"{ovs['median']:7.3f}{ovs['p90']:6.3f} | {' '.join(f'{h:.2f}' for h in hold)}")
