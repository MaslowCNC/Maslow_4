#!/usr/bin/env python3
"""Score one run of the belt position loop: how far the encoder-implied XY path strays from the
commanded one. For comparing runs while tuning $BPID gains (/pid-tuning skill).

    score_run.py --config maslow.yaml --blog beltlog.csv [--json out.json] [--gcode job.nc]
    score_run.py --config maslow.yaml --log run.log [--gcode job.nc]

--blog  the firmware's $BLOG capture: target, position and PID output of each belt at its encoder
        reads (by default one read in four, each belt every 8 to 12 ms). Gives every metric below.
--log   a tune_run.mjs .log: 50 ms status reports (MPos, BE, WCO). Coarser: cross-track and
        lag only. With --gcode, cross-track is measured against the G-code path (G0/G1; arcs as
        chords), else against the MPos trail.
--config anchors and arm geometry (the kinematics: MaslowKinematics: block of the machine's yaml).

Spool side only: the actual position is the commanded one plus the least-squares XY offset of the
four belt errors (encoder minus target), as in the UI's red trace (job-trace.js). Slack, belt
stretch and sled friction don't show.

Only cutting counts for the path metrics: work Z below 0. Moves with Z up only
matter for where they arrive. With --gcode, $BLOG samples are tagged by the Z of their G-code line;
the 50 ms log uses MPos Z - WCO Z. Without --gcode a $BLOG capture is scored as all cutting.

Metrics (mm, s), cutting only unless said:
  cross-track  distance from the actual point to the commanded path (median, p90, p99, max)
  lag          actual minus commanded, along the direction of travel, while moving (median, p90)
  events       each end of a straight stroke (a stop or a corner > 25 deg):
               overshoot = furthest the actual point gets past the stroke's end, along the stroke,
                           beyond the target's own progress that way (so a curve isn't overshoot)
               corner    = max cross-track from 0.3 s before to 0.5 s after
               settle    = for stops: time until the actual point stays within 0.05 mm of the target
  arrival      Z-up stops: distance from the target once the move has stopped (final)
  hold         while the target is still: PWM sign flips per second (chatter), |error| p90
"""
import argparse
import csv
import json
import math
import re
import sys

import numpy as np

ARMS = ["TL", "TR", "BL", "BR"]


# ---------------------------------------------------------------- geometry

def load_geometry(path):
    """Anchors (x, y, z), armLength, beltEndExtension from a FluidNC yaml (MaslowKinematics block)."""
    text = open(path).read()
    block = text[text.index("MaslowKinematics:"):]
    val = lambda k: float(re.search(rf"\b{k}:\s*([-0-9.eE]+)", block).group(1))
    anchors = np.array([[val(f"{a}X"), val(f"{a}Y"), val(f"{a}Z")] for a in ("tl", "tr", "bl", "br")])
    g = {"anchors": anchors, "arm": val("armLength"), "ext": val("beltEndExtension")}
    a = anchors
    A = (a[1, 1] - a[2, 1]) / (a[1, 0] - a[2, 0])  # TR-BL diagonal
    B = (a[3, 1] - a[0, 1]) / (a[3, 0] - a[0, 0])  # BR-TL diagonal
    cx = (a[3, 1] - B * a[3, 0] + A * a[1, 0] - a[1, 1]) / (A - B)
    g["centre"] = np.array([cx, A * (cx - a[1, 0]) + a[1, 1]])
    return g


def belt_lengths(g, p, z=0.0):
    """MaslowKinematics::compute for machine XY points p (n, 2) -> (n, 4)."""
    q = p + g["centre"]
    d = q[:, None, :] - g["anchors"][None, :, :2]
    xy = np.linalg.norm(d, axis=2) - (g["ext"] + g["arm"])
    c = z + g["anchors"][None, :, 2]
    return np.sqrt(xy**2 + c**2)


def units(g, p):
    """Unit vectors from each anchor to the sled, (n, 4, 2)."""
    d = (p + g["centre"])[:, None, :] - g["anchors"][None, :, :2]
    return d / np.linalg.norm(d, axis=2)[:, :, None]


def offset_from_errors(g, p, e):
    """Least-squares XY offset explaining belt errors e (n, 4) at points p (n, 2), as job-trace.js."""
    U = units(g, p)
    UtU = np.einsum("nik,nil->nkl", U, U)
    Ute = np.einsum("nik,ni->nk", U, e)
    return np.linalg.solve(UtU, Ute[:, :, None])[:, :, 0]


