"""Parse and summarise a spindle trip recording (spindle/src/trip_recorder.cpp).

The recording is ~2 s of motor state sampled every ~2 ms, ending ~100 ms after the fault that
stopped the motors.  It reaches the computer either as /spindle_trip.csv on the XY board (the
spindle sends it over the link) or as "[TRIP]" / "TRIPCSV," lines in a serial-hub log (USB).

summarise() turns it into a short report: what tripped, which motor showed trouble first, the
run-up of each motor's current up to its first event (Iq and lag read while nFAULT has the driver
off are ignored), and the evidence for the usual causes - a real overload (current and Iq climbing over hundreds of
ms), a bad reading or a commutation step (current jumping in one sample), a stalled FOC loop, the
driver's own over-current protection (nFAULT retries), or a Z move at the wrong moment.

Recordings from the sync-sense build also carry the shadow flux observer's view of each motor
(m<n>_ok, _ld, _ldmx, _orpm, _slip) and how many PWM-synchronised samples were valid each pass
(_sn, _sf, _slo, _soff); the report then says whether the observer saw the trouble coming.
Newer ones add the resistance-corrected load angle (_lr, _lrmx: measured against V - R*I, so
pull-out is near 90 deg); where it is present the warning and the climb are judged on it.

The G474 spindle (spindle-g474/src/trip.cpp) writes its own columns, read by name (or by its own
order if the header is damaged: the title line says "(G474 spindle)"); summarise_g474() reports
speed, current and bus voltage, and finds speed-command changes and a growing speed oscillation.
"""

import math
import re

# Firmware constants (spindle/src/config.h) the report compares against.
OVERCURRENT_THRESHOLD_A = 6.0  # protection_current trip point
OVERCURRENT_CONSECUTIVE = 100  # samples above it before the software trip (~200 ms)
SYNC_LOAD_WARN_DEG = 70.0      # observer load angle logged as approaching pull-out

MOTOR_FIELDS = ["en", "rpm", "vlim", "ia", "ib", "ic", "prot", "nf_edges", "nf_low", "ip", "iq", "lag"]
FIELDS = ["t_ms", "foc_loops", "foc_max_us", "z_phase_deg", "z_target_deg"] + [
    "m%d_%s" % (m, f) for m in (1, 2) for f in MOTOR_FIELDS
]


# The G474 spindle (spindle-g474/src/trip.cpp) records a different set: commanded and observed
# speed, d/q current, the largest phase current and the voltage magnitude per motor, plus the bus
# voltage and the Z phase error.  It has no nFAULT or protection-current columns.  Its column count
# happens to equal FIELDS', so it must never be read by position as the ESP32 format.
G474_MOTOR_FIELDS = ["en", "mode", "rpm", "orpm", "ia", "ib", "ic", "id", "iq", "imax", "v"]
G474_FIELDS = ["t_ms", "foc_loops", "foc_max_us", "z_phase_deg", "z_target_deg", "z_err_deg", "vbus"] + [
    "m%d_%s" % (m, f) for m in (1, 2) for f in G474_MOTOR_FIELDS
]
G474_MODES = {0: "off", 1: "open loop", 2: "closed loop"}
# spindle-g474/src/config.h
G474_SW_TRIP_A = 18.0     # any phase sample above this for 5 periods
G474_RMS_TRIP_A = 9.0     # phase RMS (50 ms filter) above this for 200 ms
G474_SLIP_TRIP_DEG = 90.0  # closed loop: a rotor this far off its reference


def _header_fields(hdr):
    """The column names in a CSV header, or None (use the format's fields by position) if it does
    not name them all - a header damaged on the link, or a placeholder."""
    names = hdr.split(",")
    return names if set(FIELDS) <= set(names) or set(G474_FIELDS) <= set(names) else None


def is_g474(rec):
    rows = rec["rows"]
    return bool(rows) and "m1_orpm" in rows[0] and "m1_prot" not in rows[0]


