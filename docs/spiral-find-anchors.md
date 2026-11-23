# Spiral Find Anchors (experimental)

Find Anchors normally stops at 17 to 89 grid points and pulls the belts tight at each one. With
`Maslow_Spiral` on, it measures while it moves instead. After the usual measurement at the centre, the
sled spirals out over the same area as the grid and back in between the outbound rings, in the
opposite direction. All four belts stay tight the whole time, and the anchor estimate improves as it
goes.

**Status:** built and tested in simulation only (native unit tests against a virtual machine). It
has not run on a machine yet. See [Before trusting it](#before-trusting-it).

## Turning it on

```
$/Maslow_Spiral=true
```

| Setting | Default | |
|---|---|---|
| `Maslow_Spiral` | false | use the spiral for Find Anchors |
| `Maslow_Spiral_Speed` | 15 | mm/s along the path (5–30) |
| `Maslow_Spiral_Turns` | 4 | laps, out and back together (2–8) |

**The spiral settings are never saved.** They are off (and at their defaults) after every restart, and
`$CO` and `$CD` leave them out. Firmware without the spiral treats a key it does not know as a config
error and boots into a config alarm, so a `maslow.yaml` that carried them would break every other build.
They do not show in the web UI's settings either.

The measuring tension is `Maslow_Measure_Tension` if it is set, otherwise 9 kg. The area is the grid's: 40 %
of the frame, or the grid width and height you set, inside the work area you set. It works on horizontal
machines only: on a vertical one Find Anchors uses the grid and says so.

**Stopping.** Stop (`$STOP`) during the spiral, as during any Find Anchors, ends in Belts Extended: the belts
stay hooked and their lengths stay known, so Find Anchors can be started again from wherever the sled is.
The spiral's own safety stops end there too.

Run Find Anchors as usual: Retract, Extend, Apply Tension, then Find Anchors. On a 4340 x 3230 frame the
simulation takes about 17 minutes, against about 29 for the 89-point grid. On the Mini the two take about the
same time (~5 minutes).

## How the belts are driven

A belt can only be held at a set tension through its motor current while it is reeling in: paying out, the
gearbox back-drives at 8–21 kg ([arm-behavior.md](arm-behavior.md)). Holding all four belts in position
doesn't work either, because the anchors are still wrong and the belts would fight. So at every moment:

- the two belts getting longer fastest are **position-controlled**, and they set the path;
- the other two are **reeled in at a set current** (`MovingPull`). They take up whatever the real geometry
  needs, so the belts stay tight even while the anchor estimate is still off.

The pulling targets are chosen so the held belts land at the measuring tension, with the sled's sliding friction
in the force balance (a moving version of `planBalancedPull()`). The belt directions come from the sled position
fitted to the four measured lengths. Roles rotate with the direction of travel, and each handover is bumpless:
a belt that starts holding starts where it is, and its target then closes on the model's distance at 1 mm/s.
When three belts get longer at once (~2–3 % of the path), three are position-controlled, nothing is recorded,
and the targets just follow the model's distance: closing one in would pull it against the two that set the
sled's position.

## How the anchors are estimated

- Every ~10 mm of path, one sample: the four XY-plane distances (stretch-compensated with the planned
  tensions), which belts were pulling, and the force-balance coefficients of the held ones.
- Every 4 s while moving, a few iterations of `SpiralSolver`, a slice of samples per loop. Besides the
  anchors it fits each arm's current → tension error and its drift. The roles keep changing, so these
  errors are observable here, which they aren't in the grid (where every belt is pulled when measured).
- After each estimate, the spiral grows only while the predicted move error on the next ring is small. It
  waits at most one lap: circling one ring adds little and lets slow tension drift build up.
- If, after the first lap, an estimate's residual is above 1.5 mm, the run stops: a belt is slipping or
  snagged, or a setting is wrong.
- If fewer than 10 samples have passed the data gate after 1.5 laps, the run stops and names what most of
  the data was lost to. A sample is kept only while two belts pull at known tensions, both have taken up
  1 mm since they started pulling, both currents are within 25 % of their targets, both held belts are
  within 2 mm of theirs, and the speed is steady. These thresholds are guesses until tuned on a machine.
- At the end, all four belts hold still while the final fit runs (in slices). It must pass the grid's
  quality gates (converged, rms ≤ 5 mm, worst residual ≤ 15 mm) before the anchors are saved, as today.
  Above 0.5 mm rms it warns.

## Memory

One block in PSRAM while it runs: 3,000 samples × 48 bytes plus the run's state, about 150 KB of the
~1.9 MB free. It is allocated explicitly with `MALLOC_CAP_SPIRAM`, because a plain allocation that PSRAM
can't serve would quietly fall back to internal RAM. It is freed on every way out (completion, failure,
`$STOP`, E-stop). Internal RAM gains only the settings, a pointer and two flags. Name tables are kept as
character arrays: a table of string pointers lands in RAM on this build.