def solve_xy(g, L, guess=None):
    """XY (machine coords) whose belt lengths best match L (n, 4): Gauss-Newton."""
    p = np.zeros((len(L), 2)) if guess is None else guess.copy()
    for _ in range(12):
        r = belt_lengths(g, p) - L
        U = units(g, p)
        p -= np.linalg.solve(np.einsum("nik,nil->nkl", U, U), np.einsum("nik,ni->nk", U, r)[:, :, None])[:, :, 0]
    return p


# ---------------------------------------------------------------- path helpers

def resample_by_length(t, p, step=0.2):
    """Points every `step` mm of travel along p, with their times."""
    s = np.concatenate([[0], np.cumsum(np.linalg.norm(np.diff(p, axis=0), axis=1))])
    # also keep every point where the path stops, so a corner's vertex isn't cut
    still = np.r_[True, np.linalg.norm(np.diff(p, axis=0), axis=1) < 1e-4]
    keep = [0]
    for i in range(1, len(s)):
        if s[i] - s[keep[-1]] >= step or (still[i] and not still[i - 1]):
            keep.append(i)
    if keep[-1] != len(s) - 1:
        keep.append(len(s) - 1)
    return t[keep], p[keep]


def path_distance(q, path, qt=None, pt=None, window=1.5):
    """Distance of points q (n, 2) to the polyline path (m, 2). With times, only segments within
    `window` s of each point count (so a path that crosses itself doesn't hide an error)."""
    a, b = path[:-1], path[1:]
    ab = b - a
    ab2 = np.maximum((ab**2).sum(1), 1e-12)
    out = np.empty(len(q))
    for i, x in enumerate(q):
        if qt is not None:
            lo, hi = np.searchsorted(pt, [qt[i] - window, qt[i] + window])
            lo, hi = max(lo - 1, 0), min(hi, len(a))
            if hi <= lo:
                out[i] = np.nan
                continue
            aa, bb, bb2 = a[lo:hi], ab[lo:hi], ab2[lo:hi]
        else:
            aa, bb, bb2 = a, ab, ab2
        u = np.clip(((x - aa) * bb).sum(1) / bb2, 0, 1)
        out[i] = np.sqrt((((aa + u[:, None] * bb) - x) ** 2).sum(1)).min()
    return out


def strokes(t, p, still_speed=0.5, turn_deg=25.0):
    """Ends of straight strokes in the commanded path: (index into t, incoming unit direction, kind)."""
    v = np.gradient(p, t, axis=0)
    speed = np.linalg.norm(v, axis=1)
    moving = speed > still_speed
    events = []
    i, n = 0, len(t)
    while i < n:
        if not moving[i]:
            i += 1
            continue
        start = i
        # direction from the first ~1 mm of the stroke
        j = i
        while j < n and moving[j] and np.linalg.norm(p[j] - p[start]) < 1.0:
            j += 1
        if j >= n or not moving[j]:
            i = j
            continue
        u = (p[j] - p[start]) / np.linalg.norm(p[j] - p[start])
        k = j
        while k < n and moving[k]:
            d = v[k] / max(speed[k], 1e-9)
            if math.degrees(math.acos(np.clip(d @ u, -1, 1))) > turn_deg:
                break
            k += 1
        end = min(k, n - 1)
        if np.linalg.norm(p[end] - p[start]) >= 2.0:
            seg = p[end] - p[start]
            events.append((end, seg / np.linalg.norm(seg), "stop" if end >= n - 1 or not moving[end] else "corner"))
        i = k
    return events


def stats(x):
    x = np.asarray(x, float)
    x = x[np.isfinite(x)]
    if len(x) == 0:
        return {}
    return {"median": float(np.median(x)), "p90": float(np.percentile(x, 90)), "p99": float(np.percentile(x, 99)), "max": float(x.max()), "n": int(len(x))}


# ---------------------------------------------------------------- $BLOG capture

def load_blog(path):
    rows = list(csv.DictReader(open(path)))
    arm = np.array([int(r["arm"]) for r in rows])
    t = np.array([int(r["us"]) for r in rows]) / 1e6
    tgt = np.array([float(r["target"]) for r in rows])
    pos = np.array([float(r["position"]) for r in rows])
    pwm = np.array([int(r["pwm"]) for r in rows])
    line = np.array([int(r["line"]) for r in rows])
    return t, arm, tgt, pos, pwm, line