def parse(text):
    """Return (recordings, warnings).  Each recording is {'reason', 'uptime_s', 'rows'}; rows are
    dicts keyed by the recording's own CSV header (FIELDS if it has none, as older ones may not).
    Malformed lines (a byte dropped on the link) are skipped and counted."""
    recs, cur, bad = [], None, 0
    pending = None  # first half of a header the USB console split in two
    for line in text.splitlines():
        line = line.strip()
        if pending is not None:
            # The USB copy sends the header's second half (from m2_en) as a line of its own.
            m = re.search(r"\bm2_en,\S*$", line)
            if m:
                cur["fields"] = _header_fields(pending + m.group(0))
                pending = None
                continue
            pending = None
        # Hub logs prefix every line with a timestamp; keep only from the marker on.
        for marker in ("[TRIP]", "TRIPCSV,"):
            i = line.find(marker)
            if i > 0:
                line = line[i:]
        m = re.match(r"\[TRIP\] ===== trip recording: (.*) \(at ([\d.]+)s uptime\) =====", line)
        if m:
            cur = {"reason": m.group(1), "uptime_s": float(m.group(2)), "rows": [], "complete": False,
                   "fields": None, "g474": False}
            recs.append(cur)
            continue
        if cur is None:
            continue
        if line.startswith("[TRIP]") and "(G474 spindle)" in line:
            cur["g474"] = True
            continue
        if line.startswith("[TRIP] ===== end of trip recording"):
            cur["complete"] = True
            continue
        if line.startswith("TRIPCSV,t_ms"):
            hdr = line[len("TRIPCSV,"):]
            if hdr.endswith(","):
                pending = hdr
            else:
                cur["fields"] = _header_fields(hdr)
            continue
        if not line.startswith("TRIPCSV,"):
            continue
        fields = cur["fields"] or (G474_FIELDS if cur["g474"] else FIELDS)
        vals = line.split(",")[1:]
        if len(vals) != len(fields):
            bad += 1
            continue
        try:
            row = {k: float(v) for k, v in zip(fields, vals)}
        except ValueError:
            bad += 1
            continue
        cur["rows"].append(row)
    warnings = []
    if bad:
        warnings.append("%d malformed sample line(s) skipped (dropped bytes on the link)" % bad)
    for r in recs:
        if not r["complete"]:
            warnings.append("recording '%s' has no end marker - it was cut short" % r["reason"])
    return recs, warnings


def _nan(x):
    return x is None or (isinstance(x, float) and math.isnan(x))


def _fmt(x, nd=2):
    return "nan" if _nan(x) else ("%.*f" % (nd, x))


def _mean(xs):
    xs = [x for x in xs if not _nan(x)]
    return sum(xs) / len(xs) if xs else float("nan")


def _window(rows, t0, t1):
    return [r for r in rows if t0 <= r["t_ms"] < t1]


def _at(rows, t):
    """The sample closest to t ms."""
    return min(rows, key=lambda r: abs(r["t_ms"] - t))


def _phase_max(r, m):
    return max(abs(r["m%d_ia" % m]), abs(r["m%d_ib" % m]), abs(r["m%d_ic" % m]))


def _in_fault(r, m):
    return r["m%d_nf_edges" % m] > 0 or r["m%d_nf_low" % m] > 0


def _events(pre, m):
    """The first time each sign of trouble shows on motor m, in time order: a phase sample over the
    trip current, nFAULT, the filtered protection current over the trip current."""
    k = lambda f: "m%d_%s" % (m, f)
    ev = []
    spike = next((r for r in pre if _phase_max(r, m) > OVERCURRENT_THRESHOLD_A), None)
    if spike:
        ev.append((spike["t_ms"], "phase current %.2f A (Iq %s A, lag %s deg)" % (
            _phase_max(spike, m), _fmt(spike[k("iq")]), _fmt(spike[k("lag")], 0))))
    nf = next((r for r in pre if _in_fault(r, m)), None)
    if nf:
        ev.append((nf["t_ms"], "nFAULT (driver over-current protection, outputs off)"))
    prot = next((r for r in pre if r[k("prot")] > OVERCURRENT_THRESHOLD_A), None)
    if prot:
        ev.append((prot["t_ms"], "filtered current over %.0f A" % OVERCURRENT_THRESHOLD_A))
    if _has_observer(pre, m):
        mx = "lrmx" if _has_corrected(pre, m) else "ldmx"
        warn = next((r for r in pre if r[k("ok")] and r[k(mx)] > SYNC_LOAD_WARN_DEG), None)
        if warn:
            ev.append((warn["t_ms"], "observer %sload angle %.0f deg (pull-out near 90)" % (
                "corrected " if mx == "lrmx" else "", warn[k(mx)])))
        slip = next((r for r in pre if r[k("slip")] > 0), None)
        if slip:
            ev.append((slip["t_ms"], "observer pole slip"))
    return sorted(ev)