## Log lines

| Line | When |
|---|---|
| `Spiral Find Anchors: W x H mm, N laps at S mm/s, T kg, K KB of PSRAM` | start |
| `Waypoint N coordinates: X=.. Y=..` | every 50 mm (the WebUI's Find Anchors trace, same format as the grid's) |
| `Spiral: lap L at P %, N samples, kept K % (take-up 9, current 21, ...), fit R mm \| TL hold +0.8 \| BL pull 9.6kg 846/815 pwm 92 \| ...` | every 5 s, and once more when a run stops itself |
| `Spiral Find Anchors: lap L, N samples, fit rms R mm, spiral at P %, tl=(..) tr=(..) brX=..` | every half lap, once there is an estimate |
| `Spiral Find Anchors: fitting N samples from M m of path, kept K % (...)` | the sweep is over |
| `Spiral Find Anchors fit: rms=..mm max=..mm samples=N converged=.. arm tension errors (kg): ..` | the final fit |
| `CLBM:[...]` | up to 100 of the samples, for offline checks |
| `Find Anchors recompute complete: ...`, then the usual `Find Anchors complete` | saved |
| `Spiral Find Anchors stopped: <reason>` (error) | a guard, the residual check or the no-data check stopped it |

The `Spiral:` line is for tuning. `kept` is the share of the last 5 s whose data passed the gate, and the
brackets say what the rest was lost to, in percent: `three held`, `no plan` (the force balance could not be
solved), `ramp` (starting or stopping), `take-up` (a belt had just started pulling), `current` (a pulling
belt's current was off its target) and `lag` (a held belt was more than 2 mm from its target). A held belt
shows its reading minus its target in mm; a pulling belt shows its planned tension, measured / target
current (ADC) and PWM.

## Code

| File | |
|---|---|
| `Maslow/SpiralSweep.*` | path, belt roles, tension plan, data gate, guards |
| `Maslow/MovingPull.*` | the current loop of a belt reeling in while the sled moves |
| `Maslow/SpiralSolver.*` | the anchor solver (variable projection, float per sample, runs in slices) |
| `Maslow/SpiralFindAnchors.*` | ties them together: estimates while moving, the growth check, the final fit |
| `Maslow/Calibration.cpp` (`spiral_loop()` and around) | reads the belts, drives the motors, logs, saves |
| `tests/test_unit/Spiral*`, `MovingPullTest.cpp` | native tests, including whole runs against a virtual machine |
| `docs/calibration-simulation/spiral-simulator*.js` | the design study (spiral vs grid, error sources) |

The four classes have no hardware access, so `pio test -e tests -f test_unit` runs them all.

## Before trusting it

The simulation finds the anchors to within 0.13 mm (Mini) and 0.26 mm (4340 x 3230 frame) from a start
20–45 mm off, with arm tension errors, misjudged friction and noise. But these things are guesses until
measured on a machine:

1. **A belt reeling in at a set current while the sled moves.** Do the gains in `MovingPull` hold the
   tension, and how far does the moving tension sit from the static force-current table? This is the first
   thing to measure, on the bench with a spring scale inline, at 5, 15 and 25 mm/s.
2. **Role handovers:** the gearbox's dead time when a belt reverses, and whether three held belts (in the
   ~2–3 % of the path where three get longer at once) fight.
3. **The solver's cost on the ESP32-S3:** about 350 multiply-adds and 12 square roots per sample per pass
   (~1,500 with the arm terms) are estimated, not measured. Watch for `Slow ... took N ms` warnings.
4. **Constants:** the belt stiffness (EA 100 kN), the sled's friction (2 kg), the 1.5 mm abort and the
   0.5 mm warning come from the bench notes and the simulation.
5. **Model errors** (anchor heights, arm length, frame flex) are not simulated. On the real Mini they gave
   ~0.15 mm of residual with the balanced grid.

A first run on the Mini, compared with a balanced grid run on the same setup, will show most of this.