def score_blog(g, path, zline=None, dt=0.002, gap=0.03):
    t, arm, tgt, pos, pwm, line = load_blog(path)
    t0, t1 = max(t[arm == a].min() for a in range(4)), min(t[arm == a].max() for a in range(4))
    grid = np.arange(t0, t1, dt)
    T = np.empty((len(grid), 4))
    P = np.empty((len(grid), 4))
    ok = np.ones(len(grid), bool)
    for a in range(4):
        ta = t[arm == a]
        T[:, a] = np.interp(grid, ta, tgt[arm == a])
        P[:, a] = np.interp(grid, ta, pos[arm == a])
        # no samples while the loop wasn't running: don't interpolate across those gaps
        k = np.clip(np.searchsorted(ta, grid), 1, len(ta) - 1)
        ok &= (ta[k] - ta[k - 1]) < gap
    grid, T, P = grid[ok], T[ok], P[ok]
    target = solve_xy(g, T)
    actual = target + offset_from_errors(g, target, P - T)
    if zline is None:
        cutting = np.ones(len(grid), bool)
    else:
        ln = line[np.clip(np.searchsorted(t, grid), 0, len(t) - 1)]
        cutting = (ln > 0) & (zline[np.clip(ln, 0, len(zline) - 1)] < 0)
    res = analyse(grid, target, actual, cutting, t, arm, tgt, pos, pwm, line)
    # Commanded speeds while cutting, smoothed over 50 ms: tool (XY) and each belt, mm/min. The
    # planner applies F to the norm of the belt speeds, not to the tool speed (BACKLOG).
    k = max(1, int(0.05 / dt))
    sm = lambda x: np.convolve(x, np.ones(k) / k, "same")
    vxy = np.hypot(sm(np.gradient(target[:, 0], grid)), sm(np.gradient(target[:, 1], grid))) * 60
    vb = np.column_stack([sm(np.gradient(T[:, a], grid)) for a in range(4)]) * 60
    mv = cutting & (vxy > 120)
    res["speed"] = {"xy": stats(vxy[mv]), "belt_norm": stats(np.linalg.norm(vb[mv], axis=1)),
                    "belt_max": {ARMS[a]: round(float(np.abs(vb[mv, a]).max()), 0) for a in range(4)},
                    "belt_all_max": round(float(np.abs(vb).max()), 0)}
    return res