def _has_observer(rows, m):
    return bool(rows) and ("m%d_ok" % m) in rows[0]


def _has_corrected(rows, m):
    return bool(rows) and ("m%d_lr" % m) in rows[0]


def _observer_findings(m, rows, pre, clean, t_on, out):
    """The shadow observer's view of motor m up to its first event: was it valid, did its load
    angle climb, did it count a slip, and were the synchronised samples it runs on good."""
    k = lambda f: "m%d_%s" % (m, f)
    findings, climbed = [], False
    early = _window(clean, t_on - 2000, t_on - 500)
    late = _window(clean, t_on - 100, t_on)
    # Judge on the resistance-corrected angle where the recording has it; keep the raw one for show.
    corr = _has_corrected(rows, m)
    ld_f, mx_f = ("lr", "lrmx") if corr else ("ld", "ldmx")
    what = "corrected load angle" if corr else "load angle"

    def stats(win):
        ok = [r for r in win if r[k("ok")]]
        n = sum(r[k("sn")] for r in win)
        return {
            "ok": len(ok) / len(win) if win else float("nan"),
            "ld": _mean([r[k(ld_f)] for r in ok]),
            "raw": _mean([r[k("ld")] for r in ok]),
            "mx": max((r[k(mx_f)] for r in ok if not _nan(r[k(mx_f)])), default=float("nan")),
            "rpm": _mean([r[k("orpm")] for r in ok]),
            "cmd": _mean([abs(r[k("rpm")]) for r in ok]),
            "full": sum(r[k("sf")] for r in win) / n if n else float("nan"),
        }

    e, l = stats(early), stats(late)
    slips = [r["t_ms"] for r in pre if r[k("slip")] > 0]
    out.append("  observer: valid %s -> %s of samples, %s %s -> %s deg (peak %s)%s, speed %s vs %s "
               "commanded, all three phases read in %s -> %s of samples (mean %+d..%+d ms -> %+d..%+d ms)." % (
                   _pct(e["ok"]), _pct(l["ok"]), what, _fmt(e["ld"], 0), _fmt(l["ld"], 0), _fmt(l["mx"], 0),
                   " [against V alone %s -> %s]" % (_fmt(e["raw"], 0), _fmt(l["raw"], 0)) if corr else "",
                   _fmt(e["rpm"], 0), _fmt(e["cmd"], 0), _pct(e["full"]), _pct(l["full"]),
                   t_on - 2000, t_on - 500, t_on - 100, t_on))
    if slips:
        findings.append("M%d: the observer counted %d pole slip(s) before the trigger, first at %+d ms." % (
            m, len(slips), slips[0]))
    if _nan(l["ok"]) or l["ok"] < 0.5:
        why = []
        if not _nan(l["full"]) and l["full"] < 0.5:
            why.append("only %s of samples had all three phases" % _pct(l["full"]))
        if not _nan(l["cmd"]) and l["cmd"] < 1000:
            why.append("below the observer's 1000 RPM minimum")
        findings.append("M%d: the observer was not valid for most of the 100 ms before its first event%s - it could "
                        "not have warned." % (m, " (" + "; ".join(why) + ")" if why else ""))
    elif (not _nan(l["mx"]) and l["mx"] > SYNC_LOAD_WARN_DEG) or (
            not _nan(e["ld"]) and not _nan(l["ld"]) and l["ld"] - e["ld"] > 20):
        climbed = True
        findings.append("M%d: the observer's %s climbed from %s to %s deg (peak %s) before its first event - "
                        "it saw the slip coming (shadow mode: nothing acted on it)." % (
                            m, what, _fmt(e["ld"], 0), _fmt(l["ld"], 0), _fmt(l["mx"], 0)))
    else:
        findings.append("M%d: the observer's %s stayed at %s -> %s deg (peak %s) up to its first event - no "
                        "warning from the observer either." % (m, what, _fmt(e["ld"], 0), _fmt(l["ld"], 0), _fmt(l["mx"], 0)))
    if not _nan(e["full"]) and e["full"] < 0.5:
        findings.append("M%d: only %s of synchronised samples read all three phases before the event - the "
                        "sampling window was too short or samples were dropped." % (m, _pct(e["full"])))
    if not _nan(e["rpm"]) and not _nan(e["cmd"]) and e["cmd"] > 0 and abs(e["rpm"] - e["cmd"]) > 0.05 * e["cmd"]:
        findings.append("M%d: the observer's speed (%.0f RPM) was more than 5%% off the commanded %.0f RPM before "
                        "the event - check its R, L and flux parameters." % (m, e["rpm"], e["cmd"]))
    return findings, climbed


