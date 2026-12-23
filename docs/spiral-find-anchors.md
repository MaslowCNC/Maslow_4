# Spiral Find Anchors (experimental)

Find Anchors normally stops at 17 to 89 grid points and pulls the belts tight at each one. With
`Maslow_Spiral` on, it measures while it moves instead. After the usual measurement at the centre, the
sled spirals out to the edge of the grid's area in about a lap, goes round the outer ring, turns back
at an end of the ring's short axis (a side of a tall frame, the top or bottom of a wide one) and goes
round it the other way, then returns to the centre. All four belts stay tight the whole time, and the
anchor estimate improves as it goes.

Why the outer ring: with 400 samples and 0.3 mm of random noise, a spiral spread over the whole area pins
the anchors to 0.81 mm (all five numbers together), the outer ring alone to 0.45 mm. Samples near the
centre add nothing. A rectangle is no better than the ellipse (0.43 mm) and has corners to stop at.
Diagonals through the centre can't separate the anchors at all. A 1.5 times larger ring would give
0.20 mm, but on the machine one pull is already at its limit round most of this one.

**Status:** experimental. It has run eight times, all on one Mini with a 24 V board (2026-11-23 and 24). Run 6, at
15 mm/s, is the last result to trust: complete in 5 min 21 s with a 0.33 mm rms fit. Run 8, at 25 mm/s, completed
with bad samples in it. On 2026-12-22 the branch was brought up to date with the 36 V firmware and the new web UI
(`webui/`). Two runs on a 36 V board that day, on a frame wider than it is tall, stopped after a third of a lap: they
began from default anchors, which the spiral could not do then. The third began the same way and finished
([Starting without known anchors](#starting-without-known-anchors)), but its anchors are wrong by about 1 cm, because that
machine still had the full-size Maslow's arm heights ([Check the arm heights first](#check-the-arm-heights-first)). The
fourth, with the right heights, finished with a 0.31 mm fit, and after it the belts were tight when jogging round the work
area. But the sled moved in jerks. The smoother control made after that run ([Moving smoothly](#moving-smoothly)) has been
tested only in the simulation. See also [What the later runs showed](#what-the-later-runs-showed) and
[Before trusting it](#before-trusting-it).

## Check the arm heights first

`tlZ`, `trZ`, `blZ` and `brZ` say how far each belt at its arm is above the same belt at its anchor. Every measurement and
every move turns belt lengths into distances with them. When they are wrong, Find Anchors still finds the anchors that fit
best with them and reports a good fit, but the belts are then too long in some places and too short in others.

A full-size Maslow's four arms are 22 mm apart (100, 56, 34 and 78 mm). **A Mini's are 13 mm apart**, and its default
configs had the full-size numbers until 2026-12-22. Which arm is the lowest depends on which way round the sled sits in its
frame. In the CAD (sled bottom to belt centre) it is TR 16.5, TL 29.5, BR 42.5, BL 55.5 mm, which is also what the data of
36vmaslow.local fit best; maslow.local has TL 18, BL 29, TR 42, BR 55, a quarter turn on. So look which arm is where, measure
each belt's height at its arm and at its anchor, and set the differences. The arm itself is 151 mm (`armLength` 121 plus
`beltEndExtension` 30). After changing any of these, find the anchors again.

On 36vmaslow.local the full-size heights made BR up to 1 cm too long at the top left of a 1206 x 709 mm frame and left the
rest of the work area looking right. Two things now point to wrong heights:

- At start-up the firmware warns when a Mini's heights are too far apart to be a Mini's.
- After the final fit, a spiral run fits the same belt lengths again with the arms in each of the four orders the sled can
  sit in, which takes a few seconds with the belts holding. If one of them costs less than 0.87 times what the heights in the
  config do, a warning names that order and its heights. The anchors are saved all the same. In six recordings of two Minis,
  the right heights never cost more than 1.05 times what the best of the others did. In the three that got far enough to be
  saved, wrong ones cost 1.26 times as much and up. In 72 simulated runs on a Mini there was no false warning, and wrong
  heights were noticed every time unless the arms took 3 Nm to turn (then 13 of 24 times for another order, 22 of 24 for the
  full-size heights). It can't tell an order that isn't one of the four, or a height that is a few mm off.

## Turning it on

On this branch it is on by default. To use the grid instead until the next restart:

```
$/Maslow_Spiral=false
```

| Setting | Default | |
|---|---|---|
| `Maslow_Spiral` | true (on this branch) | use the spiral for Find Anchors |
| `Maslow_Spiral_Speed` | 15 | mm/s along the path (5–30). 25 was on trial for runs 7 and 8 and still needs work |
| `Maslow_Spiral_Turns` | 4 | laps in all: about one out, the rest on the outer ring, half each way (2–8) |

**The spiral settings are never saved.** On this branch the spiral is on after every restart (send
`$/Maslow_Spiral=false` to use the grid until the next restart), the other two are at their defaults, and
`$CO` and `$CD` leave them out. Firmware without the spiral treats a key it does not know as a config
error and boots into a config alarm, so a `maslow.yaml` that carried them would break every other build.
The web UIs list them with the other Maslow settings (Settings › Advanced in the new one). A change there works
at once, but it too is gone after a restart.

The measuring tension is `Maslow_Measure_Tension` if it is set, otherwise 9 kg (that setting is saved only while it is
above 0, for the same reason). The area is the grid's: 40 % of the frame, or the grid width and height you set, inside
the work area you set. It works on horizontal machines only: on a vertical one Find Anchors uses the grid and says so.

**Stopping.** Stop (`$STOP`) during the spiral, as during any Find Anchors, ends in Belts Extended: the belts
stay hooked and their lengths stay known, so Find Anchors can be started again from wherever the sled is.
The spiral's own safety stops end there too.

Run Find Anchors as usual: Retract, Extend, Apply Tension, then Find Anchors (in the new web UI it is under Settings ›
State until the page asks for it). When a run stops itself, that page says why. On a 4340 x 3230 frame the simulation
takes about 20 minutes, against about 29 for the 89-point grid. On the Mini the two take about the same time (~5
minutes).

## On a 36 V board

Nothing here has its own 36 V numbers. The firmware scales the belt motors on that board (`DCMotor`: duty x 24/36,
measured current x 1.4), so the PWM and current values below keep the meaning they had on the 24 V machine they were
measured on. The run of 2026-12-22 14:59 bears that out: at 14-16 mm/s its held belts ran 0.57 mm behind their targets (0.60
and 0.59 in two runs on the 24 V board, with the same loop), and its standing motors drew 9-11 ADC per PWM count (9-12).

**Anchors found before 2026-12-22 on a Mini have to be found again** if its config has `fixedZ: true` and its Z was not
at 0: until then the measurements added the router's Z to the arm heights and the moves did not, so the two disagreed
by several mm (`Kinematics/BeltGeometry.h` is now the one place for this). From the 17-point grid run
of that day on 36vmaslow.local, the top anchors should come out about 7 mm lower than the ones it had saved.

The held belts have a loop of their own, whatever `Maslow_Belt_PID` is set to ([Moving smoothly](#moving-smoothly)). Jobs and
jogs keep the chosen preset.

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
sled's position. The one belt still reeling in keeps the pull it had: the plan takes the held belt nearest to coming in
as if it pulled too. (Until 2026-12-22 that pull dropped to the measuring tension for the second it takes, from 13-14 kg
to 9. In the recordings of 2026-11-24 the belt paying out on the far side then fell up to 10 mm behind, 7.6 mm in run 6,
where 8 mm ends a run.)

A belt can't push, so a held belt only gets longer as the reeling belts draw the sled away. Four things keep
that honest:

- **The path waits for the sled.** A held belt that is pulled out as it should be is at its target. When it is 1 mm behind,
  the path slows; at 3.5 mm it waits; after 6 s of waiting the run stops ("is not being pulled out").
- **A held belt's motor never runs far ahead of the belt.** The encoder reads the belt after the spool, so a motor told
  to pay out faster than the belt is leaving unwinds belt inside the arm. A held belt is never driven for more than paying
  out 8 mm/s faster than it is really moving.
- **A pulling belt that the sled leaves behind starts again at once.** Once the sled has moved on by 1.5 mm more than the belt
  has come in, the belt can't be too tight whatever its current says, so the pull gets enough drive right away: a Mini's
  motors need about 1000 ADC to start even with nothing on the belt, more than most pulls ask for.
- **A held belt that falls behind gets more tension.** Its planned tension rises (3 kg/s, up to +6 kg) and falls
  back slowly, so the reeling belts pull harder against it.

The pulls stay between 0.7 and 1.6 times the measuring tension (6.3 and 14.4 kg). When a pull would have to be stronger,
the held belt that needs less gives up tension first, down to half the measuring tension if it needs no extra at all: that
pull works mostly against the tight belt, while it is the other one that tightens the slack belt. Only then do both
pulls come down together. And once the path has to slow down for the sled, both limits rise within a second, to 8.1 and
17.1 kg (never above 17.5: a gearbox at rest slides from about 18), and fall back over 13 s. An arm that delivers a few kg less than its
current says pulls nothing at all when it is planned at 4.5 (the lower limit until 2026-12-22).

The target current of a reeling belt is the force table's value plus the current that only turns the gearbox at
that speed (about 13 ADC per mm/s on a Mini, from its free retractions). The motor constants are scaled by the
belt per turn of the encoder roller, so a 22-tooth and a 35-tooth machine both get the right feed-forward.

### Moving smoothly

Until 2026-12-22 the sled moved in jerks. In the last three minutes of that day's fourth run on the 36 V board its speed swung
by 4.3 mm/s round a mean of 14 (15 was set), and it all but stopped every 7 s. Several things did that, and each was changed:

- **The pulls had a rhythm of their own.** When a pull's current went over 1.25 times its target, the drive was cut to what
  a stalled motor needs. The belt stopped, and the sled with it, slack collected, the belt raced to take it in, and that made
  the current surge again: once every 1.1 s. Now a pull is driven for the path's speed. A motor given a steady PWM slows down
  when its belt gets tighter and speeds up when it gets looser, by about 2.3 kg per mm/s on a Mini, and that alone keeps the
  tension even. Slow trim takes the current to its target. Only the part of the PWM that makes tension is limited (250 ADC over
  the target), and the part for the speed is taken away gradually, from 400 ADC over the target on: a sled that stops dead
  would otherwise be pulled at 29 kg.
- **What a motor draws per PWM differs** from motor to motor (9 to 12 ADC on a Mini, 16 to 17 on a full-size Maslow), so each pull
  learns it while its belt stands still.
- **A pull that starts with a slack belt** gets enough current to turn within about half a second. In that run BR stood or crawled
  for 16 s near the top: the extra it was given to start was too little for a belt with nothing on it.
- **The held belts had the loop that jobs use**, 300 PWM per mm and at least 75. At that gain a Mini's belts changed direction
  about twice a second and stood still in between: its encoder roller turns 1.6 times less per mm than a full-size
  machine's. Now they get the PWM that pays out at the path's speed (`holdPwm`, about 18 + 14 per mm/s on a Mini), and the loop
  corrects only the rest, with 150 PWM per mm there and 239 on a full-size machine.
- **The path stopped and started at once** when a held belt fell behind. Now it slows down over a quarter of a second and picks up
  over two thirds. The pulling belts keep the drive for the full speed while it waits, because they bring the sled.
- **A new estimate moved the path by 30 mm** while a pulling belt hung 25 mm slack, because the point fitted to all four lengths
  was off. The path now stays where the two held belts are.
- **The belts were read a third as often while an estimate was worked out**, every 35 ms instead of 11: the solver took 32
  samples per pass of the loop. Now it takes 8.

One more thing came out of the simulation. The belts changed over in pairs at the turn to the centre: if the path left the ring
straight across the line between two opposite anchors, those two belts were level, and that kept a third from being let go.
It was then pulled out while it pulled, and the run stopped. Now each belt changes over by itself.

In the simulation, 60 machines like the one that made that run (fitted to its recording), three runs each, from anchors 10 mm off:

| | Before | Now | The real run |
|---|---|---|---|
| Finished | 128 of 180 | 180 of 180 | yes |
| Sled speed, mm/s | 13.7 +- 3.4 | 14.8 +- 1.8 | 14.1 +- 4.3 |
| Path braked to under half speed | every 3.8 s | every 44 s | every 3.9 s |
| Sled all but stopped | every 12 s | every 48 s | every 7 s |
| Path slowed | 26 % of the time | 9 % | 26 % |
| Data kept | 61 % | 81 % | 49 % |
| Highest belt tension, average and worst run | 26 and 38 kg | 24 and 26 kg | not known |
| Move error, where both finish | 0.36 mm rms | 0.29 mm rms | not known |

(Speeds and stops are from the last 177 s, which is what the recording holds. Four or five of the stops in a run are part of the
path.) It stays like that with motors that turn 20 % faster or slower or draw 15-25 % less or more per PWM, with half as much
friction again under the sled, with weaker arms, with arms that stick and with arms that bend twice as much: 480 of 480 runs
finished at +- 2.1 mm/s or better.

The belts in those runs were stiffer than real ones (100 kN, see [the constants](#before-trusting-it)). With the measured 69.85 kN
it moves the same: 14.8 +- 1.9 mm/s, and 240 of 240 runs on two Mini frames finished. The move error goes from 0.3 to 0.4 mm rms.

One thing it does not help: a sled that moves evenly doesn't shake loose an arm that sticks. In the other simulation
([below](#how-often-it-works-in-the-simulation)), whose arms take up to 2 Nm to turn, a Mini's anchors come out 0.17 mm off on
average instead of 0.12.

## How the anchors are estimated

- Every ~10 mm of path, one sample: the four XY-plane distances, which belts were pulling, and the force-balance
  coefficients of the held ones. A belt pulled harder than the measuring tension reads short, by 0.14 mm per kg and metre
  (`BELT_AXIAL_STIFFNESS` in `Kinematics/BeltGeometry.h`), so each distance is corrected to that tension, with the planned one.
- Every 4 s while moving, a few iterations of `SpiralSolver`, a slice of samples per loop. After the first lap
  it fits each arm's current → tension error and its drift besides the anchors (before that there is too little
  data to tell them apart, and a loose estimate moves the path). The roles keep changing, so these
  errors are observable here, which they aren't in the grid (where every belt is pulled when measured).
- After each estimate, the spiral grows only while the predicted move error on the next ring is small. It
  waits at most one lap: circling one ring adds little and lets slow tension drift build up.
- If, after the first lap, an estimate's residual is above 1.5 mm, the run stops: a belt is slipping or
  snagged, or a setting is wrong.
- If fewer than 10 samples have passed the data gate after 1.5 laps, the run stops and names what most of
  the data was lost to. A sample is kept only while two belts pull at known tensions, both have taken up
  1 mm since they started pulling, both currents are within 25 % of their targets, both held belts are
  within 2 mm of theirs, and the speed is steady. These thresholds are guesses until tuned on a machine.
- A belt that hangs slack, or an arm that sticks and points past its anchor, always reads too long; only stretch makes a
  belt read short. So each fit starts as a plain one and then counts a reading less the further it is off, sooner when it is
  too long (1 mm) than too short (3 mm, both plus what 5 kg of tension stretches that belt). If 9 of 10 recent readings of
  one belt are set aside, the belt is slipping and the run stops.
- At the end, all four belts hold still while the final fit runs (in slices). It must pass the grid's
  quality gates (converged, rms ≤ 5 mm, worst residual ≤ 15 mm) before the anchors are saved, as today.
  Above 0.5 mm rms it warns, or a little more [on a large frame](#how-often-it-works-in-the-simulation).

- With each estimate the ring moves to the middle of the frame just found and takes its size (40 % of it, unless you set
  the grid's size). No belt is asked for a jump: the held belts' targets stay where they are, the path carries on from
  the point where they have the sled, and it closes on the new ring at up to 5 mm/s, waiting when the path waits.

## Starting without known anchors

When the belts measured at the centre don't fit the anchors in the config (a new machine, or anchors put back to their
defaults), Find Anchors guesses the frame: a square with the right distance from its middle to its corners. For a
1212 x 687 mm frame that is a 985 mm square. The grid then needs six points to get a first real estimate, with moves
between them that leave belts loose. The spiral needs none of that. After the measurement at the centre all four belts
stay tight:

- **Small circles first.** The middle of any rectangle is as far from all four corners, so near the middle the square
  works whatever the real shape is: the sled goes round a stretched circle, and the two belts that are reeling in take
  up the difference. What the guess gets wrong grows with the square of the distance from the middle, so the sled stays
  on the first ring (50 mm on a Mini, 150 mm on a Maslow 4.1) until it knows the frame. It joins that ring at whichever
  end of its axes it can reach with no belt near the point where it changes from coming in to paying out, because there
  the guess gives a belt the wrong job.
- **The frame from those circles.** Every 2 s the samples so far are fitted three times, starting from a wide, a square
  and a tall rectangle, with a slight preference for rectangles. The best fit is used once it is within 0.7 mm rms
  ([more on a large frame](#how-often-it-works-in-the-simulation)), the sled has been 60 mm from side to side and from top
  to bottom, the solver puts its own error on the first ring under a quarter of the ring's radius, and no fit of another
  shape costs less than 4 times as much. (From part of a small ring,
  a frame that is no rectangle can look like a tall one or a wide one. And samples from a slack belt can fit a wrong frame
  well: the first 16 s of a run of 2026-11-23 gave one 163 mm too narrow at 0.46 mm rms, but with an error of 24 mm on the
  50 mm ring, against 4 to 11 mm for the good ones.)
- **Then as usual.** The ring moves to that frame, which is fitted from scratch every 2 s until the check above lets the
  spiral grow. If nothing has fitted after three laps, the run stops: "the belt lengths don't fit any anchor positions".

The guess is recognised by being exactly square, so a run that is started again after a failed one begins this way too.
So does a frame entered by hand as an exact square, which costs it about half a minute.

### How often it works, in the simulation

The older simulation puts the sled wherever the held belts' lengths say, even where a belt would have to push it, so it
never sees slack. A second one has belts that only pull (`tests/test_unit/SpiralDynamicMachine.h`), arms that deliver less
than their current says, friction, and belts that stick for a moment while paying out. The sticking matters. In the
recordings of 2026-11-24 and 2026-12-22 a held belt is more than 0.35 mm further behind than its loop explains up to 20 %
of the time, once or twice a second for about 0.1 s, and each time its planned tension goes up. Without it, simulated
machines that look like run 6 hardly ever finish, though run 6 did. With it, 39 of the 40 (out of 1,200 random ones) that
look most like run 6 do.

With starts up to 15 % of the frame's shorter side off the middle:

| Frame | From the guess | From anchors 20 mm off | Move error after a finished run |
|---|---|---|---|
| 1212 x 687 (36vmaslow.local) | 96 of 96 | 96 of 96 | 0.23 mm rms, 0.9 in the worst run |
| 706 x 1202 (the Mini of the runs below) | 96 of 96 | 96 of 96 | 0.24 mm rms, 1.2 in the worst run |
| 800 x 816 | 96 of 96 | 96 of 96 | 0.09 mm rms, 0.5 in the worst run |
| 1485 x 985, skewed | 96 of 96 | 96 of 96 | 0.35 mm rms, 0.9 in the worst run |
| 1500 x 600 | 96 of 96 | 96 of 96 | 0.35 mm rms, 0.6 in the worst run |
| 600 x 1500 | 96 of 96 | 96 of 96 | 0.35 mm rms, 0.7 in the worst run |
| 1300 x 2600, Maslow 4 | 32 of 32 | 31 of 32 | 0.88 mm rms, 1.4 in the worst run |
| 3605 x 2302, Maslow 4 | 32 of 32 | 32 of 32 | 1.79 mm rms, 2.9 in the worst run |
| 4000 x 1800, Maslow 4 | 32 of 32 | 32 of 32 | 1.87 mm rms, 3.1 in the worst run |
| 4335 x 3229, Maslow 4 | 31 of 32 | 31 of 32 | 2.03 mm rms, 3.3 in the worst run |

These machines have 2-5 kg of friction, arms that on average pull up to 3.5 kg less than their current says and take up to
2 Nm to turn, and 0.2-1.5 sticks a second. Their belts stretch as much as the measured one, and their arm heights are right.
(One run from the guess on the largest frame was still going when the simulation's 50 minutes were up.) Earlier versions on the
same machines, with belts of 100 kN except in the last row. That one is further off because soft belts are harder: with them, the
version before it ends 2.1 mm off on the large frames from anchors 20 mm off, and this one 1.6 mm.

| Version | Mini's frames | Large frames |
|---|---|---|
| that made the run of 2026-12-22 14:59 | 1,088 of 1,152, 0.39 mm | 228 of 256, 1.1 mm |
| that made the run of 21:19 | 1,137 of 1,152, 0.15 mm | 234 of 256, 1.2 mm |
| with the smoother control | 1,152 of 1,152, 0.17 mm | 256 of 256, 0.95 mm |
| now, with belts of 69.85 kN | 1,152 of 1,152, 0.27 mm | 253 of 256, 1.64 mm |

The simulation that was fitted to the run of 21:19 ([Moving smoothly](#moving-smoothly)) moves more like the real machine. With
belts of 69.85 kN, 478 of 480 runs on two Mini frames finish there, from anchors 10 mm off or from the guess (600 of 600 with belts
of 100 kN, some of them from 20 mm off), and so do 118 of 120 on two full-size frames from anchors 10 mm off.

From the guess, a large frame needs a looser limit for the first estimate than a Mini. The longer and stretchier a belt, the more
a tension that isn't what the current says changes its length: on machines with nothing wrong, that estimate fits to 0.3 mm rms on
a Mini (the median, 0.8 at most) and to 0.8 mm on the full-size frames (1.6 at most). So the limit is 0.7 mm while a belt from the
middle of the frame is no longer than 550 mm, and grows from there by what 3 kg stretches the rest of it:

| From the guess | Limit | Finished with 0.7 mm | Finished with this limit |
|---|---|---|---|
| the two Minis | 0.7 mm | 238 of 240 | the same runs |
| 3605 x 2302 | 1.3 mm | 29 of 60 | 59 of 60 |
| 4340 x 3230 | 1.5 mm | 15 of 60 | 58 of 60 |

The runs that finish are as good as before (1.2 mm rms on average, the worst 4.3 mm). The limit is not what keeps wrong frames out:
with or without it, about one in four of the first estimates on a full-size frame is more than 5 % off in width or height. The
next ones put that right: all 29 runs that began like that on machines with nothing wrong finished, 1.4 mm off on average against
1.2 for the others. Machines with one fault, 24 on each of four frames from 2440 x 1220 to 4340 x 3230 mm, finish more often too.
The hardest pull on a belt in all of those runs stays the same, 33 kg, except where a belt slips (37 kg against 35):

| Fault | Finished with 0.7 mm | Finished with this limit |
|---|---|---|
| one arm pulls 6 kg less than its current says | 41 of 96 | 82 of 96 |
| arms take 3 Nm to turn | 54 of 96 | 93 of 96 |
| 3 kg more friction | 44 of 96 | 91 of 96 |
| a belt starts 60 mm slack | 41 of 96 | 80 of 96 |
| a belt slips on its pulley, by 0.05-0.25 mm/s | none | 2 of 96 |

Those last two are bad: 7 and 16 mm off, on the largest frame, with a belt slipping by 0.05 mm/s. That isn't new. From known
anchors, where this limit plays no part, one run in 24 like that gets through too (7 mm off), and none with a belt that slips twice
as fast. No full-size Maslow has run the spiral yet.

This limit does let one mistake through. With a Mini's `encoderTeeth` on a full-size machine, 57 of 96 runs finish instead of 17, with a
frame 1.5 times too large. The firmware compares that setting with the board when it starts, and says so in the log.

The warning that the final fit is rough had the same problem: at 0.5 mm it came with most good runs on the two largest frames. So its
limit grows too. It is 0.5 mm on a Mini, and on a larger frame that and what 2.5 kg stretches the rest of a belt from the middle, added as
independent errors are. That is 15-20 % above the roughest good run on every frame:

| Good runs on | Fit, median and roughest | Limit | Warning at 0.5 mm | Warning at this limit |
|---|---|---|---|---|
| the two Minis | 0.31 and 0.42 mm | 0.5 mm | none of 119 | none of 119 |
| 2440 x 1220 | 0.39 and 0.46 mm | 0.55 mm | none of 57 | none of 57 |
| 1300 x 2600 | 0.41 and 0.49 mm | 0.57 mm | none of 60 | none of 60 |
| 3605 x 2302 | 0.53 and 0.60 mm | 0.71 mm | 41 of 59 | none of 59 |
| 4340 x 3230 | 0.64 and 0.75 mm | 0.86 mm | 59 of 59 | none of 59 |

(In the simulation behind the first table, the roughest good fit on the largest frame is 0.65 mm.)

No warning doesn't mean that all is well. The fit sets aside the readings that don't fit, and what is left nearly always fits. In 2,592
simulated runs, on eight frames, this warning never came: not with the faults above, nor with wrong `encoderTeeth`, arm lengths or arm
heights. On the Mini-sized frames it never came at 0.5 mm either. The run of 2026-12-22 14:59 was saved with 0.81 mm and this warning
because of its arm heights, but by a version that counted every reading in full. What was recorded of it, its last 2 min 40 s, fits to
0.34 mm now with the same heights. Arms in the wrong order have a check of their own, after the final fit. Nothing notices a wrong arm
length: 30 mm off, a Mini's moves end up 1.6 mm off instead of 0.3.

Counting every reading in full is no better measure. It tells the four worst simulated runs on large frames (2.2 mm and up) from the good
ones (2.0 mm at most), but the good run of 2026-12-22 21:19 has 2.4 mm.

Forty machines fitted to the recording of the morning of 2026-12-22 (36vmaslow.local; arms 1.7 to 3 kg weak on average, up to
6) were harder for that version: 291 of 320 finished from the guess and 151 of 160 from good anchors. With the tension plan as
it was that morning, 40 and 35 of 160 did.

On a rectangular Mini the frame is known after about 35 s, 80 s at the latest (the skewed one: 1 and 2 minutes), with its
middle within 25 mm. A whole run takes 5 to 9 minutes there, and 13 to 30 on a full-size frame.

The simulation knows only what the recordings showed. It has not been checked against a run with these changes.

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
| `Spiral Find Anchors: the shape of the frame isn't known yet: small circles around the middle until the belts show it` | start, when the frame was guessed |
| `Spiral Find Anchors: the frame is about W x H mm (N samples, fit rms R mm)`, with `: spiralling out` once the spiral may grow | the first estimate used after that start |
| `Spiral: lap L at P %, N samples, kept K % (take-up 9, current 21, ...), fit R mm \| TL hold +0.8 \| BL pull 9.6kg 846/815 pwm 92 \| ...` | every 5 s, and once more when a run stops itself |
| `Spiral Find Anchors: lap L, N samples, fit rms R mm, spiral at P %, tl=(..) tr=(..) brX=..` | every half lap, once an estimate is in use |
| `Spiral Find Anchors: fitting N samples from M m of path, kept K % (...)` | the sweep is over |
| `Spiral Find Anchors fit: rms=..mm max=..mm samples=N converged=.. arm tension errors (kg): ..` | the final fit |
| `Spiral Find Anchors fit rms R mm is high: ...` (warning) | the final fit is rougher than good runs' on a frame of that size |
| `Spiral Find Anchors: readings set aside as too long: TL 1 %, ...` | with the final fit; a warning from 20 % of one belt's readings |
| `Spiral Find Anchors: arm heights: with the lowest arm first, the order TR TL BR BL x0.65, ...` | the four orders tried, each against the heights in the config |
| `Spiral Find Anchors: the arm heights look wrong. ...` (warning) | one of them fits much better |
| `CLBM:[...]` | up to 100 of the samples, for offline checks |
| `Find Anchors recompute complete: ...`, then the usual `Find Anchors complete` | saved |
| `Spiral Find Anchors stopped: <reason>` (error) | a guard, the residual check or the no-data check stopped it |
| `Spiral trace: N rows (S s) saved to /spiral_trace.bin` | a few seconds after any run ends, once the machine is idle |

The `Spiral:` line is for tuning. `path at N % speed` appears while the path is waiting for the sled. A held belt
shows its reading minus its target, its motor current, and `+N kg` when its planned tension has been raised. `kept` is the share of the last 5 s whose data passed the gate, and the
brackets say what the rest was lost to, in percent: `three held`, `no plan` (the force balance could not be
solved), `ramp` (starting or stopping), `take-up` (a belt had just started pulling), `current` (a pulling
belt's current was off its target) and `lag` (a held belt was more than 2 mm from its target). A held belt
shows its reading minus its target in mm; a pulling belt shows its planned tension, measured / target
current (ADC) and PWM.

## The trace

Every run records all four belts 50 times a second (the last 2 min 40 s) in a second PSRAM block of 440 KB, and writes
it to `/spiral_trace.bin` on the local filesystem when the run is over and the machine is idle with its steppers off,
a little per pass of the update loop (6 s on the 24 V Mini; longer on a board whose flash erases slowly). A job or a
jog pauses it. Then the memory is freed. If it doesn't fit, the file is removed again. Little-endian: a
`SpiralTraceHeader` (magic `SPT1`, header and row sizes, row count, belt per turn, arm extension, speed, tension, the
five anchor coordinates and the centre at the start, the four arm-to-anchor heights, and since 2026-12-22 the first 160
anchor estimates the path was moved to, with their times, 64 in that day's files), then 56-byte `SpiralTraceRow`s, oldest first:
time (ms), four belt lengths (float), four currents, four motor commands, four "aux" values (held: reading minus
target in 0.01 mm; reeling: target current), the path point (0.1 mm from the ring's centre, in the frame of the estimate
in use), which belts are reeling, the path speed in percent, per belt the added tension (held) or planned tension
(reeling) in 0.1 kg, how many of the header's estimates were in use by then, and a 1 where a held belt's motor command is what
the motor gets. (0 in recordings up to 2026-12-22 21:28: there the loop put 75 to 1023 on the motor for 0 to 1023.) The header
has grown, so go by its size field for where the rows begin. The structs are in `Calibration.cpp`.

## What the first run showed

Mini, 2026-11-23, 15 mm/s, 9 kg. For 12 s the sled stayed within about 1 mm of the path, the reeling belts' currents
were within 8 % of target and 68-100 % of the data was kept. But the four belt readings show slack building on one
diagonal from 8 s on, up to the ~2.3 mm an arm can push past its encoder. Then the paying-out belt stopped coming
out, its position loop drove out at full power (unwinding belt inside the arm), and the run stopped at 8 mm.

- The reeling belts were on their target **current** but far below the planned **tension**. Part of that is the
  running current (330-500 ADC at 15 mm/s with no load on that machine, against 260 in the table); the rest is
  not explained yet, which is what the trace is for.
- The feed-forward constant was for a 22-tooth roller; the Mini's belts run 73 mm/s at full PWM, not 46.
- The first estimate (24 samples, all 13 parameters) moved the path 5-7 mm.

## What the later runs showed

Same machine and settings. Each run got further and each stop was a different way for the belts to end up standing
still:

- **Run 2 (20 s).** A pull that read far over its target as it broke away was cut to stall power and never started
  again, because a stalled motor's current says nothing about the belt. Now it retries after a wait.
- **Run 3 (67 s, 1.5 laps).** The path waited for a held belt, the pulling belts then expected no movement and stood
  at their target currents. Now pulls are still expected in while the path waits, and one that stands still is nudged.
- **Run 4 (92 s, 1.9 laps, spiral at 71 %).** A held belt that had fallen behind had 6 kg of extra tension planned,
  which asked one pull for 20 kg. The limit cut that pull to 14.4 kg and left the other at 14, so the sled was drawn
  3 mm towards the stronger side, away from where the held belt would tighten. Then the path stopped: the other held
  belt could not pay out, a pulling belt can't give back, and the sled was locked. Now both pulls come down together
  when one would pass the limit, and the waiting path creeps (`waitFeed`) instead of stopping.

- **Run 5 (140 s, 2.2 laps, spiral at 100 %).** Estimates on the 62-95 % rings were within 5 mm of the grid's
  anchors at 0.26-0.30 mm. Then a pull planned at only 4.5 kg stood still for 8 s on exactly its target current (a
  stalled motor's current follows its PWM, and the trim had taken the nudge back out) while the sled moved on: 55 mm
  of slack, samples still taken, fit 3.3 mm, run stopped. Now the nudge raises the current wanted, a standing pull is
  not on target (no samples), and one that stands 8 s fails the run.

- **Run 6 (5 min, complete).** 4.75 laps, 418 samples, rms 0.33 mm, max 1.8 mm, saved: tl=(-2.46, 1205.31)
  tr=(706.52, 1201.26) brX=710.59, against the grid's (-0.13, 1202.38), (703.61, 1200.81), 705.43. Over the trace's
  moving rows the four belt readings agree to 0.50 mm rms with the new anchors and 2.05 mm with the grid's. Not
  checked against anything independent yet. The fitted arm tension errors (TL 9.5, TR 4.6, BL 1.4, BR 15.1 kg) are
  too large to be tension errors: those terms are absorbing something else.

- **Run 7 (25 mm/s, 168 s, stopped at lap 3.65).** The centre check before it read BL -1.6, BR -1.5 mm with run 6's
  anchors (BL -1.5, BR +3.3 with the grid's). At 25 mm/s the held belts ran 1.24 mm behind their targets where the
  model said 0.98, so nearly every held belt had the full 6 kg of extra tension planned, the path kept slowing
  (50-85 % of the data lost to waiting), and the fit was 0.43 mm against 0.30. The lag is now the measured one
  (`holdPwmPerRevS`, `holdFloorPwm`). The stop: the turn back came at the upper left of the full ring, where TL needs
  13 kg before any extra; stopped there, TL stood on its 14.4 kg limit and the nudge was capped just above it. The cap
  is now 1600 ADC (2000 since 2026-12-22, when the pulls got a higher limit too), and the turn back comes at the end of
  the ring's short axis.

- **Run 8 (25 mm/s, the path with the outer ring both ways, 274 s, completed).** The way out took 1.87 laps (the
  estimates held it at 55 % for most of the first lap), the turn back came at the left side at lap 3.75, and the run
  ended at 5.68 laps and 6.28 m with 564 samples. The fit was 0.43-0.49 mm until lap 4.2, then 0.86: on the way back
  BL, pulling at its 4.5 kg minimum, went 27 mm slack for 4 s. Its PWM was flipping between ~200 and ~30 on
  alternate ticks: the reading after each step up carries a burst of current, which the pull took for a belt at its
  target and dropped the speed feed-forward, and the next reading put it back. The belt came in at 3 mm/s where the
  sled came at 22, with its current "on target" often enough for samples to be taken. The saved result (0.81 mm rms,
  worst sample 11.7 mm, tl=(-2.449,1208.185) tr=(706.066,1201.228) brX=710.983, tlY 2.9 mm from run 6's) includes
  those samples and should not be trusted. Now the feed-forward moves a step per tick (`FOLLOW_FALL_MM_S`,
  `FOLLOW_RISE_MM_S`, `LATCH_FALL_MM_S`), and no sample is taken while a pulling belt's length has run more than
  3 mm from the path's rate within a second (`slackMm`, shown as "slack" in the progress lines). On the run's trace
  that check marks the whole event from 3 mm of slack on, and under 1 % of the rest.

- **Two runs on a 36 V board (2026-12-22, a 1212 x 687 mm frame, 15 mm/s, both stopped at lap 0.31).** From default
  anchors, so from a 985 mm square. The belts were tight and the estimates were on their way to the real frame (1009 x
  967, 1055 x 916 and 1093 x 870 mm at 16.5, 20.6 and 24.6 s), but the ring stayed round the middle of the square, which in
  the real frame is 117 mm left and 149 mm above the middle. With each estimate the path slid that way, 75 mm in 5 s,
  until BR was 10 mm behind it ("could not follow its target"). Now the ring moves with the estimates, and the spiral
  grows only once it knows the frame ([Starting without known anchors](#starting-without-known-anchors)). The recording
  also shows the belts sticking: the held ones were planned at up to 6 kg extra and the path waited 17 % of the time,
  though no belt was slack for most of it.

- **The third run on the 36 V board (2026-12-22 14:59, 6 min 51 s, completed).** From a 985 mm square, with the belts tight from
  the first circle on. 651 samples, 0.81 mm rms, worst 7.7 mm, tension errors of -17 to -32 kg. The belts were then tight
  everywhere except at the top left. Three things were wrong:
  - The arm heights were the full-size Maslow's ([above](#check-the-arm-heights-first)). With the CAD's, the same recording
    fits at 0.27 mm instead of 0.34 and the tension errors nearly vanish, and in a replay of the jogs that followed the belts
    stay within 3 mm of their targets instead of BR going far off.
  - BR, pulling, had read far too much current and stood for 4.5 s while the path went on: up to 27 mm of slack. Now a pull the
    sled leaves behind starts again at once.
  - Readings of slack belts and stuck arms counted in full, and the tension errors soaked them up. Now they are set aside.

- **The fourth run on the 36 V board (2026-12-22 21:19, 8 min 53 s, completed).** From the anchors that the run of 14:59 had saved,
  up to 9 mm off, with the arm heights set right. 741 samples, 0.31 mm rms, tension errors of -2 to 0 kg, 7 to 11 % of each belt's readings set aside. From lap 2
  on the estimates stayed within 1.5 mm. tl=(-0.23, 712.98) tr=(1202.93, 711.30) brX=1200.45, and the four orders of the arms cost
  1.00 as set and 1.10 to 1.30 otherwise. The user found the belts much tighter when jogging than before.
  - The run of 14:59 fitted again with these heights gives tl=(-1.07, 708.71) tr=(1205.47, 706.23) brX=1202.57: 5 mm lower and
    2 mm wider. That is within what either recording can tell (+-1.5 and +-3 mm for the height, which trades against the width),
    and a move with the one instead of the other goes 0.8 mm wrong. Measuring the distances between the anchors would tell.
  - The sled moved in jerks, and only half of the data was good. [Moving smoothly](#moving-smoothly) has the causes and what was
    changed.

Still open: the estimates made on the small rings sit 10-20 mm from the anchors the grid found (they came back to
within 12 mm at 59 %), and in the run of 2026-12-22 21:19 40 mm from the final
ones after half a lap and 18 mm after one, though the anchors it began with were only 9 mm off. The held belts are planned at 4-6 kg extra for most of a lap; belts that stick explain most of that,
arms that pull less than their currents say the rest, and which of the two matters more is not known.

From known anchors, the first estimate, from 20 samples, is still used however uncertain it is.

## Code

| File | |
|---|---|
| `Maslow/SpiralSweep.*` | path, belt roles, tension plan, data gate, guards |
| `Maslow/MovingPull.*` | the current loop of a belt reeling in while the sled moves |
| `Maslow/SpiralSolver.*` | the anchor solver (variable projection, float per sample, runs in slices) |
| `Maslow/SpiralFindAnchors.*` | ties them together: estimates while moving, the growth check, the final fit |
| `Maslow/Calibration.cpp` (`spiral_loop()` and around) | reads the belts, drives the motors, logs, saves |
| `tests/test_unit/Spiral*`, `MovingPullTest.cpp` | native tests, including whole runs against two virtual machines: a quasi-static one, and one whose belts can only pull |
| `docs/calibration-simulation/spiral-simulator*.js` | the design study (spiral vs grid, error sources) |

The four classes have no hardware access, so `pio test -e tests -f test_unit` runs them all.

## Before trusting it

The simulations find a Mini's anchors to within 0.1-0.4 mm and a full-size frame's to within 1-2 mm, from a start
10-20 mm off or unknown, with arm tension errors, misjudged friction and noise. But these things are guesses until
measured on a machine:

1. **A belt reeling in at a set current while the sled moves.** The first run says the moving tension sits far
   below the static force-current table, by more than the running current explains. Until that is measured
   (from a trace, or on the bench with a spring scale inline at 5, 15 and 25 mm/s), the tensions used for the
   stretch compensation are not known to better than several kg.
2. **Role handovers:** the gearbox's dead time when a belt reverses, and the ~2–3 % of the path where three belts are
   held. That the last pull is now kept up there is untested; before, it was where the held belts fell furthest behind.
3. **The solver's cost on the ESP32-S3:** about 350 multiply-adds and 12 square roots per sample per pass
   (~1,500 with the arm terms) are estimated, not measured. Watch for `Slow ... took N ms` warnings.
4. **Constants:** the sled's friction (2 kg), the 1.5 mm abort and a Mini's 0.5 mm warning come from the bench notes and the
   simulation. The belt's stiffness is measured, on one length of belt: 69,850 N (PR #1204). Until 2026-12-23 it was taken as
   100 kN, which nobody had measured. Fitted again with the measured value, the recordings of two Minis move their top anchors by
   up to 1.3 mm and their moves by 0.1-0.2 mm. They fit about equally well with either, so they can't tell which is right.
5. **Friction and weak arms.** The simulated runs that stopped had mostly an arm 5 kg or more weaker than its current says.
   What a real arm delivers while it moves is not known (see 1).
6. **Model errors** (anchor heights, arm length, frame flex) are not simulated. On the real Mini they gave
   ~0.15 mm of residual with the balanced grid.
7. **The stretch at the measuring tension itself** is not corrected, here or in the grid. At 9 kg a belt is 0.13 % longer than it
   reads, so the frame comes out about 1 mm per metre too small (0.09 % by tape after three grid runs, PR #1204). The belts are
   as tight as they should be all the same, because moves pay them out by the same measure. PR #1204 corrects both for the
   grid. While its setting is on, it marks any anchors saved through `setCalibrationAnchors()` as corrected, and the spiral saves
   its anchors that way. So where the two come together the spiral has to correct its readings too, or every belt ends up about
   0.1 % too short.
8. **The smoother control** of 2026-12-22 has only run in the simulation. In its first run the `Spiral:` lines should seldom
   say `path at N % speed`, and `kept` should be near 80 %, against 49 % in the run before it.

A first run on the Mini, compared with a balanced grid run on the same setup, will show most of this.