def analyse(grid, target, actual, cutting, t=None, arm=None, tgt=None, pos=None, pwm=None, line=None):
    res = {"cutting_s": round(float(cutting.sum() * np.median(np.diff(grid))), 1)}
    err = actual - target
    v = np.gradient(target, grid, axis=0)
    speed = np.linalg.norm(v, axis=1)
    mv = (speed > 2.0) & cutting
    u = v[mv] / speed[mv, None]
    res["lag"] = stats(-(err[mv] * u).sum(1))  # positive = behind

    pt, pp = resample_by_length(grid, target)
    step = max(1, int(0.004 / np.median(np.diff(grid))))
    sel = np.where(cutting)[0][::step]
    ct = path_distance(actual[sel], pp, grid[sel], pt)
    res["cross_track"] = stats(ct)

    ev = []
    for idx, u_in, kind in strokes(grid, target):
        P = target[idx]
        tE = grid[idx]
        # until the target has moved 3 mm on, or 0.5 s
        after = np.where((grid >= tE) & (grid <= tE + 0.5))[0]
        moved = np.linalg.norm(target[after] - P, axis=1)
        after = after[: np.argmax(moved > 3.0)] if (moved > 3.0).any() else after
        if len(after) == 0:
            continue
        # past the stroke's end along its direction, beyond where the target itself goes (on a
        # curve the target keeps moving that way, and following it isn't overshoot)
        over = float(((actual[after] - P) @ u_in - np.maximum((target[after] - P) @ u_in, 0)).max())
        w = (grid >= tE - 0.3) & (grid <= tE + 0.5)
        corner = float(np.nanmax(path_distance(actual[w][::2], pp, grid[w][::2], pt))) if w.any() else float("nan")
        e = {"t": round(float(tE), 3), "kind": kind, "dir": [round(float(u_in[0]), 2), round(float(u_in[1]), 2)],
             "overshoot": round(over, 3), "corner": round(corner, 3)}
        if kind == "stop":
            still = np.where((grid >= tE) & (np.linalg.norm(target - P, axis=1) < 0.01))[0]
            still = still[: np.argmax(np.diff(still) > 1) + 1] if (np.diff(still) > 1).any() else still
            if len(still) > 10:
                d = np.linalg.norm(actual[still] - P, axis=1)
                outside = np.where(d > 0.05)[0]
                e["settle"] = round(float(grid[still[outside[-1]]] - tE) if len(outside) else 0.0, 3)
                e["settled"] = bool(len(outside) == 0 or outside[-1] < len(still) - 1)
                e["final"] = round(float(d[-1]), 3)
        if line is not None:
            e["line"] = int(line[np.argmin(np.abs(t - tE))])
        # a stroke that was cutting as it ended
        e["cutting"] = bool(cutting[max(idx - 1, 0)])
        ev.append(e)
    res["events"] = ev
    cut = [e for e in ev if e["cutting"]]
    negy = [e for e in cut if e["dir"][1] < -0.7]
    res["overshoot_all"] = stats([e["overshoot"] for e in cut])
    res["overshoot_negY"] = stats([e["overshoot"] for e in negy])
    res["corner"] = stats([e["corner"] for e in cut])
    res["settle"] = stats([e["settle"] for e in cut if "settle" in e])
    res["arrival"] = stats([e["final"] for e in ev if not e["cutting"] and "final" in e])

    if pwm is not None:
        hold = {}
        for a in range(4):
            m = arm == a
            ta, ga, pa, wa = t[m], tgt[m], pos[m], pwm[m]
            still = np.abs(np.gradient(ga, ta)) < 0.05
            if still.sum() < 50:
                continue
            flips = (np.diff(np.sign(wa[still])) != 0).sum()
            dur = still.sum() * np.median(np.diff(ta))
            hold[ARMS[a]] = {"flips_per_s": round(float(flips / dur), 1), "err_p90": round(float(np.percentile(np.abs(pa[still] - ga[still]), 90)), 3),
                             "sat_pct": round(float(100 * (np.abs(wa) >= 1023).mean()), 2)}
        res["hold"] = hold
    return res


# ---------------------------------------------------------------- tune_run.mjs log

def load_log(path):
    out = []
    wco = np.zeros(3)
    for raw in open(path, errors="replace"):
        parts = raw.rstrip("\n").split("\t", 2)
        if len(parts) < 3 or not parts[2].startswith("<"):
            continue
        rep = parts[2].strip("<>").split("|")
        f = {k: v for k, _, v in (x.partition(":") for x in rep[1:])}
        if "WCO" in f:
            wco = np.array([float(x) for x in f["WCO"].split(",")[:3]])
        if "MPos" not in f or "BE" not in f:
            continue
        mpos = np.array([float(x) for x in f["MPos"].split(",")[:3]])
        be = [float(x) for x in f["BE"].split(",")]
        out.append((int(parts[0]) / 1000, rep[0], mpos, wco.copy(), be, f.get("SD", "")))
    return out


def gcode_path(path):
    """Work-coordinate XY polyline of the G-code's moves (G0/G1; G2/G3 as chords)."""
    x = y = 0.0
    absolute, scale = True, 1.0
    pts = [(x, y)]
    for raw in open(path, errors="replace"):
        s = re.sub(r"\(.*?\)|;.*", "", raw).upper()
        if "G20" in s:
            scale = 25.4
        if "G21" in s:
            scale = 1.0
        if re.search(r"G90(?!\.)", s):
            absolute = True
        if re.search(r"G91(?!\.)", s):
            absolute = False
        words = dict(re.findall(r"([XY])\s*([-+]?[0-9.]+)", s))
        if not words:
            continue
        nx = float(words["X"]) * scale if "X" in words else (x if absolute else 0)
        ny = float(words["Y"]) * scale if "Y" in words else (y if absolute else 0)
        x, y = (nx, ny) if absolute else (x + nx, y + ny)
        pts.append((x, y))
    return np.array(pts)


def gcode_line_z(path):
    """Work Z (mm) in effect after each line of the file, indexed by 1-based line number."""
    z, scale = 0.0, 1.0
    zs = [z]
    for raw in open(path, errors="replace"):
        s = re.sub(r"\(.*?\)|;.*", "", raw).upper()
        if "G20" in s:
            scale = 25.4
        if "G21" in s:
            scale = 1.0
        m = re.search(r"Z\s*([-+]?[0-9.]+)", s)
        if m:
            z = float(m.group(1)) * scale
        zs.append(z)
    return np.array(zs)


