#!/usr/bin/env python3
"""How much PWM each belt needs to move, from a $BLOG run at P-only gains (Legacy: $BPID I0 V0).

At steady speed a P-only loop's output is all drive, so fitting |PWM| = a*|v| + b per belt and
direction gives the velocity feed-forward V to use (a, PWM per mm/s) and the constant drive the
split I term will learn (b). On m4 and maslow.local every belt needed a = 18-21, hence V20.

    python3 fit_drive.py run-beltlog.csv [more-beltlog.csv ...]
"""
import sys

import numpy as np

import score_run as sr

for path in sys.argv[1:]:
    t, arm, tgt, pos, pwm, line = sr.load_blog(path)
    print(path)
    for a in range(4):
        m = arm == a
        tt, target, out = t[m], tgt[m], pwm[m].astype(float)
        v = np.convolve(np.gradient(target, tt), np.ones(15) / 15, "same")  # target speed, mm/s
        steady = np.abs(np.gradient(v, tt)) < 20  # leave out accelerations
        for name, sel in (("paying out", v > 3), ("reeling in", v < -3)):
            k = sel & steady
            if k.sum() < 50:
                print(f"  {sr.ARMS[a]} {name}: too few steady samples")
                continue
            A = np.column_stack([np.abs(v[k]), np.ones(k.sum())])
            slope, offset = np.linalg.lstsq(A, np.abs(out[k]), rcond=None)[0]
            print(f"  {sr.ARMS[a]} {name:10s} |PWM| = {slope:5.1f} * |v| {offset:+6.1f}"
                  f"   ({k.sum()} samples, {np.abs(v[k]).min():.0f}-{np.abs(v[k]).max():.0f} mm/s)")
