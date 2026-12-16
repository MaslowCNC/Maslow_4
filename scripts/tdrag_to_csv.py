#!/usr/bin/env python3
"""Turn the log of $TDRAG drag tests into CSV files.

Reads any text that contains the firmware's "TDRAG ..." lines (a copy of the UI console, a
maslow_serial.py capture, the maslow MCP log) and writes:

  - the samples (printed after each run): run, dir, tension, speed, span, rmax, couple, t, ph (move,
    hold), s, se, tl, tr, bl, br, ltl..lbr, ctl..cbr, atl..abr, and for the two outfeeds tgt_<arm>, ratio_<arm>,
    dev_<arm>.
    s is the path setpoint and se the path position from the pullers' encoders (mm along the move);
    tl..br are each belt's encoder length minus its length at the start (mm, + is out);
    ltl..lbr each belt's encoder length (mm; empty for logs from before 2026-12-14);
    ctl..cbr the commanded PWM before the 75-PWM floor (+ is out, the position loop's output);
    atl..abr the motor current (ADC); tgt_<arm> an outfeed's position target (mm from the start);
    ratio_<arm> how much it pays out per mm its partner reels in; dev_<arm> its length minus its
    geometric length at se (+ is longer: slack, or anchors off).
  - with --phases, one row per phase ("TDRAG phase" lines: pre, move, hold)

    scripts/tdrag_to_csv.py console.txt -o samples.csv --phases phases.csv

Start, geometry, halt and settled lines are reported on stderr.
"""

import argparse
import csv
import re
import sys

LINE = re.compile(r"TDRAG (start|geometry|s|p|phase|halt|finished|halted|settled|printing|done)\b ?(.*?)\]?\s*$")
PAIR = re.compile(r"(\w+)=([^\s,]+)")

SAMPLE_COLS = ["t", "ph", "s", "se", "tl", "tr", "bl", "br", "ltl", "ltr", "lbl", "lbr", "ctl", "ctr", "cbl", "cbr", "atl", "atr", "abl", "abr"]
PHASE_COLS = ["name", "t_s", "s", "s_est", "eff_mean", "eff_max", "ratio_mean", "adc_mean", "adc_max", "ferr_max", "dev"]
ARM_PREFIXES = {"o": "tgt_", "r": "ratio_", "d": "dev_"}  # per-outfeed fields: oBR=, rBR=, dBR=
RUN_COLS = ["run", "dir", "tension", "speed", "span", "rmax", "couple"]


def parse(lines):
    samples, phases = [], []
    run, start, arm_cols = 0, {}, []
    for line in lines:
        m = LINE.search(line)
        if not m:
            continue
        kind, fields = m.group(1), dict(PAIR.findall(m.group(2)))
        if kind == "start":
            run, start = run + 1, fields
            start["run"] = run
            print(f"run {run}: " + m.group(2), file=sys.stderr)
            continue
        common = {k: start.get(k, "") for k in RUN_COLS}
        if kind == "s":
            row = {k: fields.get(k, "") for k in SAMPLE_COLS}
            for k, v in fields.items():
                if k[0] in ARM_PREFIXES and k[1:].isupper():
                    col = ARM_PREFIXES[k[0]] + k[1:]
                    row[col] = v
                    if col not in arm_cols:
                        arm_cols.append(col)
            row.update(common)
            samples.append(row)
        elif kind == "phase":
            row = {k: fields.get(k, "") for k in PHASE_COLS}
            row.update(common)
            phases.append(row)
        elif kind in ("geometry", "halt", "halted", "finished", "settled"):
            print(f"run {run}: {kind} " + m.group(2), file=sys.stderr)
    return samples, phases, arm_cols


def write(path, cols, rows):
    with open(path, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=cols, extrasaction="ignore")
        w.writeheader()
        w.writerows(rows)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log", nargs="+", help="log or console capture(s)")
    ap.add_argument("-o", "--out", required=True, help="samples CSV")
    ap.add_argument("--phases", help="phase summary CSV")
    args = ap.parse_args()
    lines = []
    for path in args.log:
        with open(path, errors="replace") as f:
            lines.extend(f)
    samples, phases, arm_cols = parse(lines)
    write(args.out, RUN_COLS + SAMPLE_COLS + arm_cols, samples)
    if args.phases:
        write(args.phases, RUN_COLS + PHASE_COLS, phases)
    print(f"{len(samples)} samples, {len(phases)} phases", file=sys.stderr)


if __name__ == "__main__":
    main()
