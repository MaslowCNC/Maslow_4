#!/usr/bin/env python3
"""Turn the log of $TDRAG drag tests into CSV files.

Reads any text that contains the firmware's "TDRAG ..." lines (a copy of the UI console, a
maslow_serial.py capture, the maslow MCP log) and writes:

  - the samples (printed after each run): run, dir, fb, tension, pret, t, ph (pre, move, hold), s, se,
    tl, tr, bl, br, ctl..cbr, atl..abr, dev_<arm> for the two tensioners.
    s is the path setpoint and se the path position from the pullers' encoders (mm along the move);
    tl..br are each belt's encoder length minus its length at the start (mm, + is out);
    ctl..cbr the commanded PWM before the 75-PWM floor (+ is out: the pullers' P output, the
    tensioners' PI output); atl..abr the motor current (ADC); dev_<arm> a tensioner's length minus
    its geometric length at se (+ is longer: slack, or anchors off), measured from the start of the
    move (during pre it shows the pre-tension's stretch).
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

SAMPLE_COLS = ["t", "ph", "s", "se", "tl", "tr", "bl", "br", "ctl", "ctr", "cbl", "cbr", "atl", "atr", "abl", "abr"]
PHASE_COLS = ["name", "t_s", "s", "s_est", "eff_mean", "eff_max", "u_mean", "adc_mean", "adc_max", "ferr_max", "dev"]
RUN_COLS = ["run", "dir", "fb", "tension", "pret", "speed", "kp", "ki", "couple"]


def parse(lines):
    samples, phases = [], []
    run, start, dev_cols = 0, {}, []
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
                if k.startswith("d") and k[1:].isupper():
                    col = "dev_" + k[1:]
                    row[col] = v
                    if col not in dev_cols:
                        dev_cols.append(col)
            row.update(common)
            samples.append(row)
        elif kind == "phase":
            row = {k: fields.get(k, "") for k in PHASE_COLS}
            row.update(common)
            phases.append(row)
        elif kind in ("geometry", "halt", "halted", "finished", "settled"):
            print(f"run {run}: {kind} " + m.group(2), file=sys.stderr)
    return samples, phases, dev_cols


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
    samples, phases, dev_cols = parse(lines)
    write(args.out, RUN_COLS + SAMPLE_COLS + dev_cols, samples)
    if args.phases:
        write(args.phases, RUN_COLS + PHASE_COLS, phases)
    print(f"{len(samples)} samples, {len(phases)} phases", file=sys.stderr)


if __name__ == "__main__":
    main()
