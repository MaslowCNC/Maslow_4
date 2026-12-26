---
name: pid-tuning
description: Tune the belt position control (PID) of a Maslow 4 / 4.1 / Mini on a real machine. Run test jobs with different $BPID gains, capture the belt loop with $BLOG, score each run, and pick and save the gains.
disable-model-invocation: true
argument-hint: "[host]"
---

# Tune the belt PID

The user started this on purpose, at a real machine. Every test run moves it. Follow the safety
rules below for the whole session.

Tools are in `scripts/pid-tuning/` (Node 22+ for `tune_run.mjs`; Python 3 with numpy for the rest).
The firmware needs `$BPID`, `$BLOG` and the `Maslow_Belt_PID` config items: check with `$BPID` (it
logs `Belt PID: …`; `error:3` means the firmware is too old: flash a newer one with `/flash-maslow`).

## Safety rules

- **Before the first run**, confirm with the user: which machine (host), that someone is at it, the
  job file, feed, depth and work area, and whether the router/vacuum is the user's job. Each job
  start, each gain change and each move home is part of this agreed test loop. Anything else
  (other motion, calibration, other settings, flashing) needs the user's OK first.
- **Ask before each run** unless the user has said you may start runs and move home yourself.
  Cutting runs always need the user to say the router is on and Z is zeroed on the stock.