def _pct(x):
    return "nan" if _nan(x) else "%.0f%%" % (100.0 * x)


def _smooth(xs, n=5):
    """Centred moving average over n samples (n odd)."""
    h = n // 2
    return [_mean(xs[max(0, i - h):i + h + 1]) for i in range(len(xs))]


def _swings(rows, key):
    """The half-cycles of a signal around zero: [(t_ms of the extreme, value)], one per stretch of
    one sign (smoothed over 10 ms, with a small dead band so noise around zero does not split a
    stretch)."""
    ts = [r["t_ms"] for r in rows]
    xs = _smooth([key(r) for r in rows])
    band = 0.25 * max((abs(x) for x in xs if not _nan(x)), default=0.0)
    out, sign, best = [], 0, None
    for t, x in zip(ts, xs):
        if _nan(x):
            continue
        s = 1 if x > band else (-1 if x < -band else 0)
        if s and s != sign:
            if best:
                out.append(best)
            sign, best = s, (t, x)
        elif s == sign and s and abs(x) > abs(best[1]):
            best = (t, x)
    if best:
        out.append(best)
    return out


def _speed_steps(pre, m):
    """Changes of motor m's commanded speed, a ramp counted as one: [(t_ms it started, from, to)]."""
    k = "m%d_rpm" % m
    steps = []
    for a, b in zip(pre, pre[1:]):
        if abs(b[k]) == abs(a[k]):
            continue
        if steps and b["t_ms"] - steps[-1][3] <= 20:
            steps[-1][2], steps[-1][3] = abs(b[k]), b["t_ms"]
        else:
            steps.append([a["t_ms"], abs(a[k]), abs(b[k]), b["t_ms"]])
    return [(t, a, b) for t, a, b, _ in steps if abs(b - a) >= 50]


def _oscillation(pre, m, t_from):
    """Motor m's speed error (|observed| - |commanded|) from t_from to the trigger, as half-cycles.
    Returns (swings, period_ms, growing)."""
    k = lambda f: "m%d_%s" % (m, f)
    win = [r for r in pre if r["t_ms"] >= t_from and r[k("en")]]
    if len(win) < 20:
        return [], float("nan"), False
    sw = _swings(win, lambda r: abs(r[k("orpm")]) - abs(r[k("rpm")]))
    if len(sw) < 4:
        return sw, float("nan"), False
    period = 2.0 * (sw[-1][0] - sw[0][0]) / (len(sw) - 1)
    amps = [abs(v) for _, v in sw]
    # The trigger can cut the last half-cycle short: drop it if it had not yet outgrown the one before.
    if sw[-1][0] >= win[-1]["t_ms"] - 4 and amps[-1] < amps[-2]:
        sw, amps = sw[:-1], amps[:-1]
    cmd = abs(win[-1][k("rpm")]) or 1.0
    last = amps[-4:]
    growing = last[-1] > 1.4 * last[0] and last[-1] > 0.1 * cmd and sum(
        b >= 0.85 * a for a, b in zip(last, last[1:])) >= 2
    return sw, period, growing


