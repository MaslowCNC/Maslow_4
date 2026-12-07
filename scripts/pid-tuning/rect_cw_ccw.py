#!/usr/bin/env python3
"""Rectangle test: does the error across a stroke follow its direction or its position?

At each height the same rectangle is traced clockwise, then counter-clockwise, `--pairs` times,
starting and ending at the middle of the left edge so every horizontal stroke is complete and
away from the plunge. CW runs the top edge +X and the bottom edge -X; CCW the reverse. So at one
height, a difference between CW and CCW is direction; the same at both heights, position.

    python3 rect_cw_ccw.py > rect-cw-ccw.gcode

With --ccw-dy the CCW lap is a second rectangle that much higher instead (for cuts, so each lap
is in fresh material). --high none leaves out the second height.
"""
import argparse
import textwrap

p = argparse.ArgumentParser()
p.add_argument("--x0", type=float, default=0.0, help="left edge, inches (work)")
p.add_argument("--width", type=float, default=5.0)
p.add_argument("--height", type=float, default=2.0)
p.add_argument("--low", type=float, default=-2.0, help="bottom edge of the low rectangle")
p.add_argument("--high", default="16.5", help="bottom edge of the high rectangle, or none")
p.add_argument("--ccw-dy", type=float, default=0.0, help="put the CCW lap on its own rectangle this far above")
p.add_argument("--pairs", type=int, default=2, help="CW+CCW pairs per height")
p.add_argument("--feed", type=float, default=47.2441, help="in/min (1200 mm/min, as test-4)")
p.add_argument("--plunge", type=float, default=18.3745)
p.add_argument("--cut-z", type=float, default=-0.01)
p.add_argument("--safe-z", type=float, default=0.1965)
a = p.parse_args()

f = lambda v: f"{v:.4f}"
x0, x1 = a.x0, a.x0 + a.width
# The firmware refuses lines much over 120 characters (error 14), comments included
args = (f"rect_cw_ccw.py --x0 {a.x0} --width {a.width} --height {a.height} --low {a.low} --high {a.high} "
        f"--ccw-dy {a.ccw_dy} --pairs {a.pairs} --feed {a.feed} --cut-z {a.cut_z} --safe-z {a.safe_z}")
out = ["; Rectangle CW then CCW: error across a stroke by direction and position"]
out += [f"; {part}" for part in textwrap.wrap(args, 90)]
out += [
    "G20 ; inches",
    "G90 ; absolute",
    "M3 S12000",
    f"G0 Z{f(a.safe_z)} F236.2205",
]
heights = [("low", a.low)] + ([] if a.high.lower() == "none" else [("high", float(a.high))])


def lap(y0):
    y1, ym = y0 + a.height, y0 + a.height / 2
    return ym, [(x0, y1), (x1, y1), (x1, y0), (x0, y0), (x0, ym)], [(x0, y0), (x1, y0), (x1, y1), (x0, y1), (x0, ym)]


def plunge(name, y0, ym):
    return [f"; === {name}: Y {f(y0)} to {f(y0 + a.height)} ===", f"G0 X{f(x0)} Y{f(ym)}", f"G1 Z{f(a.cut_z)} F{f(a.plunge)}"]


for name, y0 in heights:
    ym, cw, _ = lap(y0)
    ym2, _, ccw = lap(y0 + a.ccw_dy)
    out += plunge(name, y0, ym)
    for i in range(a.pairs):
        for d, pts in (("CW", cw), ("CCW", ccw)):
            if d == "CCW" and a.ccw_dy:
                out += [f"G0 Z{f(a.safe_z)} F236.2205"] + plunge(f"{name} CCW", y0 + a.ccw_dy, ym2)
            elif d == "CW" and a.ccw_dy and i > 0:
                out += [f"G0 Z{f(a.safe_z)} F236.2205"] + plunge(name, y0, ym)
            out.append(f"; {name} {d} {i + 1}")
            out += [f"G1 X{f(x)} Y{f(y)}" + (f" F{f(a.feed)}" if j == 0 else "") for j, (x, y) in enumerate(pts)]
    out.append(f"G0 Z{f(a.safe_z)} F236.2205")
out += ["M05", "M30"]
print("\n".join(out))