- **Stop and report** on any alarm, servo (motor driver) fault, failing encoder (3 or more failed
  reads in a second that are over 2% of that second's reads), error reply or unexpected motion. `tune_run.mjs` does this itself (soft reset, exit 2).
  Don't clear an alarm (`$X`) or restart without the user's OK.
- Never flash except through `/flash-maslow` when the user asks. Read-only queries (`?`, `$BPID`
  without a value, `$/…` reads, `$SD/List`, `$#`) are always fine.
- G-code lines must stay under about 120 characters, comments included (longer: `error 14`, ALARM).

## How the loop works (enough to read the numbers)

Every 2 or 3 ms the firmware reads all four belts' encoders, compares each with its target (the
planner's step counter) and drives the motor: `out = P*error + V*target_speed + I-term - B`, clamped to ±1023 and
mapped to PWM `F`..1023 (the floor `F`, 75, is what an output of 0 drives). Nothing waits for the
belts, so any error shows up as lag along a stroke and, when belts differ, as an offset across it.
`$MDIAG` logs how many times each encoder was read in the last second.

The results below were measured while each belt was read about every 9 ms. They have not been
measured again at the faster rate.

- **P only (Legacy, P300):** a moving belt needs ~20 PWM per mm/s plus a constant that depends on
  its load and on whether it pays out or reels in. P-only control only gets that drive from an error,
  so every belt lags ~0.65 mm and each stroke direction lands its own sideways offset (0.05 mm on a
  horizontal frame, up to 0.2 mm on a vertical one).
- **V (feed-forward):** supplies the speed part directly. It should match the motors' PWM per mm/s
  (`fit_drive.py`). Too low leaves part of it to the I term, which carries it into every
  deceleration (overshoot at corners); too high overdrives.
- **I with S (split I term):** one I term per belt for paying out and one for reeling in, chosen by
  the target's direction, so a reversal switches to what that direction needs instead of
  unwinding the other. Learns the constant part. A single I term (S0) made corners 3× worse.
- **M4 Recommended (P300 I300 V20, S2):** on m4 (vertical) and maslow.local (horizontal) it removed the
  direction offset (edges within ±0.005 mm) and the lag; corners better on m4, about equal on the
  horizontal frame. Both machines' motors needed 18–21 PWM per mm/s.
- B (bias toward reeling in), D, M (I limit), F (floor) and T (velocity filter) exist for
  experiments; the defaults have worked so far.

`$BPID=P300 I300 V20` sets gains in RAM until the next restart, reset (0x18) or belt PID config change
(refused while a job or jog runs). `$BPID` alone logs the gains and, with I on, what each belt has learned (`Belt PID
learned (PWM paying out / reeling in): …`).

## Setup

1. Make a working folder outside the repo for this session's runs.
2. Download the machine's config for the anchor geometry:
   `curl -o maslow.yaml http://HOST/localfs/maslow.yaml` (the file named by `$Config/Filename`).
3. Test files. `rect_cw_ccw.py` writes a rectangle traced clockwise then counter-clockwise (inches,
   work coordinates), which separates direction from position:
   - **Air run** (no material): Z zeroed above the stock and `--cut-z -0.01`, or Z on the surface and a
     raised copy (`--cut-z 0.25 --safe-z 0.5`) run on the machine but scored against the
     `--cut-z -0.01` file: same lines, and the scoring counts only work Z < 0 as cutting.
   - **Cut run:** `--cut-z -0.25 --high none --ccw-dy 3` puts the CCW lap on its own rectangle in fresh
     material. Shift `--x0` for each gain setting so cuts don't overlap.
   - Fit the rectangles to the frame (`--x0 --width --low --high`) and keep a job under ~190 s:
     `$BLOG` holds at least that at its default, one read in four of each belt (check the
     `Belt log: 0 of N samples` line). `--blog-every 1` keeps every read and holds a quarter as long.
   - Upload: `curl -F "path=/" -F "/NAME.gcodeS=SIZE" -F "myfile[]=@NAME.gcode;filename=/NAME.gcode" http://HOST/upload`,
     then check `$SD/List` shows the same size.

## A run

```bash
node scripts/pid-tuning/tune_run.mjs HOST --file /rect-air.gcode --name run01-legacy \
  --bpid "P300 I0 D0 V0 B0 M300 F75 T10 S2" --dir RUNS [--home-before] [--home-after]
```

It needs the machine Idle and Ready to Cut. It sets the gains, arms `$BLOG`, runs the SD file, watches
every report and log line (stopping on the faults above), saves and downloads the capture to
`RUNS/NAME-beltlog.csv`, writes everything it saw to `RUNS/NAME.log`, reads back the learned values,
and with `--home-*` rapids to work X0 Y0 at the current Z (refused while Z is below the work zero).
If the WebSocket drops mid-job it reconnects. Run it in the background and wait for it to finish;
don't poll. Always pass every gain in `--bpid` so a run doesn't inherit the last one's.

If it stops early, read the end of `NAME.log` before anything else, and check the machine with `?`.

It prints any `encoder jumped` warning without stopping: an encoder read that was further from the
one before than a belt can travel, which is what a wrong read that came with no I2C error looks
like. `$MDIAG` gives each encoder's totals since boot (reads, failed, jumps).

## Scoring

```bash
cd scripts/pid-tuning
python3 compare_runs.py --config RUNS/maslow.yaml --gcode RUNS/rect-air.gcode RUNS/run01-legacy RUNS/run02-best
python3 edge_offsets.py --config RUNS/maslow.yaml --blog RUNS/run02-best-beltlog.csv --gcode RUNS/rect-air.gcode
python3 fit_drive.py RUNS/run01-legacy-beltlog.csv
python3 score_run.py --config RUNS/maslow.yaml --blog RUNS/run02-best-beltlog.csv --gcode RUNS/rect-air.gcode --events
```

- `compare_runs.py`: one row per run. Mean error across the edges by direction (+X/−X: Y error;
  +Y/−Y: X error), cross-track median/p90/max, lag, corner and overshoot median/p90, hold error p90
  per belt (TL TR BL BR). All mm.
- `edge_offsets.py`: every straight edge, with its height, direction and lap.
- `belt_offsets.py`: per-belt lag and constant per-direction error, and the XY error those predict.
- `fit_drive.py` (on a Legacy run): PWM per mm/s per belt and direction: the V to use.

Everything is **spool side** (encoders vs targets). Belt stretch, sled friction and cutting forces
don't show; only measuring the cut does. Compare corners only between runs at the same spot: they
vary with position (0.08 vs 0.15 mm median at two spots on one frame).

## Procedure

1. Air runs at the same spot: Legacy, then M4 Recommended. Check `fit_drive.py` on the Legacy run: if the
   slope isn't ~20, try V at the fitted slope.
2. If corners are worse with M4 Recommended, sweep V (e.g. 15, 20, 25) with I300 S2 at that spot. Lower V than
   the slope: corners overshoot a lot and learned values carry the speed part (large, mostly one
   sign); higher: learned paying-out values go well below −75 and corner p90 rises.
3. Check the learned values after each run: none should sit at ±M (300). If they do, the I limit is
   too low for that machine's load.
4. Cut runs (with the user): Legacy and the chosen gains, fresh material each. Ask the user to
   measure each rectangle's inner and outer width and height: centreline = mean of the two, slot =
   half the difference (should be close to the bit diameter for every edge; if not, a reading is
   swapped). A CW vs CCW size difference that's the same for both gain settings is cutting force,
   not belt control.
5. Write the results (tables, learned values, what was chosen and why) where the user keeps notes.

## Saving the result

On the web UI's FluidNC settings page (Config Items): `/Maslow_Belt_PID` is Legacy, M4 Recommended or Custom,
with `/Maslow_Belt_PID_P`, `_I`, `_V`. A preset fills in its gains; setting a gain makes it Custom;
either takes effect at once and is saved to the config file. From a terminal:
`$/Maslow_Belt_PID=M4 Recommended` or `$/Maslow_Belt_PID_V=18`, then `$CO` to write the file. These are config
changes: only with the user's OK.