def summarise_g474(rec):
    """Plain-text diagnosis of a G474 spindle recording (spindle-g474/src/trip.cpp)."""
    rows = rec["rows"]
    pre = [r for r in rows if r["t_ms"] <= 0]
    out, findings = [], []
    reason = rec["reason"]
    out.append("Trip: %s (G474 spindle, uptime %.3f s)" % (reason, rec["uptime_s"]))
    out.append("%d samples from %+d to %+d ms around the trigger%s." % (
        len(rows), rows[0]["t_ms"], rows[-1]["t_ms"], "" if rec.get("complete", True) else " (incomplete)"))

    # --- control loop and supply ---------------------------------------------------------------
    last = _window(rows, -200, 1)
    stalls = [r for r in last if r["foc_loops"] == 0]
    worst = max(last, key=lambda r: r["foc_max_us"]) if last else None
    typical = _mean([r["foc_loops"] for r in _window(rows, -2000, -300)])
    out.append("")
    out.append("Control loop (last 200 ms): typical %.0f runs/sample earlier; %d sample(s) with none; longest "
               "run %d us at %+d ms." % (typical, len(stalls), worst["foc_max_us"] if worst else 0,
                                         worst["t_ms"] if worst else 0))
    vb = [r["vbus"] for r in pre]
    vb_early = _mean([r["vbus"] for r in _window(rows, -2000, -300)])
    vmin = min(pre, key=lambda r: r["vbus"])
    vmax = max(pre, key=lambda r: r["vbus"])
    out.append("Bus: %.1f V before -300 ms; %.1f..%.1f V over the window (min at %+d ms, max at %+d ms)." % (
        vb_early, min(vb), max(vb), vmin["t_ms"], vmax["t_ms"]))
    z, z_before = _at(rows, 0), _at(rows, -200)
    zerr = max(pre, key=lambda r: abs(r["z_err_deg"]))
    moving = abs(z["z_target_deg"] - z_before["z_target_deg"]) > 0.5
    out.append("Z phase %.1f deg (target %.1f, target %.1f at -200 ms)%s; Z phase error %+.1f deg at the trigger, "
               "largest %+.1f deg at %+d ms." % (z["z_phase_deg"], z["z_target_deg"], z_before["z_target_deg"],
                                                 " - Z WAS MOVING" if moving else "", z["z_err_deg"],
                                                 zerr["z_err_deg"], zerr["t_ms"]))

    # --- per motor -----------------------------------------------------------------------------
    marks = [t for t in (-2000, -1000, -500, -300, -200, -100, -50, -20, -10, 0) if t >= rows[0]["t_ms"]]
    osc = {}
    for m in (1, 2):
        k = lambda f: "m%d_%s" % (m, f)
        out.append("")
        en = [r for r in pre if r[k("en")]]
        if not en:
            out.append("M%d: disabled for the whole window." % m)
            continue
        t0 = _at(rows, 0)
        peak = max(pre, key=lambda r: r[k("imax")])
        modes = sorted({int(r[k("mode")]) for r in en})
        out.append("M%d: %s; commanded %.0f RPM, observed %.0f RPM at the trigger; largest phase current %.2f A "
                   "at %+d ms." % (m, "/".join(G474_MODES.get(x, str(x)) for x in modes), abs(t0[k("rpm")]),
                                   abs(t0[k("orpm")]), peak[k("imax")], peak["t_ms"]))
        out.append("  t ms : " + " ".join("%7d" % t for t in marks))
        for f, label, nd, fn in (("rpm", "cmd", 0, abs), ("orpm", "rpm", 0, abs), ("iq", "iq", 2, None),
                                 ("imax", "imax", 2, None), ("v", "volts", 2, None)):
            out.append("  %-5s: " % label + " ".join(
                "%7s" % _fmt(fn(_at(rows, t)[k(f)]) if fn else _at(rows, t)[k(f)], nd) for t in marks))
        steps = _speed_steps(pre, m)
        if steps:
            out.append("  speed command: " + ", ".join("%.0f -> %.0f RPM at %+d ms" % (a, b, t) for t, a, b in steps[-3:]))
        t_from = steps[-1][0] if steps else -2000
        sw, period, growing = _oscillation(pre, m, t_from)
        osc[m] = (sw, period, growing, steps)
        if len(sw) < 4:
            sw = []
        if len(sw) >= 4:
            out.append("  speed swings since %+d ms (observed - commanded, RPM): %s; period %.0f ms (%.0f Hz)." % (
                t_from, ", ".join("%+.0f@%+d" % (v, t) for t, v in sw[-8:]), period, 1000.0 / period))
        iq_early = _mean([abs(r[k("iq")]) for r in _window(rows, -2100, t_from if steps else -300)])
        if not _nan(iq_early) and iq_early < 0.5:
            findings.append("M%d: |Iq| averaged %.2f A before the trouble - no cutting load (spinning in air)." % (
                m, iq_early))
        if peak[k("imax")] > G474_SW_TRIP_A:
            findings.append("M%d: a phase current of %.1f A at %+d ms, over the %.0f A sample trip." % (
                m, peak[k("imax")], peak["t_ms"], G474_SW_TRIP_A))

    # --- findings ------------------------------------------------------------------------------
    for m, (sw, period, growing, steps) in osc.items():
        if growing:
            amps = [abs(v) for _, v in sw[-4:]]
            after = (" It began after the speed command went from %.0f -> %.0f RPM at %+d ms." % (
                steps[-1][1], steps[-1][2], steps[-1][0])) if steps else ""
            findings.append("M%d: the speed OSCILLATED with growing amplitude (%s RPM, period %.0f ms / %.0f Hz) up "
                            "to the trigger - the speed loop was unstable at this speed, not overloaded.%s" % (
                                m, " -> ".join("%.0f" % a for a in amps), period, 1000.0 / period, after))
    both = [m for m, o in osc.items() if o[2]]
    if len(both) == 2:
        findings.append("Both motors oscillated together, so it is one shared mode (the speed loop, or the "
                        "coupling between the two rotors), not a fault on one motor.")
    if "slip" in reason and not both:
        findings.append("A rotor slipped with no growing speed oscillation - look for a sudden jam or a "
                        "commutation step.")
    if not _nan(vb_early) and min(vb) < vb_early - 3:
        findings.append("The bus sagged to %.1f V (from %.1f V) at %+d ms." % (min(vb), vb_early, vmin["t_ms"]))
    if stalls or (worst and worst["foc_max_us"] > 2000):
        findings.append("The control loop stalled just before the trip (%d empty sample(s), longest run %d us)." % (
            len(stalls), worst["foc_max_us"] if worst else 0))
    if moving:
        findings.append("The Z target was changing when it tripped - a Z move adds load.")

    out.append("")
    out.append("Findings:" if findings else "Findings: nothing stands out in the recording.")
    out += ["  - " + f for f in findings]
    return "\n".join(out)