def score_log(g, path, gcode=None):
    recs = [r for r in load_log(path) if r[1].startswith("Run") or r[1].startswith("Jog") or r[1].startswith("Idle")]
    if not recs:
        sys.exit("no status reports with MPos and BE in " + path)
    t = np.array([r[0] for r in recs])
    mpos = np.array([r[2][:2] for r in recs])
    wco = np.array([r[3][:2] for r in recs])
    be = np.array([r[4] for r in recs])
    wz = np.array([r[2][2] - r[3][2] for r in recs])
    run = np.array([r[1].startswith("Run") for r in recs]) & (wz < 0)
    actual = mpos + offset_from_errors(g, mpos, be)
    res = {}
    v = np.gradient(mpos, t, axis=0)
    speed = np.linalg.norm(v, axis=1)
    mv = run & (speed > 2.0)
    u = v[mv] / speed[mv, None]
    res["lag"] = stats(-((actual - mpos)[mv] * u).sum(1))
    if gcode:
        gp = gcode_path(gcode)
        res["cross_track"] = stats(path_distance((actual - wco)[run], gp))
        res["cross_track_basis"] = "gcode"
    else:
        tp, pp = resample_by_length(t[run], mpos[run])
        res["cross_track"] = stats(path_distance(actual[run], pp, t[run], tp))
        res["cross_track_basis"] = "MPos trail (50 ms: corners between reports are cut)"
    res["belt_error"] = {ARMS[a]: stats(np.abs(be[run, a])) for a in range(4)}
    return res


# ---------------------------------------------------------------- output

def fmt(s, keys=("median", "p90", "max")):
    return "  ".join(f"{k} {s[k]:.3f}" for k in keys if k in s) if s else "-"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--config", required=True)
    ap.add_argument("--blog")
    ap.add_argument("--log")
    ap.add_argument("--gcode")
    ap.add_argument("--json")
    ap.add_argument("--events", action="store_true", help="list every stop and corner")
    a = ap.parse_args()
    g = load_geometry(a.config)
    out = {}
    if a.blog:
        r = out["blog"] = score_blog(g, a.blog, gcode_line_z(a.gcode) if a.gcode else None)
        print(f"$BLOG {a.blog}   ({r['cutting_s']} s cutting)")
        sp = r["speed"]
        print(f"  speed (mm/min) tool {fmt(sp['xy'], ('median', 'p90', 'max'))}   belt-space norm median {sp['belt_norm']['median']:.0f}")
        print(f"                 fastest belt while cutting {max(sp['belt_max'].values()):.0f}, any time {sp['belt_all_max']:.0f}")
        print(f"  cross-track    {fmt(r['cross_track'], ('median', 'p90', 'p99', 'max'))}")
        print(f"  lag            {fmt(r['lag'])}")
        print(f"  overshoot all  {fmt(r['overshoot_all'])}   ({r['overshoot_all'].get('n', 0)} events)")
        print(f"  overshoot -Y   {fmt(r['overshoot_negY'])}   ({r['overshoot_negY'].get('n', 0)} events)")
        print(f"  corner         {fmt(r['corner'])}")
        print(f"  settle (s)     {fmt(r['settle'])}")
        print(f"  arrival Z-up   {fmt(r['arrival'])}   ({r['arrival'].get('n', 0)} stops)")
        for arm, h in r.get("hold", {}).items():
            print(f"  hold {arm}        flips/s {h['flips_per_s']:5.1f}  |err| p90 {h['err_p90']:.3f}  saturated {h['sat_pct']}%")
        if a.events:
            for e in r["events"]:
                print("   ", e)
    if a.log:
        r = out["log"] = score_log(g, a.log, a.gcode)
        print(f"log {a.log}   (cutting only)")
        print(f"  cross-track    {fmt(r['cross_track'], ('median', 'p90', 'p99', 'max'))}   vs {r['cross_track_basis']}")
        print(f"  lag            {fmt(r['lag'])}")
        for arm, s in r["belt_error"].items():
            print(f"  |BE| {arm}        {fmt(s)}")
    if a.json:
        json.dump(out, open(a.json, "w"), indent=1)


if __name__ == "__main__":
    main()