def summarise(rec):
    """Plain-text diagnosis of one recording."""
    rows = rec["rows"]
    if not rows:
        return "Trip recording '%s' has no samples." % rec["reason"]
    if is_g474(rec):
        return summarise_g474(rec)
    pre = [r for r in rows if r["t_ms"] <= 0]
    out = []
    span = (rows[0]["t_ms"], rows[-1]["t_ms"])
    out.append("Trip: %s (spindle uptime %.3f s)" % (rec["reason"], rec["uptime_s"]))
    out.append("%d samples from %+d to %+d ms around the trigger%s." % (
        len(rows), span[0], span[1], "" if rec.get("complete", True) else " (incomplete)"))

    # --- FOC loop health ---------------------------------------------------------------------
    last = _window(rows, -200, 1)
    stalls = [r for r in last if r["foc_loops"] == 0]
    worst = max(last, key=lambda r: r["foc_max_us"]) if last else None
    typical_loops = _mean([r["foc_loops"] for r in _window(rows, -2000, -300)])
    out.append("")
    out.append("FOC loop (last 200 ms): typical %.0f loops/sample earlier; %d sample(s) with 0 loops; "
               "longest iteration %d us at %+d ms." % (
                   typical_loops, len(stalls), worst["foc_max_us"] if worst else 0, worst["t_ms"] if worst else 0))

    # --- Z ---------------------------------------------------------------------------------------
    # Moving = still short of its target, or changed over the last 200 ms.
    z = _at(rows, 0)
    z_before = _at(rows, -200)
    moving = abs(z["z_target_deg"] - z["z_phase_deg"]) > 0.5 or abs(z["z_phase_deg"] - z_before["z_phase_deg"]) > 0.5
    out.append("Z phase at trigger %.1f deg (target %.1f, %.1f at -200 ms)%s." % (
        z["z_phase_deg"], z["z_target_deg"], z_before["z_phase_deg"], " - Z WAS MOVING" if moving else ""))

    # --- order of events --------------------------------------------------------------------
    # The first motor to show trouble is where the cause is; the other usually follows because the
    # two share the load. Readings after a motor's first event say little about why it happened.
    events = {m: _events(pre, m) for m in (1, 2) if any(r["m%d_en" % m] for r in pre)}
    # Run-ups are judged up to the first current event; the observer's own warnings are what the
    # run-up is checked for, so they appear in the timeline but do not end it.
    onset = {}
    for m, ev in events.items():
        cur = [t for t, what in ev if not what.startswith("observer")]
        if cur:
            onset[m] = cur[0]
    timeline = sorted((t, m, what) for m, ev in events.items() for t, what in ev)
    findings = []
    if timeline:
        out.append("")
        out.append("Order of events:")
        out += ["  %+5d ms  M%d %s" % e for e in timeline]
    first_m = min(onset, key=onset.get) if onset else None
    if first_m:
        others = [(t, m) for m, t in onset.items() if m != first_m]
        if others:
            findings.append("M%d went first (%+d ms); M%d followed %d ms later - look for the cause on M%d." % (
                first_m, onset[first_m], others[0][1], others[0][0] - onset[first_m], first_m))
        else:
            findings.append("Only M%d showed trouble (from %+d ms)." % (first_m, onset[first_m]))

    # --- per motor ---------------------------------------------------------------------------
    for m in (1, 2):
        k = lambda f: "m%d_%s" % (m, f)
        en = [r for r in pre if r[k("en")]]
        out.append("")
        if not en:
            out.append("M%d: disabled for the whole window." % m)
            continue
        t0 = _at(rows, 0)
        peak = max(pre, key=lambda r: r[k("prot")])
        phase_peak = max(pre, key=lambda r: max(abs(r[k("ia")]), abs(r[k("ib")]), abs(r[k("ic")])))
        ph_val = max(abs(phase_peak[k("ia")]), abs(phase_peak[k("ib")]), abs(phase_peak[k("ic")]))
        over = [r for r in pre if r[k("prot")] > OVERCURRENT_THRESHOLD_A]
        nf = sum(r[k("nf_edges")] for r in rows)
        nf_first = next((r["t_ms"] for r in rows if r[k("nf_edges")] > 0), None)
        nf_low = sum(1 for r in pre if r[k("nf_low")])
        # Once nFAULT fires the driver's outputs are off and the phase currents read ~0, so Iq and lag
        # collapse whatever the motor is doing. Only samples before the motor's first event count.
        t_on = onset.get(m, 1)
        nf_on = next((r["t_ms"] for r in pre if _in_fault(r, m)), None)
        clean = [r for r in pre if r["t_ms"] < t_on and not _in_fault(r, m)]
        out.append("M%d: %.0f RPM, vlim %.2f V at the trigger; prot %.2f A (peak %.2f A at %+d ms); "
                   "largest phase sample %.2f A at %+d ms." % (
                       m, t0[k("rpm")], t0[k("vlim")], t0[k("prot")], peak[k("prot")], peak["t_ms"],
                       ph_val, phase_peak["t_ms"]))
        # Run-up of the filtered current and the load-sense fit.
        marks = [-2000, -1000, -500, -300, -200, -100, -50, -20, -10, 0]
        marks = [t for t in marks if t >= rows[0]["t_ms"]]
        out.append("  t ms : " + " ".join("%7d" % t for t in marks))
        for f, nd in (("prot", 2), ("vlim", 2), ("iq", 2), ("lag", 0)):
            cells = []
            for t in marks:
                r = _at(rows, t)
                fault = f in ("iq", "lag") and nf_on is not None and r["t_ms"] >= nf_on
                cells.append("%7s" % ("flt" if fault else _fmt(r[k(f)], nd)))
            out.append("  %-5s: " % f + " ".join(cells))
        obs = _has_observer(rows, m)
        if obs:
            # Observer load angle ("-" where it was not valid) and the share of samples with all
            # three phases read.
            cells, full = [], []
            for t in marks:
                r = _at(rows, t)
                cells.append("%7s" % (_fmt(r[k("ld")], 0) if r[k("ok")] else "-"))
                full.append("%7s" % ("%.0f%%" % (100.0 * r[k("sf")] / r[k("sn")]) if r[k("sn")] else "-"))
            out.append("  obsld: " + " ".join(cells))
            if _has_corrected(rows, m):
                out.append("  obslr: " + " ".join("%7s" % (_fmt(_at(rows, t)[k("lr")], 0) if _at(rows, t)[k("ok")]
                                                           else "-") for t in marks))
            out.append("  full : " + " ".join(full))
        if nf:
            out.append("  nFAULT: %d falling edge(s), first at %+d ms; held low in %d pre-trigger sample(s). "
                       "Iq/lag from then on are shown as flt (driver outputs off)." % (nf, nf_first, nf_low))

        # Classify this motor's run-up.
        if over:
            first_over = over[0]["t_ms"]
            before = _window(rows, first_over - 50, first_over)
            base = _mean([r[k("prot")] for r in _window(rows, -2000, -500)])
            jump_from = before[0][k("prot")] if before else base
            out.append("  above %.0f A for %d sample(s), from %+d ms; baseline before -500 ms %.2f A." % (
                OVERCURRENT_THRESHOLD_A, len(over), first_over, base))
            if jump_from < 0.5 * OVERCURRENT_THRESHOLD_A:
                findings.append("M%d: current JUMPED (%.2f A -> over %.0f A within 50 ms at %+d ms) - points at a "
                                "commutation step (FOC stall), a bad ADC reading or a sudden mechanical jam, "
                                "not a gradual overload." % (m, jump_from, OVERCURRENT_THRESHOLD_A, first_over))
            else:
                findings.append("M%d: current CLIMBED from %.2f A to over %.0f A (crossed at %+d ms) - a real "
                                "overload: the cutter load grew until the motor could not carry it." % (
                                    m, base, OVERCURRENT_THRESHOLD_A, first_over))
        # Run-up: the 100 ms before this motor's first event against the ~1.5 s before that.
        early = _window(clean, t_on - 2000, t_on - 500)
        late = _window(clean, t_on - 100, t_on)
        iq_early = _mean([r[k("iq")] for r in early])
        iq_late = _mean([r[k("iq")] for r in late])
        lag_early = _mean([r[k("lag")] for r in early])
        lag_late = _mean([r[k("lag")] for r in late])
        # The observer is the finer instrument: if it saw the load angle climb, the event was not sudden.
        obs_out = []
        obs_findings, obs_climbed = _observer_findings(m, rows, pre, clean, t_on, obs_out) if obs else ([], False)
        if not _nan(iq_early) and not _nan(iq_late):
            out.append("  Iq %.2f A -> %.2f A, lag %.0f -> %.0f deg (mean %+d..%+d ms -> %+d..%+d ms, before %s)." % (
                iq_early, iq_late, lag_early, lag_late, t_on - 2000, t_on - 500, t_on - 100, t_on,
                "its first event" if m in onset else "the trigger"))
            if iq_early > 1.0 and iq_late < 0.4 * iq_early:
                findings.append("M%d: Iq fell to %.2f A before its first event - the motor was at its pull-out "
                                "edge (too little voltage for the load) and slipped." % (m, iq_late))
            if not _nan(lag_early) and not _nan(lag_late) and abs(lag_late - lag_early) > 20:
                findings.append("M%d: current lag moved %.0f deg off its earlier value before its first event - "
                                "load-sense saw the stall coming." % (m, lag_late - lag_early))
            elif m == first_m and not over and not obs_climbed and iq_late < 1.3 * iq_early:
                findings.append("M%d: no load build-up before %+d ms (Iq %.2f -> %.2f A, lag steady) - a sudden "
                                "event: a jam, a broken or pulled tool, or a commutation step, not a gradual "
                                "overload." % (m, t_on, iq_early, iq_late))
        out += obs_out   # the observer's summary line, after the Iq line
        findings += obs_findings
        if nf and nf_first is not None and nf_first <= 0:
            findings.append("M%d: the driver's own over-current protection fired (%d nFAULT retries, first at "
                            "%+d ms)." % (m, nf, nf_first))
        if nf_low > 20 and nf == 0:
            findings.append("M%d: nFAULT held low with no retries - driver thermal shutdown." % m)

    if stalls or (worst and worst["foc_max_us"] > 2000):
        findings.append("FOC loop stalled just before the trip (%d empty sample(s), longest iteration %d us) - "
                        "the open-loop angle jumped, which spikes current. Look for flash writes, long serial "
                        "writes or WiFi on the spindle board." % (len(stalls), worst["foc_max_us"] if worst else 0))
    if moving:
        findings.append("The Z was moving when it tripped (phase offset changing) - the Z move adds load on top of "
                        "cutting.")

    out.append("")
    out.append("Findings:" if findings else "Findings: nothing stands out in the recording.")
    out += ["  - " + f for f in findings]
    return "\n".join(out)
