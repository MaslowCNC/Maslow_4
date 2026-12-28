# Unified Control Board 36V: revisions

The 36 V Unified Control Board: ESP32-S3 XY controller plus an STM32G474 (U20) driving the spindle from a 36 V bus.

Each revision is the commit that holds its design files (only v1.0 has a git tag too, see below the table). The
revision is printed on the top silkscreen under the board name ("UNIFIED CONTROL BOARD / 36V   v1.0", at x 7.5,
y 61–64 mm). That text is `v${REVISION}`, so it follows the Rev field of the board's title block: change the Rev there
and the silkscreen changes with it.

| Revision | In git | Status |
|---|---|---|
| v1.0 | tag `hw/ucb-36v/v1.0` (commit 484b1944b) | Built and assembled: board 1 (`maslow36v.local`) |
| v1.1 | commit 94d0de994 (branch `36V-board-v1.1`) | Layout done, DRC clean, fab files in `jlcpcb/`, ordered at JLCPCB (Nov 2026). Sync firmware written and verified on a v1.0 bodge (USB power) |
| v1.2 | commit 8ceb44b15 | Never ordered: v1.3 replaced it. Four layers. Against v1.1: link UART moved to PA9/PA10 in the schematic and layout (both nets routed, C44/C49 moved); sense ground restored (VAC_CONTROL, TEMP2, DETECTORLED off the B.Cu west of the shunts); vacuum fan tach on a 4-pin Nano-Fit CN10; the eight motor and encoder connectors 1 mm further in from the edge and evenly spaced; the edge follows the two front motors' path, so they swing from 31° to 110°; the XT60 with the fan connector behind it on one narrow tab; an upright USB-C socket; C1 out of the back left motor's way; Amass MR30 connectors for the spindle motors; C49 on the bottom side, out of the dust channel; 10 mΩ current shunts with a matching bias; the schematic redrawn as nine pages (`docs/schematic.pdf`); DRC and ERC clean |
| **v1.3** | **this folder, on `Maslow-Main`**; ordered from commit 22e0e9876 | The current version. v1.2's circuit, parts, connectors, outline and holes on six layers: two solid ground layers, every capacitor's place reviewed (50 of 87 moved), every signal track drawn again. The silkscreen says `v1.3`. Black, with gold scrolls and the name on both sides. Checked by script and by three AI reviews, looked at in KiCad by the user and checked against the housing in the CAD (25 December 2026). Ordered at JLCPCB the same day, 5 boards with 3 of them assembled; nothing measured. Comparison with v1.2: `docs/six-layer-board.md`. `jlcpcb/` holds its order files |

To open an older revision without touching your checkout:

```bash
git worktree add ../ucb-36v-v1.0 hw/ucb-36v/v1.0
```

For the other revisions use the commit from the table. v1.0's tag starts with `hw/` so the firmware release workflow,
which runs on `v*.*.*` tags, never picks it up.

Don't tag newer revisions. The firmware takes its version number from `git describe --tags`, and that is the nearest tag
of any name except `nightly`: with a tag on v1.3, the next nightly would call itself `hw/ucb-36v/v1.3-1-g…` (tried in a
copy on 25 December 2026). For such tags `firmware/git-version.py`, `ESP3D-WEBUI/gulpfile.js` and
`.github/workflows/nightly.yml` would have to leave out `hw/*` as well.

## v1.0

v1.0 is the design that was ordered and assembled as board 1. The only change at tagging was the revision text on
the silkscreen and in the title block.

### Known problem: U9's switching noise in the current sense

U9 (TPS54360B, the 36 V to 3.3 V buck) switches at about 480.7 kHz, free-running on R30. The G474 samples the
six phase currents at 20 kHz. The buck's switching edges drift through the sampling instant, so the ripple
aliases to a slow beat (about 550 Hz at 20 kHz PWM). It moved to 4222 Hz at 20.2 kHz PWM, which is
24 × 20,204 Hz − 480.7 kHz.

- All six channels move together. That is one disturbance on what they share: the 3V3A bias and reference, fed
  from 3V3 through the ferrite FB1, and the ground.
- Motor 1 phase B is five times worse than the other channels, and in opposite phase. Its shunt-side net SB1 took
  a 76 mm detour that ran on In2 directly over U9's switch node and L1. Its edge was −0.28 mm from SW_NODE copper
  (overlapping in plan view) and 0.14 mm from L1's body.
- The noise doubled when the bus went from 24 V to 36 V, because the switch node swings the full bus voltage.

The G474 firmware works around it (spindle-g474 on branch `36V-G474-firmware`, BRINGUP.md step 7):
- The comparator trip is raised to 30 A, with a 0.75 µs filter (BKF 0xC).
- The software trip is 18 A, five samples in a row.

The defaults were 20 A and 15 A × 3.

### Known on v1.0: the per-phase current gains are off by the same amounts on every board

The firmware's `#GCAL` measures each phase's sense gain from the rule that a star motor's three currents sum to
zero. Two v1.0 boards give the same result to the third decimal:

| | M1 a | M1 b | M1 c | M2 a | M2 b | M2 c |
|---|---|---|---|---|---|---|
| board 1 | 1.111 | 0.906 | 0.983 | 0.889 | 1.076 | 1.035 |
| board 2 | 1.111 | 0.905 | 0.984 | 0.886 | 1.078 | 1.037 |

A correction of up to ±11 % that repeats between boards comes from the design, not from the 1 % parts. The
likely cause is the layout: where each sense net taps its shunt, and the copper that tap shares with the motor
current. That has not been checked against the copper. The firmware stores the correction per board (`#GSAVE`).
v1.1 moves SB1's tap to R114's own pad and re-routes many other nets, so run `#GCAL` on the first v1.1 board and
compare all six.

### Reworks to try on a v1.0 board

These are the v1.1 changes done by hand, in order of value. Coordinates are KiCad board coordinates in mm.

1. **Bench-supply test (no parts removed).** This test shows whether U9 is the whole story.
   - Hold 3V3 at 3.35–3.4 V from a linear lab supply, wired to C33's pads, with a 1 A limit. U9 regulates to
     3.28 V and can't sink current, so it stops switching.
   - Turn on 36 V first, then 3.3 V. Turn off in the reverse order.
   - Then compare `#NOISE`, `#CMPTEST` and a 24k spin against the BRINGUP.md numbers.
2. **SB1 reroute.**
   - Cut the top-layer segment from (−24.3, 70.0) to (−24.3, 71.7), just before SB1 drops to R117.
   - Run a wire on the bottom from R114 pin 1 (−20.1, 44.2) to R117 pin 1 (−24.0, 66.2).
   - The old detour is then left attached only at the shunt, 5 mΩ from ground.
3. **3V3A filter.** Replace FB1 with a 4.7 Ω 0603 and add 10–22 µF on 3V3A next to C145.
4. **Sync bodge** (one capacitor, one wire; route in `docs/v1.0-sync-bodge.svg`, capacitor in
   `docs/v1.0-sync-capacitor-3d.svg`).
   - Fit a 10 pF C0G capacitor (0402 or 0603) standing on end on R30's pad 1, which is U9's RT/CLK node, on the
     bottom. Only pad 1 is used: R30's pad 2 is ground, so the capacitor must not lie across R30.
   - Solder a fine insulated wire (30 AWG Kynar or enamelled) to U20 pin 57 (PB4), the 8th pin from the left on the
     top row as the board sits in KiCad (pin 64 is the top-left corner pin, beside the pin-1 dot). PB4, and pins 56 and 58 beside it, are unconnected on v1.0.
   - Top side, 8 mm: lay it up past C140 and R177 to J1's lower alignment hole at (-38.6, 51.0) and push it through.
     The hole is unplated. Using it means the Tag-Connect plug no longer seats; if you need SWD, take the wire around
     the left board edge near (-40, 65) instead (20 mm on top).
   - Bottom side, about 59 mm: down the left edge, along the curved bottom edge to about (-17, 73), then diagonally up
     past C29 to the capacitor's free end. Tape it down. The closest sense net is ISB1, 1.2 mm away for a few mm
     near (-33, 69). No sense trace is crossed.
   - The capacitor belongs at the RT end: the wire then carries the driven 3.3 V clock, and the high-impedance RT
     node stays 2 mm long.
   - The sync firmware below drives it from boot. Fitted and verified on board 2 (22 pF, USB and 36 V): U9 locks.

## v1.1 (in progress)

v1.1 fixes the noise at the source. SB1 no longer runs over the buck (change 1), and the buck itself moves away
from the motor stage and the sense nets, down to the curved bottom edge of the board (change 4).

### Changes

**1. SB1 rerouted away from U9.**
- All of v1.0's SB1 copper is removed (70 items, including the tap at Q13's source pads).
- SB1 now runs from R114's own pad 1, a Kelvin tap at the shunt, to R117's via-in-pad at (−24.0, 66.2).
- The new route is 47.5 mm long with 5 vias (B.Cu 10 mm, F.Cu 11 mm, In2 26 mm). It stays at x ≤ −13.8 mm, west
  of the buck.
- With U9 still in its v1.0 place, this alone gave 5.5 mm to SW_NODE copper and 9.9 mm to L1's body, the same
  clearance SA1 had. In v1.0 it was −0.28 mm and 0.14 mm. With the buck moved (change 4) it is 13.6 mm and 15.4 mm.
- The before/after map is `docs/v1.1-SB1-before-after.png` (drawn before the buck moved).

![SB1 before (red) and after (green), U9's buck parts in orange](docs/v1.1-SB1-before-after.png)

**2. 3V3A RC filter.**
- FB1 (600 Ω at 100 MHz ferrite, only a few ohms at 480 kHz) becomes R178, 4.7 Ω 0603 (AC0603FR-074R7L, LCSC
  C144651). It sits in the same place, at (−27.9, 68.6) on the top.
- New C164, 22 µF 0805 (CL21A226MAQNNNE, C45783), on the bottom at (−17.8, 69.7), tied to R120's 3V3A pad.
- The corner frequency moves to about 1.5 kHz, roughly 30× more attenuation at the buck frequency than before.
- About 10–20 mA flows through R178, so 3V3A sits 50–100 mV below 3V3. That is harmless: the sense bias, the ADC
  reference (VREF+) and the comparator DAC all come from 3V3A, so they drop together, and the offsets are
  calibrated at startup.

**3. U9 synchronised to the PWM.**
- New C165, 10 pF C0G 0402 (CL05C100JB5NNNC, C32949), on the bottom beside R30, 2.7 mm of track from U9 pin 4
  (RT/CLK).
- The new net U9_SYNC runs from U20 pin 57 (PB4, TIM3_CH1 on AF2) to C165: 43.6 mm, 5 vias, top and bottom layers
  only.
  - PB4 is the only spare timer pin that gets out of the G474's fan-out at all (PB5, next to it, routes the same
    way; PB10, PA4, PC9, PA9, PA10, PB3 and PB9 have no route). Its first two vias duck under the G474 to escape.
  - No high-impedance sense node (IS*) comes within 2 mm of it on the same layer. Its closest neighbours are
    TEMP2 (a slow thermistor input, 0.57 mm, for 4.8 mm) and a crossing of SA1 (shunt side, 0.67 mm).
- This is the TPS54360B datasheet's (SNVSB93) recommended way to drive RT/CLK from a low-impedance clock: AC
  coupling through 10 pF, with RT staying in place to ground.
- R30 (200 kΩ, about 500 kHz) still sets the free-running frequency. The buck runs at that frequency until the
  clock arrives, and falls back to it if the clock stops (G474 reset or bootloader).

**4. The 3V3 buck moved to the curved bottom edge** (`tools/v1.1_u9move.py`).
- U9 goes from (−3.6, 56.9), beside motor 1's stage and sense routes, to (1.1, 68.6), turned 180° so its switch node
  (pin 8, D5, L1) faces east, away from the sense side. L1 sits by the board edge.
- U9, L1, D5, C31 and C32 keep their layout and bottom-layer copper. The feedback, compensation and RT parts (R27,
  R29, R30, C165, R31, C29, C30) are re-placed so FB, COMP and RT each leave their pin directly: FB 3.1 mm, COMP
  6.6 mm, RT 2.7 mm of track. v1.0's COMP had to hop through In2.
- The output caps C33 (22 µF) and C23 (10 µF) move next to L1's output pad. They were 9 mm away, so the output ripple
  current ran through the 3V3 plane and the ground under the stage.
- That area is crossed on the top layer by a bundle of long signals (BoardCOM1, INLA1, SPINDLE_RST_X, 12V_GD), so the
  buck keeps its copper on the bottom layer. Vias only go where the bundle leaves room.
  - U9's thermal pad now joins the bottom ground pour solidly (it had thermal spokes) and keeps 2 vias (it had 5).
  - R27's 3V3 tap and L1's output each have a via to the 3V3 plane.
  - Seven more ground vias tie the bottom pour around the buck to the top pour: two that moved with D5, and five
    new ones by the ground pads of C33, C23, D5, C29 and R30.
- Re-routed because of the move:
  - VSUP from D1, D2 and C28 to C32, the new input hub.
  - INLC1: its In2 hop ended in a via where C32's ground pad now sits. It is now top layer only.
  - BoardCOM2: its In2 run would have crossed right over the new switch node. It now runs on the top layer past the
    buck and drops to In2 well clear of it.
- Switch-node copper to the nearest sense nets, edge to edge:

  | Net | v1.0 | v1.1 before the move | v1.1 |
  |---|---|---|---|
  | SB1 | −0.28 mm (over it) | 5.5 mm | 13.6 mm |
  | SA1 | 5.9 mm | 5.9 mm | 19.4 mm |
  | SA2 | 6.3 mm | 6.3 mm | 22.2 mm |
  | SC1 | 9.4 mm | 9.4 mm | 22.9 mm |
  | nearest IS* (MCU side) | 11.9 mm | 11.9 mm | 20.4 mm |

  L1's body is now at least 15.4 mm from any sense net (v1.0: 0.14 mm from SB1, 10.3 mm from SA1).

![The buck's parts before (red outlines) and after (orange), sense nets in cyan, the RC block in blue, U9_SYNC in green](docs/v1.1-buck-move.png)

**5. Track stubs removed** (`tools/v1.1_stubs.py`, `tools/v1.1_stubs_fixups.py`).

These came from v1.0's routing, which has all of them: DRC reported them as dangling tracks and a dangling via.
- 13 track ends that ran past their last connection were cut back to it. The cuts range from 0.15 mm (ISB1) to
  3.54 mm (SCL); the others are VAC_CONTROL 2.05, DETECTORLED 1.70, SCL0 1.05, PHC2 0.73 and 1.13, SCL3 0.70,
  BoardCOM2 0.70, GHB1 0.70, GHC2_G 0.55, GHA1 0.35 and INHC2 0.35 mm.
- A PHC2 via at (−3.25, 26.8) joined nothing. It went, along with the 3.3 mm chain of tiny bottom-layer segments
  that led to it from R139's link, running past R139's gate pad.
- U22 pin 12 (PHC2) reached its via only through a diagonal that clipped the pad's corner and ran 0.3 mm past it. It
  now has a straight 0.3 mm bottom-layer track from the via (−0.9, 34.35) into the pad's centre.

**6. Every route reviewed** (`docs/route-review.md` has the full log, `tools/netreview.py` and friends did the work).

Each routed net was traced on its own: stubs, loops, staircases, detours between pads and detours inside a route.
Almost everything this found came from v1.0's routing.
- **Removed:** dead copper and router fragments. That was 19 dead pieces, about 310 fragments, and one pair of
  identical stacked segments.
- **Straightened:** staircases, over 300 chains of them.
- **Shortened.** 30 detoured routes got shorter. Each was kept only if a full DRC afterwards showed nothing new. The
  biggest were:
  - SCL 72.5 → 48.6 mm;
  - INHC1 83.4 → 52.2 mm;
  - GHC1_G 48.1 → 18.6 mm;
  - BoardCOM2 99.6 → 73.9 mm with 7 → 3 vias;
  - the In2 up-and-over beside U2 on Net-(U2-IPROPI), 20.2 → 11.4 mm.
- **Fewer vias** where the length allows: BR IN2 5 → 2, SPINDLE_RST_X 4 → 2, TEMP2 5 → 3, INHB2 3 → 1 and
  SPINDLE_BOOT_X 4 → 2.
- **The rules every new route followed:**
  - it stays off In1, the VCC plane that feeds the motor stages;
  - it keeps clear of the sense nets;
  - the sense nets themselves were only straightened, keeping 0.25 mm more than the clearance.
- **Back on 45/90 degrees.** The review's string-pulls had left 38 % of the track length at odd angles.
  `tools/octi.py` re-routed about 330 runs on 45/90 (2.9 % of the length is now off-angle, v1.0 had 1.5 %).
  PHB2's bump into U22 pin 15 is now one 0.3 mm run.
- **Hand edits merged.** Some hand edits had been made on the v1.0 copy, and step 7 of the log goes through them net by net:
  - applied: WiFi LED, INLA2, TR IN2 and BL IN1;
  - not applied where v1.1's route is shorter or clashes with it;
  - not applied for PHA1, because it cuts Q10's pour island off.
- **Totals:** 3194 → 2167 track segments, 597 → 577 vias, 5796 → 5330 mm of track.

**7. Pre-order review: the buck's grounding** (`docs/design-review-v1.1.md`, `tools/v1.1_buck_grounding.py`).

The review before ordering found three weaknesses in the buck's layout. The script that moved the buck (change 4)
had left them: it only placed vias in the gaps of the top-layer track bundle that crosses the new spot.
- **U9's exposed pad** had 2 ground vias; v1.0 had 5. It has 5 again, in the gaps between INLA1, BoardCOM1 and
  SPINDLE_RST_X above it.
- **The 3.3 V output** reached the 3V3 plane through one via on a 0.3 mm track; v1.0 had 3 vias. Two more now sit
  on the output copper, between C33 and L1 and below C23.
- **The switching loop's ground return.** On the bottom layer, the pours at C32's ground pad and at D5's anode
  don't meet, so the return current crossed to the top-layer pour through vias 5–10 mm away. v1.0's loop was no
  better. The loop also sat over the 3V3 plane, so the 36 V switch node coupled into 3V3.
  - New zone `GND In2 under the buck`: a GND island on In2 under C32, U9, D5, the switch node and L1's switch pad
    (109 mm², the settings of `GND In2 under the stages`). Nine GND vias stitch it.
  - A GND via at (−5.30, 69.80), 1.1 mm from C32's ground pad, on a 0.6 mm track.
  - The 3V3 plane keeps its structure: the buck's three output vias and the feedback via stay in it.

Nothing else in the review needed a board change. The JLCPCB files in `jlcpcb/` are regenerated from this board.

Schematic: R178 and C164 are on the Spindle Drive sheet, where PB4's no-connect became the `U9_SYNC` label.
C165 is on the root sheet with the `RT` and `U9_SYNC` labels. The title block is Rev 1.1, so the silkscreen reads
"36V   v1.1".

### Considered and left alone

- **C107 (ISB1's filter capacitor) stays 100 pF.** Changing it to 330 pF was a rework option for boards with the
  old SB1 route. The reroute removes the cause, and the larger value would slow that phase's settling.

### Checks (as of this commit)

- **ERC:** no new problems (42 `pin_not_driven` against 43 in v1.0, plus 4 missing power flags and one stray
  no-connect flag that v1.0 has too).
- **DRC** (with schematic parity): no errors, nothing unconnected, no dangling tracks or vias.
  - 192 warnings: track width, silkscreen and footprint-library ones, as in v1.0's 267.
  - 237 at the stub clean-up (change 5). The 30 that went before that were the 14 dangling items, track-width
    warnings on the thin stub fragments, and silkscreen warnings that left with the moved parts.
  - The route review (change 6) took off 45 more, mostly track-width warnings on fragments. The count of track-width
    warnings on the narrow phase taps moves with how many segments each tap is drawn in, not with the copper.
- **GND connectivity:** `tools/repair.py --list` finds no GND pour island cut off from the main GND, in v1.0 or now.
  - It follows thermal spokes and pad-to-track links. `tools/gndcheck.py` can't, so its component count isn't a
    count of islands.
  - The route review's TEMP2 re-route split R144's bottom-layer pour off; a stitching via at (−24.69, 33.30) joins it
    again.
  - The pre-order review added a GND island on In2 under the buck (change 7). The In1 VCC plane is one piece and
    the In2 3V3 plane has 6 islands (v1.0: 7), with 35 vias and pads in its main part (v1.0: 33).
  - Two GND stitching vias at (−22.56, 50.5) and (−23.56, 50.5) are gone: SB1's bottom leg cut off the small
    island they sat on.
  - The first v1.1 commit's stitching via at (−2.10, 61.55), for the ground pocket at U9's old RT pin, left with
    the buck.
- **Contact circles:** every new or moved bottom part sits 60–77 mm from the origin, well clear of the r18/r27
  contact circles.
- **C28's can:** its courtyard only covers its pads, but the 10 × 10 mm can spans x 9.0–19.9, y 62.2–73.0. The moved
  parts stay west of x 9.0.

### Still to do before ordering v1.1

1. **Look over the moved buck, U9_SYNC and the re-routed nets in KiCad.** All were placed or routed by script. DRC
   is clean, but nobody has looked at them in the editor yet. `docs/route-review.md` lists every re-routed net, and
   its images show the biggest changes.
2. **At JLCPCB.** The files in `jlcpcb/` are regenerated for v1.1 (69 BOM lines, 238 parts, 583 vias);
   `jlcpcb/ORDER_NOTES.txt` has the settings.
   - Check the rotations of the moved buck parts and the three new parts in the placement preview.
   - Confirm stock. On 2026-11-21 a lookup showed 0 for C14663 (100 nF/50 V 0603, 25 places) and C19666 (4.7 µF
     0603, C144). C15725, already in the BOM, fits every C14663 position.
3. **Optional: a board-revision code.** Neither MCU can currently tell v1.0 from v1.1, and the firmware needs that
   to pick the trip thresholds. Two cheap ways:
   - a strap on a spare G474 pin (PD2 pin 55, or PF0/PF1 pins 5–6);
   - a different value in the XY board's version divider, passed on to the G474.

### Firmware for the sync clock

Written on branch `36V-G474-firmware` (commits 680483506, 4606e6f0c and 7130b2304, `spindle-g474/`; details in its
BRINGUP.md, "Board 2 results"). It drives every board the same way: on a v1.0 board without the bodge PB4 is
unconnected.

- **Pin.** PB4 = TIM3_CH1 on AF2. `hw::init` sets `UCPD1_DBDIS` (PB4 is also UCPD1_CC2) and drives PB4 low;
  `#SYNC 0` drives it low again.
- **Clock.** 500 kHz (ARR 339 at 170 MHz), exactly 25 periods per 20 kHz PWM period, 100 ns high (17 ticks).
- **Phase.** TIM1's TRGO is its update event (once per period, at the peak); TIM3 starts on it in trigger mode.
  The trigger starts TIM3 from 0 whatever CNT was preset to, so `syncStart` then measures the phase against
  TIM1's counter and moves TIM3's (error 0, spread 0 on board 2). Both count the same clock, so it holds.
- **Where the edges go: measured, not predicted.** The rising edge is 30 ticks (0.18 µs) after the PWM peak. At
  36 V with only the logic load U9 runs in discontinuous mode: a short on-time, then the inductor current
  reaches zero and the switch node rings. A phase sweep at 36 V found 10-40 quiet, a noisy plateau at 110-240
  and 280-320 worse than no clock at all. My first default (170, worked out from U9's two edges alone) sat on
  the plateau. 30 is also quiet on USB power.
- **Order at boot.** The clock starts before the current-sense zero is measured: once U9 locks, its ripple lands
  on the samples as a fixed offset (up to ~240 counts on M1b at the worst phase). `#SYNC` changes are refused
  while the drive runs and re-measure the zero. The offset also follows U9's input voltage, so the zero is
  measured again when the bus has moved by more than 4 V and is steady, with the drive off (USB first, then
  36 V). Seen on board 2 when the 36 V was switched off and on.
- **The clock can't block the drive.** At a bad phase the ripple pushes a zero past the firmware's sense-fault
  limit (2010 ± 310 counts; at 36 V, M1b at phases 280-320). The firmware then stops the clock and measures the
  zero without it, and tries the clock again after the next bus change. At the default phase the zeros are
  1971-2024 at 36 V, and M1b's shift from its clock-off zero (+58 counts) is flat across 10-50.
- **Verified on board 2** (v1.0 + bodge with a 22 pF capacitor, no motors, 2026-11-23). U9 also runs from USB
  through D2 (VSUP is diode-ORed from VCC and USB 5 V), so the first tests needed no 36 V.
  - `#PINCAP`: PB4 takes ~575 ns to rise on its pull-up, against 171-253 ns for the unconnected PB3, PB5 and PD2:
    the wire and capacitor are connected through to U9's RT/CLK pin.
  - `#NOISE` sd in counts (M1 a b c, M2 a b c), 36.4 V: clock off 58 / 273 / 39 / 62 / 42 / 30, clock on 9 / 21 /
    9 / 8 / 5 / 7. On USB power: 34 / 125 / 23 / 36 / 22 / 15 -> 4 / 4 / 2 / 2 / 2 / 2.
  - The spectrum's peak at U9's alias (4-6 kHz, 55-60 % of the power with the clock off) is gone with it on.
    M1b keeps short bursts (~0.4 ms, likely WiFi load steps on U9): SB1 runs over U9 on v1.0, v1.1 moves both.
  - `#CMPTEST` (drive off): no break at 20, 15, 10 or 7 A with the clock on or off, and the comparators read high
    about as often either way. Sync moves the sampled noise, not the analog spikes the 0.75 µs break filter
    rejects. On a v1.0 board it is worth less than the SB1 reroute.
- **Spinning** (board 2, both motors loose, 36.2 V, 15 spins to 24,000 RPM without a fault; BRINGUP.md has the
  table). Clock on against clock off:
  - Measurement error (the sum of the three phase currents, which is zero in the motor): 0.30 / 0.18 A against
    2.15 / 0.94 A at 3,000 RPM (motor 1 / motor 2), 0.48 / 0.40 A against 2.19 / 1.00 A at 12,000, and 1.1 / 0.65 A
    against 2.4 / 1.2 A at 24,000.
  - Torque-current ripple at 12,000 RPM: 0.23 / 0.11 A against 1.24 / 0.99 A.
  - At 24,000 RPM motor 1 no longer runs into the voltage limit: 0.00-0.01 % of the PWM periods clipped against
    5.5-5.8 %. Board 1, never synchronised, clips 6-8 % there.
  - Largest single phase-current sample at 24,000 RPM: 8.6-9.6 A against 13.2-14.4 A (motor 1).
  - With the original trips (software 15 A, comparators 20 A, 0.75 µs filter) a 24,000 RPM run passed with the
    clock. The firmware's defaults stay raised (18 A × 5, 30 A), because the same build runs boards without the
    capacitor. Still to do: the same under cutting load, where the real current comes on top.

## v1.2 (never ordered: v1.3 replaced it)

v1.2 moves the XY ↔ G474 link UART off the pins beside motor 1 phase A's current-sense input.

v1.3 is the same circuit on a new layout. So what this section says about the circuit, the connectors, the outline and the
firmware holds for v1.3 too. What it says about tracks, layers and the places of small parts is about v1.2's four-layer
board only.

### Why

Found on board 3, the first v1.1 board, on 2026-12-07 (USB power; `spindle-g474/BRINGUP.md` on branch
`ucb-v1.1-bringup`, "Board 3 results").
- Motor 1 phase A (M1a) shows single-sample spikes of about ±1.5 A, only while the G474 transmits. They come 29 samples
  apart, or a multiple of 29: the bit edges of 115200 baud come back to the same point of the 20 kHz sampling every 29
  samples. M1a's noise grows about 8× with TX traffic while the other five channels stay flat. RX edges couple 4-5×
  more weakly per edge. Board 2 (v1.0) shows the same.
- The pins: U20 pad 13 is PA1 = ISA1 (M1a's shunt input, 1k ∥ 31.6k with 100 pF, about 100 ns). Pad 14 beside it is
  PA2, the link TX, and also OPAMP1's VOUT pad. PA3, the link RX, is on OPAMP1's input mux (VINP1 / VINM0), on
  OPAMP5's VINM1 (OPAMP5 is M2b's PGA) and is COMP2's alternate input (COMP2 is M1b's trip comparator). The size fits
  about 0.25 pF into the 100 pF node.
- The copper made it worse. v1.1's BoardCOM2 ran from pad 17 under U20 within 0.15-0.18 mm of ISA1 for about 7 mm
  (F.Cu), and 0.18 mm from SB2 on In2 for 3 mm. BoardCOM1 left pad 14 0.2 mm from ISA1 and ran 0.2 mm from ISB1 on
  In2 for 7.2 mm, west of U20.
- The firmware workaround, paced transmission (commit 0eb2a972b on `ucb-v1.1-bringup`), removes the TX spikes on
  existing boards. It does nothing for RX and costs 13 % of the link's throughput. The control effect is small (0.3 V
  for one period), so this is not a safety issue.

### The change

- **Schematic** (`tools/v1.2_schematic.py`): the link moves from USART2 to USART1, AF7 on both pins.
  - BoardCOM1 (G474 TX → ESP32-S3 IO16, U8 pin 9) goes from U20 pin 14 (PA2) to pin 43 (PA9).
  - BoardCOM2 (ESP32-S3 IO15, U8 pin 8 → G474 RX) goes from pin 17 (PA3) to pin 44 (PA10).
  - PA2 and PA3 become no-connects. The two nets had no other nodes. The title block is Rev 1.2.
- **Layout** (`tools/v1.2_link.py`): below. Both nets are routed on F.Cu and B.Cu. C44 and C49 moved to make room,
  and two GND stitching vias keep the sense ground no worse than v1.1's.
- **Sense ground** (`tools/v1.2_senseground.py`): VAC_CONTROL, TEMP2 and DETECTORLED moved off the B.Cu between U20's
  west side and the shunt column, onto In2. That gives back v1.0's ground path from VSSA to the shunts ("The sense
  ground: what v1.1 changed, and the options").
- **Vacuum fan tach** (`tools/v1.2_fantach_sch.py`, `tools/v1.2_fantach.py`): CN10 becomes a 4-pin Molex Nano-Fit 2×2
  with the fan's tach on pin 3, wired to U20's PF1 with a pull-up and a filter capacitor. VAC_CONTROL gets a
  pull-down ("Vacuum fan: tach input and a 4-pin connector").
- **Edge connectors** (`tools/v1.2_connectors.py`): the motor and encoder connectors of the four arms, CN1-CN8, move in
  from the board edge by about 1 mm and get even spacing ("Edge connectors: 1 mm further in, evenly spaced").
- **Front tab** (`tools/v1.2_front_tab.py`): the XT60 and the fan connector sit side by side on one board tab instead
  of two. The outline follows the CAD model ("Front tab: the XT60 and the fan connector side by side").
- **Spindle motor connectors** (`tools/v1.2_mr30_sch.py`, `tools/v1.2_mr30.py`): CN9 and CN11 become Amass MR30 and move
  round the ring, clear of the dust riser. See "Spindle motor connectors".
- **C49** (`tools/v1.2_c49.py`): to the bottom side, out of the dust channel ("C49: out of the dust channel").
- **Current sense**: 10 mΩ shunts and 15 kΩ bias resistors ("Current sense: 10 mΩ shunts").
- **The schematic itself**: the same circuit, redrawn as nine pages ("Schematic: redrawn as nine pages").

### Pin checks

- **(a) Analog functions of PA9 / PA10** (DS12288 Rev 5, table 12). Neither pin is an OPAMP input or output or a
  comparator input. One correction to what we assumed: PA9 carries **ADC5_IN2**, an ADC channel. It does no harm.
  ADC5 converts only the internal VOPAMP4 / VOPAMP5 channels (M2a / M2b, `hw.cpp`), and channel 2 is never selected.
  An edge would have to cross an open channel switch into a node that the opamp drives at low impedance, after the ×16
  gain. PA9's COMP5_OUT and PA10's COMP6_OUT are alternate functions, reachable only if that AF is selected; AF7 is.
  Their neighbour pad PA8 is OPAMP5_VOUT, disconnected because the firmware sets OPAINTOEN. Every other USART that
  the bootloader serves is worse: USART2 is PA2/PA3, USART3 is PC10/PC11 (INLA2/INLB2).
- **(b) ROM bootloader** (AN2606 Rev 62, section 47, table 101, STM32G47xxx/48xxx). USART1 RX is PA10 and TX is PA9,
  "alternate push-pull, pull-up", 8 bits, even parity, one stop bit. The bootloader takes the first interface that
  receives 0x7F (figure 59), so `$Spindle/G474=FLASH` works unchanged. AN2606 says nothing about the UCPD dead
  battery for any family.
- **(c) UCPD dead battery.** After every reset, until the firmware sets `PWR_CR3.UCPD1_DBDIS`, a 5.1 kΩ pull-down
  (Rd) is on PB6 while PA9 is high and on PB4 while PA10 is high (DS12288 table 12, note 5). The bootloader never
  sets the bit. The DBCC pins are FT_d inputs with at most 4.5 µA of leakage, so the link itself is not loaded. What
  the pull-downs do on v1.2, during reset and in the bootloader:
  - **PB6 (VAC_CONTROL, CN10 pin 1, no pull resistor on the board).** PA9 idles high, so the line is held low through
    5.1 kΩ (the fan off), which is better defined than v1.1's floating pin. While the bootloader answers (the flash
    read-back), the 0 bits release it. A fan input with its own pull-up would see bursts of data-rate pulses during a
    flash.
  - **PB4 (U9_SYNC, C165 into U9 RT/CLK).** In reset and in the bootloader PB4 is NJTRST with a 40 kΩ pull-up, so with
    Rd on it sits at about 0.37 V. The XY board's bytes on PA10 switch Rd: PB4 swings to about 3.3 V (rise τ ≈ 0.8 µs)
    and back. Through 10 pF that is an estimated ~2 V at RT/CLK, against a PLL threshold of 1.55-2 V. During a flash,
    U9 may jump into CLK mode on an irregular "clock" below its 160 kHz minimum, then fall back through 150 kHz.
    Worst-case ripple is below about 125 mV, and the load is logic only: not dangerous.
  - **No part is needed.** Optional: a 10 kΩ pull-down on U9_SYNC cuts the swing to about 0.4 V, but it breaks
    `#PINCAP`'s check of PB4 (that needs more than about 93 kΩ). 100 kΩ on VAC_CONTROL holds the fan line low.
  - In normal running the firmware sets DBDIS early in `hw::init`. It should still drive PB4 low before setting
    DBDIS (it does), so that no edge reaches RT/CLK at boot.
- Also in AN2606's table, and already true on v1.1: in the bootloader SPI2 drives PB14 (ISB2) as MISO at 3.3 V into
  its 1k, SPI1 drives PA6, and I2C4 pulls up PC6/PC7 (INHA2/INHB2). INHA2/INHB2 stay low against R163/R164 (4.7 kΩ),
  so it is harmless at standstill. Flash with the motors stopped, as before.

### Layout (`tools/v1.2_link.py`)

**Old copper.** Each net keeps its old route from a junction out to U8; everything nearer U20 is removed.
- BoardCOM1 keeps its via at (15.95, 47.1) and the In2 / B.Cu run from there. 19 segments (F.Cu 53.9 mm, In2 21.9 mm)
  and 4 vias go. That is the whole route west of U20, along In2 beside ISB1 and around the bottom edge through the
  bundle above the buck, plus its run up to that via.
- BoardCOM2 keeps its B.Cu route from (-4.1, 56.52). 16 segments (F.Cu 11.2, B.Cu 22.3, In2 4.5 mm) and 3 vias go.

**Why INLA1 moves.** On v1.1 nothing used PA9/PA10, and the copper round pads 41-44 filled up.
- East of the pads, C143's 3V3 via (-23.9, 57.08) is 1.9 mm out, INHC2 crosses in front of pads 41-43, and INHB2's via
  sits behind it.
- West, under the chip, INLA1 (motor 1 phase A low side, pad 45) ran along the inner ends of pads 42-44 at x -26.9.
- So INLA1's first stretch, from pad 45 to (-28.75, 58.65) where its run south starts, moves 1.85 mm further in: same
  layer, no via, 6.6 mm instead of 5.9 (INLA1 73.5 → 74.4 mm). This frees one via spot behind each pad. The spot behind
  pad 43 is within 0.05 mm of the clearance limit to SB2's and SC1's In2 runs under the chip, so only pad 44's spot
  is used.

**The pocket by pads 43/44, and the routing order.**
- Pad 44 (BoardCOM2) leaves west, 0.8 mm, to a via under U20. Pad 43 (BoardCOM1) leaves east to a via at
  (-24.58, 57.55), in a pocket:
  - on F.Cu, INHC2 runs in front of pads 40-43 and C143's 3V3 via sits above;
  - on B.Cu, C143's via, R163 / R164 (the INHA2 / INHB2 gate pull-downs, on B.Cu) and INHB2's via (-23.65, 58.4) with
    its run north-east close it. The only way out is south-east past INHB2's via.
- Both nets then cross SA2's B.Cu run on F.Cu. That run walls off U20's east side from y 42 to 63. The one gap is
  between U9_SYNC (y 56.6) and C44 / C49 (the 1 µF + 100 nF 3V3 capacitors 5 mm east of U20). With the capacitors in
  place it takes one track, so they move (the option chosen; v1.2 first tried BoardCOM1 on In2, which cut two pieces off
  the 3V3 plane).
- If BoardCOM2 is routed first on its own, it takes the inside line past INHB2's via. BoardCOM1 is then shut in the
  pocket and has to loop round BoardCOM2's via under the chip. So BoardCOM2 is routed with BoardCOM1's way out held as
  real copper (its stub, via and B.Cu run to (-23.13, 58.95)); then the hold comes off and BoardCOM1 is routed. The two
  run side by side, BoardCOM1 on the inside.

**The routes.** 45/90 throughout, F.Cu and B.Cu only, 0.15 mm track, 0.6/0.3 vias, no copper within 1 mm of an IS* net.
- **BoardCOM2 (G474 RX).**
  - It runs from the via under U20 at (-27.08, 57.50) east on B.Cu under the pad row, then south-east past INHB2's via
    (outside BoardCOM1) and along y 59.3.
  - It goes up to F.Cu at (-21.33, 57.70) and east along y 57.7 across SA2, then south-east to (-16.63, 59.30).
  - Back on B.Cu it runs east along y 59.3, then north-east into the kept route at (-4.1, 56.52).
  - 3 new vias, 4 in all as on v1.1. 78.8 mm in all (v1.1: 89.1), none on In2 (v1.1: 4.5 mm).
- **BoardCOM1 (G474 TX).**
  - From its via east of pad 43, it runs on B.Cu south past INHB2's via, along y 58.95, then north-east.
  - It goes up to F.Cu at (-20.78, 57.15) and east along y 57.15 across SA2 (north of BoardCOM2), then south-east to
    (-15.08, 59.95).
  - On B.Cu it runs east along y 59.95 to (-1.73, 59.95).
  - On F.Cu it goes north-east to (11.13, 47.10), then east into the kept via at (15.95, 47.1).
  - 4 new vias, 7 in all as on v1.1. 78.3 mm in all (v1.1: 104.1). It uses In2 only on its kept run east of
    (15.95, 47.1): 16.8 mm (v1.1: 38.7).
- The two change sides without an extra via: BoardCOM1's F.Cu diagonal after SA2 passes over BoardCOM2's B.Cu run at
  (-15.73, 59.30).
- Nearest sense copper: 1.31 mm (BoardCOM2 to ISB2, B.Cu); BoardCOM1 is 1.67 mm from ISB2. v1.1's link came within
  0.15 mm of ISA1.

**C44 and C49.**
- The rules: each goes back at the nearest free spot, on F.Cu as before. Each pad is tied straight to a via of its net,
  an existing GND via if one is in reach. The 3V3 vias land in In2's main 3V3 plane. A spot is kept only if, after a
  refill, no GND island is cut off.
- **C44 (1 µF, 0402)** sits at (-20.60, 58.95), rotated as before, 0.41 mm from its old place, in the gap south of the
  link runs. Its GND goes to v1.1's GND via at (-21.70, 59.60), which was its own, and it has a new 3V3 via at
  (-19.71, 58.40).
- **C49 (100 nF, 0603)** went to (-14.30, 56.40), 5.5 mm east of its old place, in open pour east of SA2. That is in the
  dust channel, so it has moved again since ("C49: out of the dust channel"). At (-14.30, 56.40) it had new
  vias: GND at (-15.00, 57.95), 3V3 at (-12.88, 57.12).
- Why C49 is not in the gap: placed there first (0.8 mm from its old place), its 3V3 pad, track and via cut off the GND
  round U20 pad 47, C143 and R163-R165, on both outer layers. DRC flagged it as one unconnected item.
- These are the root sheet's general 3V3 decoupling (with C40, C42 and C54), not one chip's, so the move should not
  matter electrically. v1.1's other GND via beside them, at (-18.30, 59.40), stays as stitching.

**Two GND stitching vias**, at (-7.75, 58.00) and (-6.25, 56.50), are there for the sense ground (audit, "Shunt taps and
the sense ground").
- East of SA2, the two link runs on B.Cu (y 59.3 and 59.95, x -16.6 to -1.7) cut the B.Cu pour. That pour tied the
  GND south of them, on U20's VSSA side, to the copper round the shunt column. The fill also drops two pour pieces that
  the runs close off.
- In `v1.2_gnddrop.py` that lifted the shunt pads against VSSA from 11.2-13.0 mV (v1.1) to 13.7-15.4 mV per amp of
  supply return.
- A strip of F.Cu pour crosses the runs at x -8 to -6. It touched B.Cu only on the VSSA side. The two vias tie it to the
  B.Cu north of the runs, which brings the figure to 8.2-9.9 mV.
- Routing the runs further north, where v1.1's BoardCOM2 ran, was worse: in the model's window it cut VSSA off from the
  shunts altogether.

### Audit: digital signals beside the sense inputs

Sense inputs: ISA1 PA1 (pad 13), ISB1 PA7 (21), ISC1 PB0 (24), ISA2 PB11 (33), ISC2 PB13 (35), ISB2 PB14 (36). The
firmware (`hw.cpp`) puts them on OPAMP1 VINP0, OPAMP2 VINP0, OPAMP3 VINP0, OPAMP4 VINP2, OPAMP6 VINP2 and OPAMP5 VINP0,
all in PGA ×16 with no VINM pin, outputs internal. COMP1/2/4/6/5/7 use IO1, the same pins, with INM on the DAC.

- **Neighbouring pads after the move.**
  - ISA1 (13): VBUS_SENSE (12, analog) and PA2 (14, now unconnected).
  - ISB1 (21): PA6 (20, unconnected) and TEMP1 (22, analog). BEAMBREAK (19) is two pads away.
  - ISC1 (24): TEMP2 (23, analog) and PB1 (25, unconnected).
  - ISA2 (33): VDD and PB12 (unconnected). ISC2 (35): PB12 and ISB2.
  - ISB2 (36): ISC2 and **INLC1 (37, PB15, motor 1 phase C low side)**. INHA2 (38) is two pads away.
  - Motor 1's high-side inputs INHA1/B1/C1 (pads 8-10) are 3-5 pads from ISA1, with PC3 (unconnected) and VBUS_SENSE
    between.
- **Digital nets on the unselected OPAMP / COMP mux pads after the move.**
  - **PB15 = INLC1** is OPAMP5's VINM0 (M2b's PGA) and COMP6's INM (M2a's comparator), on top of sitting beside ISB2.
  - **PA5 = BEAMBREAK** (IR1 / R45) is OPAMP2's VINM0 (M1b) and COMP2's INM. It changes state rarely and slowly.
  - Analog only, which is fine: PA0 VBUS_SENSE (COMP1 INM), PC5 TEMP2 (OPAMP1/2 VINM1).
  - Unconnected pads must stay in analog mode, the reset state: PA4, PA6, PB1, PB2, PB10, PB12, PC3, and now PA2/PA3.
  - v1.2 takes the link off PA2 (OPAMP1 VOUT, COMP2 INM) and PA3 (OPAMP1 VINP1 / VINM0, OPAMP5 VINM1, COMP2 INP).
- **When PWM edges can land near a sample.**
  - The samples are taken at the PWM peak, in the middle of the low-side on-time. A phase's INH/INL edges are
    (1 − d) · T/2 from it.
  - `DUTY_MAX` is 0.98 (`foc.cpp`), so even at full duty they are at least 0.5 µs away. Motor 2's samples are taken at
    TIM1's peak too, with TIM8 in phase.
  - A spike on a sense node decays with τ ≈ 0.1 µs. After 0.5 µs, e^−5 ≈ 0.7 % is left: an 8 mV spike like the UART's
    leaves about 1 count. In normal running PWM edges cannot reach a sample, unlike the asynchronous UART.
  - The comparators see the edges unsampled, but the 0.75 µs break filter rejects them.
  - The 40 kHz-carrier test build is the exception: edges come within 0.25 µs at full duty, leaving about 7 %.
- **Copper** (`tools/v1.2_audit.py`): closest same-layer approach of switching nets to each IS* net on v1.2, edge to
  edge, with the length of sense track within 1 mm. Unchanged from v1.1 except the link. It now comes no nearer than
  1.31 mm (BoardCOM2 to ISB2 on B.Cu); on v1.1 it was 0.15 mm from ISA1.

  | Sense net | Closest switching copper (v1.2) |
  |---|---|
  | ISA1 | SPINDLE_RST_X 0.53 mm (B.Cu, 2.6 mm), INLA1 0.61, BEAMBREAK 0.75 (1.0 mm) |
  | ISB1 | INLA1 0.33 mm, BEAMBREAK 0.70; SPINDLE_RST_X crosses it on In2 / B.Cu |
  | ISC1 | **INLA1 0.20 mm (F.Cu, 7.7 mm of ISC1 within 1 mm)** |
  | ISA2 | INLA1 0.30 mm, INLC1 0.34 (2.0 mm) |
  | ISB2 | INLC1 0.20 mm (pad adjacency, 1.0 mm), INLA1 0.22 (at ISB2's via under U20), 12V_GD 0.30 (In2; 0.20 across In2 / B.Cu at R150), INHB2 0.47 (F.Cu, along C127) |
  | ISC2 | INLC1 0.24 mm (1.3 mm), INLA1 0.39 |

  INLA1 is the largest copper aggressor. Its v1.0 route goes from pad 45 under U20, out past ISA2's pad and along ISC1
  for 7.7 mm, to the bottom-edge bundle. The buck (SW_NODE, BST, VSUP, RT) and U9_SYNC stay more than 3 mm from every
  IS* net on v1.0, v1.1 and v1.2.
- **Proposed, not done** (each moves a PWM pin or a PWM route, so it needs your OK):
  1. **INLC1 from PB15 to PB9** (TIM1_CH3N on AF12; pad 62 on the north side, unconnected, no analog function). That
     takes the last digital signal off a pad beside a sense input and off OPAMP5's and COMP6's muxes. The firmware's
     TIM1 CH3N pin changes. PF0 (AF6) is the other option, with ADC1_IN10 only.
  2. **Re-route INLA1** off the sense area (ISC1, ISA2, ISB2's via), towards U21 from pad 45. The link is settled now
     (both nets leave pads 43/44 within 1.3 mm and head east), so this can be taken on by itself.
  3. Nothing cheap and clearly safe was found that would be worth doing on its own. The timing argument above covers
     the PWM edges in normal running.
- **M2b on board 3 at 37 V** (drive off, sync on: 13.2 counts against 6.6-10 on the others; board 2 had 4.9-5.5). The
  copper near ISB2 on v1.1 against v1.0:
  - With the drive off, the PWM nets are static. 12V_GD should be quiet too: it comes from Q30's emitter, which looks
    like a linear (emitter-follower) supply.
  - What is live is the link. RX is on PA3, which is also OPAMP5's VINM1 (M2b's PGA), and v1.1's RX copper ran
    0.18 mm from SB2 on In2 for 3 mm under U20.
  - New in v1.1: U9_SYNC (B.Cu) crosses SB2 (In2) under U20 at (-26.4, 54.8), with 0.2 mm between them and no plane.
    v1.0 had no such net; board 2's bodge wire runs elsewhere. A clock locked to the PWM should add an offset, not
    sample-to-sample noise.
  - The test that separates them: `#NOISE` at 37 V with the XY board quiet, then with RX traffic (the `XUUU` lines),
    looking at M2b.
  - v1.2 removes both link paths; the U9_SYNC crossing stays.
- **Shunt taps and the sense ground** (board 3 at 36 V, `BRINGUP.md` on `ucb-v1.1-bringup`, "Board 3 at 36 V").
  - What board 3 shows:
    - `#GCAL` gains of 0.809 / 1.011 / 1.180 (M1 a b c) and 0.746 / 1.103 / 1.152 (M2): phase A reads high and phase C
      low on both motors. Board 1 (v1.0) was within 11 %.
    - An offset common to all six channels while the bridges switch, growing with speed. A motor's three currents sum to
      +2.8 A at 12000 RPM, +3.9 A at 18000 and +5.3 A at 24000. Board 2 (v1.0) stays centred.
  - **The taps (S* side) are fine on v1.1.** All six sense traces leave from their shunt's own pad 1 (R113-R115,
    R143-R145, a column of 1206s at x -21.6 on B.Cu).
    - On v1.0, SB1's trace left from the FET side of its S* pour, about 1.7 mm out from R114's pad. That explains board
      1's M1b reading about 10 % high (0.906).
    - v1.1 moved that tap onto R114's pad (change 1), and board 3's M1b is 1.011.
  - **The reference (GND side) is the problem.**
    - The PGAs measure against VSSA (U20 pad 27). VSSA reaches the shunts' pad 2 (GND, x -23.06) only through the
      general GND copper.
    - That copper comes to 11.0 mΩ between VSSA and the six pads on v1.0, 18.9 on v1.1 and 14.9 on v1.2: two to four
      times the 5 mΩ shunt (`v1.2_gnddrop.py`'s window `WIN=-46,14,4,78` at 0.15 mm; earlier whole-board runs at
      0.2-0.3 mm gave 10.6 / 10.5 / 12.3, but those do not converge).
    - Any current that shares this copper reads as phase current.
  - **The common offset.** `tools/v1.2_gnddrop.py` models the whole board's GND copper (F.Cu, In2 and B.Cu, with the
    vias) as a resistor mesh. It takes 1 A of supply return, from the bulk capacitors to the XT60's GND pin:
    - On v1.0 that 1 A moves the shunt pads 0.0-0.3 mV against VSSA. The supply return stays off the copper that joins
      them.
    - On the window that converges (`WIN=-46,14,4,78`, 0.15 / 0.125 / 0.1 mm steps), it moves them 11.2-13.0 mV on
      v1.1 and 8.2-9.9 mV on v1.2 (v1.0: 0.14-0.16). The two link runs east of SA2 alone would have made v1.2 13.7-15.4;
      the two stitching vias (Layout) more than undo that. Whole-board runs at 0.2-0.3 mm gave 2-17 mV: they do not
      resolve the narrow pour necks this current takes, and at 0.2 mm even the window gives 3-4 mV on both boards.
    - At 0.4-1 A of supply current that is roughly 0.2-2 A per channel, the size board 3 shows. In the potential maps
      the whole motor-stage region lifts against U20's corner of the pours on v1.1; on v1.0 both sit at one potential.
    - Not resolved: the model puts the stage above VSSA, which with `SENSE_SIGN` = −1 reads as a negative offset, but
      board 3's sum is positive. Either the return current runs the other way at the sample instant (the capacitors
      discharging), or the reported sum uses the other sign.
  - **The per-phase gains.** The same model has each motor's three currents going round its shunts, as in the sampled
    zero vector, and fits gains the way `#GCAL` does.
    - It reproduces v1.0's motor 2: 0.87-0.89 / 1.11 / 1.01-1.02, against board 1's 0.889 / 1.076 / 1.035.
    - For v1.1 it gives errors of the measured size (10-25 %), but the pattern moves with the grid step: M1a comes out
      0.84 at a 0.15 mm step (board 3: 0.81) and 1.09 at 0.2 mm. The shared path runs through pour necks the model only
      just resolves, so on v1.1 small copper changes swing the gains.
    - The two motors show the same pattern because of the column's order. From the top it runs C2 B2 A2 | A1 B1 C1: both
      A shunts sit in the middle and both C shunts at the ends.
  - **Cross-coupling between the motors** (board 3, 19:00, one motor driven alone with `#ONLY`). This is the root
    cause of both findings above.
    - Measured: motor 1 alone puts 0.42 / 0.43 / 0.41 A, in phase, on motor 2's channels (15.5 % of motor 1's phase
      A). Motor 2 alone puts 7.5 % / 3 % / 3 % on M1 a / b / c.
    - `#GCAL` drives both motors at once, so it measured this coupling. Driven alone, motor 2 is within 4 %.
    - `v1.2_gnddrop.py` now prints this coupling. On a window round the shunts and U20 (`WIN=-46,14,4,78`) it
      converges at 0.15 / 0.125 / 0.1 mm steps. The whole-board runs at 0.2-0.3 mm do not converge; prefer this
      window.

      | coefficient | v1.0 model | v1.1 model | v1.2 model | board 3 |
      |---|---|---|---|---|
      | motor 1 alone → M2 a / b / c | +0.00 / −0.03 / −0.03 | +0.25 / +0.18 / +0.17 | +0.24 / +0.17 / +0.16 | 0.15 / 0.15 / 0.15 |
      | motor 2 alone → M1 a / b / c | +0.09 / +0.05 / +0.05 | +0.10 / +0.02 / +0.01 | +0.09 / +0.02 / +0.01 | 0.075 / 0.03 / 0.03 |
      | motor 1 alone, own a / b / c vs their mean | flat | +18 / −7 / −11 % | +17 / −7 / −10 % | +11 / +2 / −13 % |

    - v1.2's link move leaves this coupling and the fitted gains where v1.1 had them (M1 0.859 / 1.008 / 1.133 against
      0.845 / 1.007 / 1.148 at 0.15 mm). It is not the fix; the proposal below is.

    - So the coupling from motor 1 into motor 2 is new in v1.1, and its size and shape come out of the GND copper
      alone. The model runs a little high, as it would if the outer copper is thicker than the 35 µm it assumes
      (plating).
    - The mechanism: the shunt GND pads sit in one column, motor 2's at the north end and motor 1's at the south, A2 next
      to A1. Motor 1's phase-A current returns south through the column to B1/C1. Motor 2's pads hang off the north
      end, carrying none of it, so they ride at R113's potential, which on v1.1 is lifted against VSSA's tie-in.
    - The copper change (v1.0 → v1.1) that moved VSSA's tie-in is found: three slow signals that v1.1's route review
      put on B.Cu. See "The sense ground: what v1.1 changed, and the options" below.
  - **For v1.2:** the single VSSA tie first proposed here (one point between R143 and R113) does not work in the
    model. Moving those three signals does. Same section below.

### The sense ground: what v1.1 changed, and the options

All figures: `tools/v1.2_gnddrop.py`, `WIN=-46,14,4,78`, 0.15 mm step (0.1 mm agrees).
- *Coupling* is what one motor driven alone puts on the other motor's channels, per amp of its phase A current. Board 3
  measured 0.15 / 0.15 / 0.15 (motor 1 → motor 2) and 0.075 / 0.03 / 0.03 (motor 2 → motor 1).
- *Gains* are the corrections `#GCAL` would fit.
- *Supply return* is how far 1 A from the bulk capacitors moves the shunt pads against VSSA. It sets the common offset
  that grows with speed and load, which no static calibration removes.

**What changed from v1.0 to v1.1.**
- The path: `--flow` maps 1 A from VSSA into the shunt pads.
  - On v1.0 it runs up the board's west side, round U20, on B.Cu and F.Cu, and into the column from the west.
  - On v1.1 almost none takes that way. It goes along the bottom edge and up the east side, which is downstream of
    the shunts for the supply return.
- What cut it: v1.1's route review (change 6) moved three slow signals onto B.Cu across that path.
  - **VAC_CONTROL** (U20 pad 59 to CN10): on v1.0 F.Cu and In2, on v1.1 90 mm of B.Cu. Here it runs down x -33.6
    from y 22 to 42, between C74's pads and past C75's GND pad.
  - **TEMP2** and **DETECTORLED**: from (-33.6, 43.1) north-east to the column, at y 34.5 and 30.4.
- With those three nets' B.Cu runs between U20 and the column taken out of the v1.2 board (`tools/v1.2_whatif.py`),
  the figures go back to v1.0's. That is the upper bound for moving them:

  | | v1.2 now | VAC_CONTROL moved | all three moved | v1.0 |
  |---|---|---|---|---|
  | supply return, mV per A | 8.2-9.9 | 0.04-0.05 | 0.04-0.05 | 0.14-0.16 |
  | VSSA to the shunt pads, mΩ | 14.9 | 9.2 | 8.1 | 11.0 |
  | motor 1 alone → M2 a / b / c | +0.24 / +0.17 / +0.16 | +0.16 / +0.09 / +0.07 | +0.09 / +0.06 / +0.06 | +0.00 / −0.03 / −0.03 |
  | motor 2 alone → M1 a / b / c | +0.09 / +0.02 / +0.01 | +0.17 / +0.09 / +0.09 | +0.06 / +0.03 / +0.02 | +0.09 / +0.05 / +0.05 |
  | gains M1 a / b / c | 0.86 / 1.01 / 1.13 | 0.97 / 0.99 / 1.04 | 1.05 / 0.96 / 0.99 | |
  | gains M2 a / b / c | 0.99 / 1.06 / 0.95 | 0.87 / 1.01 / 1.12 | 0.94 / 1.08 / 0.98 | |

- Ruled out:
  - GHB1_G's v1.1 run under R113 makes no difference.
  - v1.1's other new runs round U20 (SPINDLE_RST_X past VSSA, SWDIO, U9_SYNC) make little or none.
- Stitching does not bridge these runs. A GND via at every free spot west of the column (75 of them) only brings the
  supply return to 5.5-6.5 mV per A, and VSSA to the pads stays at 14.9 mΩ: the F.Cu above the runs is cut up too.
- Their v1.0 routes no longer fit: 19 DRC errors against v1.1's other routes and v1.2's link, and a split 3V3 plane.
  Moving them means new routes.

**A single VSSA tie does not work.**
- The six shunts' GND pads are joined by 0.2-1.3 mΩ of copper, up to a quarter of the 5 mΩ shunt. So whichever one
  point VSSA is tied to sees the other shunts' drops.
- Scan along the column (`--ref`), on the board with the three nets moved:

  | VSSA tied at x -23.06, y | gains M1 | gains M2 | M1 → M2 | M2 → M1 |
  |---|---|---|---|---|
  | 29.8 (C2 / B2) | 1.14 / 0.95 / 0.91 | 0.80 / 1.11 / 1.09 | +0.03 / 0.00 / 0.00 | +0.14 / +0.11 / +0.11 |
  | 34.0 (B2 / A2) | 1.14 / 0.95 / 0.91 | 0.85 / 1.14 / 1.01 | +0.03 / 0.00 / 0.00 | +0.11 / +0.08 / +0.08 |
  | 38.05 (A2 / A1, as proposed) | 1.37 / 0.84 / 0.80 | 1.03 / 1.04 / 0.94 | −0.11 / −0.14 / −0.15 | 0.00 / −0.03 / −0.04 |
  | 42.1 (A1 / B1) | 0.85 / 1.17 / 0.98 | 0.98 / 1.06 / 0.96 | +0.21 / +0.18 / +0.18 | +0.03 / 0.00 / −0.01 |
  | 46.3 (B1 / C1) | 0.82 / 1.11 / 1.08 | 0.97 / 1.06 / 0.97 | +0.24 / +0.21 / +0.20 | +0.03 / 0.00 / 0.00 |
  | U20's own tie-in through the pours | 1.05 / 0.96 / 0.99 | 0.94 / 1.08 / 0.98 | +0.09 / +0.06 / +0.06 | +0.06 / +0.03 / +0.02 |

- Tied inside one motor's group, the other motor's currents in that group's copper show up. The spread-out tie-in
  through the pours averages better than any single point.
- A tie on a net of its own would also put VSSA 8.9 mV per amp of supply return away from U20's VSS pins on today's
  copper. DS12288 allows 50 mV between ground pins (|VSSx − VSS|).

**The options.**
1. **Move VAC_CONTROL, TEMP2 and DETECTORLED off the B.Cu between U20's west side and the shunt column**
   (recommended).
   - New 45/90 routes: on In2, where v1.0 had VAC_CONTROL and DETECTORLED, or on F.Cu. Each is checked with the model
     and with the 3V3 plane pieces; the table above is the upper bound.
   - This removes the speed-dependent common offset outright, and cuts the motor-to-motor coupling about 2.5×.
     `#GCAL` handles the per-phase gains that are left.
2. **VAC_CONTROL only.** One net, about 20 mm of it to move. Removes the common offset just as well, but the coupling
   only shifts: motor 2 → motor 1 doubles.
3. **Later: per-motor references.** This is the only way to remove what is left, the column's own drops.
   - The PGAs would run in the mode that takes the bottom of the gain ladder from a VINM pin. Each motor's VINM would be
     tied to its own shunts' GND (Kelvin), so the GND drop comes through ×1 instead of ×16.
   - It needs pins. OPAMP2's VINM is PA5 (BEAMBREAK) or PC5 (TEMP2); OPAMP5's is PB15 (INLC1, see the PB9 proposal) or
     PA3. It also needs firmware. Not for v1.2 unless wanted.
- In firmware, each motor's common offset can still come out (subtract the three-sample mean) wherever all three
  samples are used.
- Lesson for later reroutes near the sense area: run `v1.2_gnddrop.py`, not only the island check. v1.1's route
  review cut no island, yet it moved VSSA's tie-in.

**Done: option 1** (`tools/v1.2_senseground.py`, chosen 2026-12-08).
- What changed. Each net keeps its route from U20 to the via where it used to drop to B.Cu, near (-33, 43). From
  there it is routed again, 45/90:
  - never on B.Cu between x -38 and -17, y 17 to 46;
  - never through an In2 GND island (In2 elsewhere is the 3V3 plane, which these slow lines may slot);
  - F.Cu in that box only at 3× the cost;
  - 1 mm from the IS* nets, never on In1.
- The routes:
  - **VAC_CONTROL**: In2 north along x -28.9 to a via at (-28.25, 16.44), then B.Cu into its kept run at
    (-27.82, 16.44). It loses 29.8 mm of B.Cu and gains 29.7 mm of In2. Vias 3 → 4.
  - **DETECTORLED**: In2 north along x -28.6 and north-east above the stage GND island, then F.Cu for the last 4 mm
    into its via at (-17.74, 10.46). Its old F.Cu run from that via down to the column (20.5 mm) goes too, with the via
    there. The via at (-33.59, 43.16) is left with In2 on both sides, so it goes. Vias 6 → 5.
  - **TEMP2**: In2 north along x -28.25, then east along y 21.05 above the stage GND island to a via at
    (-16.95, 21.05). From there 3.8 mm of B.Cu, east of the box, runs to RT2 pad 1. Vias 5 → 6.
- The model on the routed board lands on the upper bound or just inside it:

  | | v1.2 before | v1.2 with the fix | v1.0 |
  |---|---|---|---|
  | supply return, mV per A | 8.2-9.9 | −0.01 to +0.02 | 0.14-0.16 |
  | VSSA to the shunt pads, mΩ | 14.9 | 8.0 | 11.0 |
  | motor 1 alone → M2 a / b / c | +0.24 / +0.17 / +0.16 | +0.09 / +0.06 / +0.05 | +0.00 / −0.03 / −0.03 |
  | motor 2 alone → M1 a / b / c | +0.09 / +0.02 / +0.01 | +0.05 / +0.02 / +0.02 | +0.09 / +0.05 / +0.05 |
  | gains M1 a / b / c | 0.86 / 1.01 / 1.13 | 1.05 / 0.96 / 0.99 | |
  | gains M2 a / b / c | 0.99 / 1.06 / 0.95 | 0.94 / 1.08 / 0.99 | |

  The 0.1 mm step gives the same coupling and gains to within 0.003, and 8.7 mΩ from VSSA to the pads.
- Distances to the sense nets:
  - The audit's switching-net table is unchanged.
  - VAC_CONTROL and DETECTORLED are more than 2 mm from every IS* net, on the same or the adjacent layer.
  - TEMP2's new In2 run crosses SC2's B.Cu track. SC2 is a 5 mΩ shunt node, and TEMP2 a slow thermistor line.
  - TEMP2 is still 0.3 mm from ISC1 by U20, where pads 23 and 24 sit side by side. That copper is unchanged.

### Vacuum fan: tach input and a 4-pin connector (`tools/v1.2_fantach_sch.py`, `tools/v1.2_fantach.py`)

The new vacuum fan has a PWM speed input and a tach output for its real speed. v1.2 adds the tach line and the pull
resistors both lines need.

- **CN10**, the fan connector, becomes a Molex Nano-Fit 2×2 vertical header: 105310-1104, LCSC C5271185.
  - It took the place of the JST B3B-XH-2 on that connector's board tab, on the same (bottom) side. The tab was cut for
    the XH-3's 10.3 mm body, so a 4-pin XH (12.4 mm) did not fit on it. (The tab has changed since: "Front tab".) The
    Nano-Fit 2×2 is smaller than the XH-3 (8.95 × 5.94 mm against 10.3 × 6.15) and rated up to 6.5 A per pin (XH: 3 A).
  - Pins: 1 PWM (VAC_CONTROL), 2 VCC (36 V), 3 tach (VAC_TACH), 4 GND. The tach sits diagonally across from VCC, so
    no neighbouring pin carries 36 V to it.
  - Fan plug: housing 105308-1204 (C564337), terminals 105300-1100 (C177226). Old XH-3 fan cables do not fit.
- **VAC_TACH goes to U20 pin 6, PF1.**
  - R179, 10 kΩ to 3V3, is the pull-up the fan's open-collector tach needs.
  - C166, 1 nF to GND, filters it with R179 (10 µs), against PWM edges coupled in the cable and along the board.
  - The timer pins on U20's digital side came first (PB3 is TIM2_CH2), but PD2, PB3, PB5 and PB9 are boxed in by
    R177, SPINDLE_BOOT0, U9_SYNC, INLC2 and DETECTORLED's copper: no room for a track to turn or for a via.
  - PF1 leaves straight west, between PF0 (unused) and NRST. It is far from the sense inputs and on no OPAMP / COMP
    mux.
- **R180, 1 kΩ, pulls VAC_CONTROL to GND.** While the G474 is in reset, in its bootloader or unprogrammed, the fan
  then sees 0 % PWM. Otherwise a fan's own pull-up on its PWM input would run it at full speed during every flash.
  PB6 sources 3.3 mA into R180 when it drives high.
- **Firmware** (not written):
  - Set PF1 as an input with an EXTI1 interrupt, and stamp each edge from TIM2 (32-bit, unused) running free.
  - Speed = 60 / (period × pulses per revolution); most fans give 2 pulses per revolution. No edge for about 0.5 s
    means the fan has stopped.
  - Report it over the link.
  - Read it on v1.2 boards only: on v1.0 and v1.1, PF1 floats.
- **Layout** (`tools/v1.2_fantach.py`, applied to the committed v1.2 board). CN10, R179, C166 and the last stretch of
  both signals have moved again since: "Front tab".
  - CN10 sits on the same tab, side and angle as the XH-3, its courtyard centred on the tab. Pads: 1 (-12.16, -36.72),
    2 (-11.38, -34.34), 3 (-14.53, -35.95), 4 (-13.76, -33.57). VAC_CONTROL reaches pin 1 on B.Cu along the board edge.
  - R179 (-12.74, -30.38), C166 (-14.36, -29.85) and R180 (-10.65, -31.03) are 0402s on the top side beside the tab,
    1.5 mm clear of CN10's through-hole pads. R179's 3V3 pad has its own via into In2's 3V3 plane; C166's and R180's
    GND pads have their own GND vias.
  - The tach runs CN10 pin 3 → R179 → C166 on F.Cu, west of pin 4. R180 taps VAC_CONTROL's B.Cu run with a via at
    (-11.76, -31.63), 0.85 mm from its pad's centre. A first try ran R180 to pin 1 on F.Cu, between pins 2 and 4.
    That left pin 4 one thermal spoke on F.Cu.
  - VAC_TACH from U20 to C166: 99 mm, 4 vias, all 45/90. It leaves pad 6 straight west on F.Cu, then:
    - runs on In2 beside VAC_CONTROL (0.28 mm centre to centre) from (-35.2, 43.2) to (-29.2, 16.6), west of the
      shunt column, and on past VAC_CONTROL's via to (-28.3, 13.7);
    - runs on B.Cu beside VAC_CONTROL's B.Cu run for 12 mm (x -28.1);
    - runs on In2 on its own from (-26.7, 2.8) to the tab. VAC_CONTROL's B.Cu run has no room beside it at two pinch
      points there, and with a higher price on leaving it the route dropped into In2 right under VAC_CONTROL (7 vias).
      VAC_CONTROL's B.Cu crosses this In2 run twice, at (-25.3, 1.7) and (-23.0, -7.7).
  - The first route ran on its own, 3 mm west of VAC_CONTROL on In2. That enclosed a strip of the 3V3 plane, which
    the filler removed: In2's main 3V3 piece went from 4512 to 4255 mm². Beside VAC_CONTROL it is 4456 mm².
  - C16 (VCC decoupling, bottom side) has a B.Cu track from its GND pad into the pour and on to the GND via at
    (-11.50, -28.70). R179's 3V3 via took one of its two thermal spokes.
  - VAC_TACH has no IS* net within 2 mm. It is 1.6 mm from SC2 on In2, where it runs beside VAC_CONTROL; VAC_CONTROL is
    closer.
  - The new parts' fields are set out as on the board's other 0402s: reference on F.Fab, the rest hidden. CN10's are
    hidden, as on the old CN10. Fields added from Python land visible on the silkscreen, unmirrored.

### Edge connectors: 1 mm further in, evenly spaced (`tools/v1.2_connectors.py`)

CN1-CN8, the JST PA headers of the four arms' motors and encoders (bottom side), stuck out past the board edge, each by
a different amount, and the gap between an arm's two connectors differed from arm to arm.

- **New places.** Every connector is square to the edge, and the left side mirrors the right (CN4 and CN8 have moved again
  since, see "Front motors"):

  | | Centre before | Centre now | Rotation now | Pin row, in from the edge |
  |---|---|---|---|---|
  | CN1 / CN2, BL / BR motor | (±26.000, -18.000) | (±25.248, -17.288) | ±124.4 | 2.38 → 3.40 |
  | CN5, BL encoder | (18.808, -25.732) | (17.986, -24.756) | 144.0 | 2.13 → 3.40 |
  | CN7, BR encoder | (-18.738, -25.412) | (-17.986, -24.756) | -144.0 | 2.43 → 3.40 |
  | CN6 / CN3, TL / TR motor | (±32.000, -1.500) | (±30.942, -1.206) | ±105.0 | 2.70 → 3.80 |
  | CN8, TL encoder | (34.494, 8.102) | (33.660, 8.936) | 105.0 | 2.78 → 3.80 |
  | CN4, TR encoder | (-34.394, 8.022) | (-33.660, 8.936) | -105.0 | 2.85 → 3.80 |

  - An arm's motor and encoder connectors are 2.5 mm apart at the pin row (2.56 on the round edge). Before: BL 2.63,
    BR 2.44, TL 1.92, TR 1.82.
  - They stay in pairs, one pair per arm, with 11.2 mm between the pairs (was 11.7). Spacing all four of a side evenly
    would take each motor connector 2.9 mm along the edge, away from its driver's outputs, so the drivers would have to
    be laid out again.
- **The latches face the middle of the board.** In JST's drawing (`datasheets/JST_PA.pdf`) the pins are 3.15 mm from the
  latch face and 2.15 mm from the tall wall. With pin 1 where our pads have it, the tall wall looks outwards; the
  footprints that LCSC gives for these parts (C158050, C265078) agree. No board was at hand to look at. (These notes said
  the opposite until the front-tab change.) The footprint's outline and the 2-pin 3D model are drawn 2.65 mm each way,
  and KiCad's 3D view shows the headers turned by 180°.
  - Towards the edge: the headers were 0.07 to 0.72 mm inside it, except one corner each of CN5 and CN7 on the round edge
    (0.27 and 0.14 mm outside). Now 1.10 to 1.66 mm inside, those two corners 0.86. The plugs reach 0.2 mm further out
    than the headers (2.35 mm from the pins on that side).
  - Towards the middle: the plug's latch (3.45 mm from the pins) is now 0.65 mm from the dust shoot's tube at CN1, CN2,
    CN5 and CN7, and 0.52 mm at CN3 and CN6 (1.56 to 1.85 before; CN4 and CN8 have about 3 mm). A finger does not fit in
    there: with the board mounted, those plugs need a thin tool on the latch.
- **What made room:**
  - **U5, U2 and U3, pin 7 (GND).** Its via sat where the motor connector's pads go now. The three vias and their stubs
    are gone; pin 7 is tied straight to the exposed pad beside it, which has eight vias. U4's via stays.
  - **U2 and U3** move in, by 0.4 and 0.3 mm. The connectors are soldered from the top, right beside the drivers. Pin 7
    is now 0.44 mm (U2) and 0.41 mm (U3) from the motor connector's pads; those are 0.40 mm from each other.
    Without the move it was 0.05 and 0.2 mm.
  - **C162**, U4's VM capacitor on the bottom side, was where CN6 goes now. It moves to (27.845, 1.339), rotation -75,
    along CN6's inner side. Its pads stay outside the r27 contact circle (27.16 at the closest). Its body is 0.1 mm from
    CN6's, seen from below: check that against a real header, whose base is stepped on that side.
  - **Vias:** SCL0's moves to (-13.50, -21.35), U3's 3V3 via to (-23.90, -2.65), BL IN2's to (28.30, 3.10) and
    BEAMBREAK's to (-35.525, 13.20).
  - **Tracks:** VAC_CONTROL (B.Cu) and VAC_TACH (In2) shift by up to 0.5 mm where they pass CN7, U2 and U3. SCL0-3 and
    SDA0-3 end at the new pads. All 45/90, except PHA2's two B.Cu runs, which were any-angle before: their bend moves
    from (-24.30, 0.60) to (-23.90, 0.60).
  - **Pours:** BR and TR OUT1 / OUT2 are redrawn round the new pads, each in one piece and 10 to 19 % larger.
- The connectors' reference labels stay where they were, just outside the board outline, so they still don't print.

### Front tab: the XT60 and the fan connector side by side (`tools/v1.2_front_tab.py`)

The next change, "Front motors", replaces this arrangement. What is said about the plugs still holds.

U1 (the XT60) and CN10 (the vacuum fan) each had a board tab of their own, turned by 12° and 18°, with 6.6 mm between the
two bodies. Now they stand side by side on one tab, square to the board, as close as their plugs allow.

- **The fan's plug sets the distance, not its header.** The part of the plug (Molex 105308-1204) that stays outside the
  header is 7.7 mm wide, where the header is 5.94: ears for the terminal retainer stick out by about 0.9 mm on each side.
  The width is from sellers' data, the ears are measured from Molex's front view in PS-105300-100. At 12.1 mm between the
  two centres, the ears pass the XT60 with 0.5 mm to spare. The bodies on the board are 1.13 mm apart.
- **Places** (both on the bottom side, both front faces at y -43.28):

  | | Before | Now |
  |---|---|---|
  | U1 | (8.525, -38.295), -12° | (3.600, -39.230), 0° |
  | CN10 (pin 1) | (-12.155, -36.721), -162° | (-7.250, -39.040), 90° |
  | R179 | (-12.744, -30.378), 0° | (-12.744, -30.228), 0° |
  | C166 | (-14.361, -29.853), 90° | (-11.754, -33.000), 0° |

  - U1's pads: GND (0.00, -39.23), VIN_RAW (7.20, -39.23). GND is on the chamfered side, as the silkscreen shows. KiCad's
    3D view shows the XT60 turned by 180°.
  - CN10's pads: 1 PWM (-7.25, -39.04), 2 VCC (-9.75, -39.04), 3 tach (-7.25, -41.54), 4 GND (-9.75, -41.54).
  - CN10's narrow side faces the XT60 and its latch the middle of the board, 8 mm from the dust shoot. On its old tab the
    latch faced the XT60.
- **Outline.** The two tabs become one: 26.4 × 14 mm, 2 mm corners, from the round front edge (r 34) out to y -43.0. It is
  taken from the CAD model (Maslow_Mini, "Unified Control Board 36V") and matches it to 0.02 mm. The rest of the outline is
  unchanged, point for point. D3's body no longer hangs over the gap between the tabs.
  - The hole at (0, -23.50) stays, for the front bolt. The CAD's board does not have it.
- **What followed:**
  - **VIN_RAW**, the pour from the XT60 to Q1's source (and its rule area ISL_06), is redrawn: 3.4 mm wide at the
    narrowest. The two pads are 3.0 mm apart, 0.3 before, which adds about 0.3 mΩ.
  - **VAC_CONTROL** runs on B.Cu from R180's via to pin 1. **VAC_TACH** runs on F.Cu along the tab's edge, over
    R179's and C166's pads, and between CN10's two rows of pins to pin 3. All 45/90.
  - **C166** and its GND via stood on the old fan tab, where the board now ends. They move onto the tach's new run. R179
    moves in by 0.15 mm, to stay 0.5 mm from the edge.
- **Room around them**, in the CAD's full machine: XT60 to C18 1.9 mm (0.2 before); XT60 to the fan housing 4.8 mm; the
  fan's plug to the fan housing 4.4 mm and to the nearest arm connector 5.2 mm. Both are inside the machine: no opening in
  the case belongs to them.

### Front motors: room to swing (`tools/v1.2_motor_room_sch.py`, `tools/v1.2_motor_room.py`)

The two front arms' motors turn round the spindle right beside the board, and the board's edge stopped them. The
outline now follows their path.

- **The swing**, as the motor's angle from straight ahead, measured in the CAD's full machine:

  | | Before | Now |
  |---|---|---|
  | Front left (+x side here: BL, CN1) | 34.1° to 85.0°, 51° in all | 31.0° to 111.1°, 80° in all |
  | Front right (-x side: BR, CN2) | 31.7° to 93.1°, 61° in all | 31.1° to 110.0°, 79° in all |

  - In front, both now stop at the vacuum fan's shroud, not at the board. At the back they stop at the end of the
    pocket. On the right the model's square C74 is touched first; the real part has a chamfer there and clears by
    about 1 mm.
  - Wires and cables are not counted. The motors' own two wires come up through the same pocket. They flex out of the
    way, so the board has no cut-out for them (the user's decision, 2026-12-23). The front arms' encoder cables need
    slack: their plugs on the arms travel about 40 mm round the spindle.
- **Outline.** On each side a pocket with round ends, along the circle that the motor's axis runs on (r 49.6), from
  30.5° to 110°. It is 31.2 mm wide: the motor (r 14.5) with 1.1 mm of air. Between the pockets the board is round, r
  34. The front tab is 19.4 mm wide (26.4 before) and reaches y -45.1. The round back edge is the same, point for
  point. The numbers are the CAD model's ("Motor Swing Path" in its PCB molecule); the two outlines agree within 0.04
  mm.
- **USB1 is an upright socket** (G-Switch GT-USB-7051A, LCSC C2843970, 10.5 mm tall), at (30.200, 28.000), 90°. The
  side-entry one needed the edge where the front left motor now swings. Same 16 pins, same nets.
  - The plug goes in from above. There are about 19 mm between the board and the dust collector, so that has to come
    off first.
  - The footprint is KiCad's, checked against the maker's drawing. KiCad has no 3D model for it; ours is a plain one.
  - R13 (33.950, 28.600), C24 (40.300, 33.300) and C25 (36.650, 33.100) moved with it, and R8 to the bottom side,
    (27.600, 29.200).
- **Front tab.** The XT60 and the fan connector stand behind each other. CN10's latch faces the middle of the board,
  and the fan's plug has about 2.5 mm to the XT60 (0.5 before).

  | | Before | Now |
  |---|---|---|
  | U1 (bottom) | (3.600, -39.230), 0° | (0.000, -41.300), 0° |
  | CN10 (bottom, pin 1) | (-7.250, -39.040), 90° | (-8.300, -32.150), 180° |
  | Q1 | (6.500, -31.600), 180° | (6.950, -31.600), -90° |
  | D3 | (-3.500, -31.500), 180° | (-1.900, -33.400), 180° |
  | C16 (bottom) | (-11.399, -30.063), 3° | (1.400, -33.200), -90° |
  | C166 | (-11.754, -33.000), 0° | (-10.500, -34.500), 90° |
  | R180 | (-10.647, -31.027), 0° | (-8.300, -34.500), 90° |

- **Other parts that gave way.** CN4 and CN8 follow the new edge, on the same 30.6 mm circle as the front connectors.
  FID1, FID2 and FID5 have new places too.

  | | Before | Now |
  |---|---|---|
  | CN4 / CN8 (bottom) | (∓33.660, 8.936), ∓105.0° | (∓29.069, 9.557), ∓71.8° |
  | C60 | (-34.970, 19.390), 0° | (-28.200, -9.200), -90°, between U2 and U3 |
  | C10 | (-27.075, 20.430), -90° | (-25.000, 21.000), -90° |
  | C74 (bottom) | (-34.250, 28.500), 0° | (-29.200, 29.900), -90° |
  | SW1 (bottom) | (41.908, 31.859), 105° | (43.073, 36.206), 105° |
  | LED4 / R175 | (-38.600 / -36.000, 31.600) | (-38.600 / -36.000, 32.300) |

- **Copper.** 36 nets changed. The signals round the two pockets were routed again at 45/90 (`tools/octoroute.py`),
  and PHA2, PHB1 and PHC1 follow the new edge. A VCC pour with nine vias that no part used, with its rule area ISL_07,
  made way for CN4.
- **What it costs.** The VCC plane is 12.8 mm wide between each pocket and the dust slot (21.6 before). It carries
  about 5 A a side there: 1.2 mΩ, and by estimate at most 10-12 °C of warming. The board is 412 mm² smaller (7371).
- **The board file's title block** said Rev 1.1. It says 1.2 now, like the schematic's, so the silkscreen reads v1.2.
- **More room in front** would need the fan to move. 2.5 mm further out gives 28°; beyond that the XT60, 16 mm wide,
  is in the way too. At 17° the two motors would touch each other. It takes another fan housing, so it was left alone.

### C1: out of the back left motor's way (`tools/v1.2_c1_move.py`)

C1 (22 µF on VCC, 7.7 mm tall) stood under the board at (13.800, 46.800), right over the middle of the back left
motor's end. As that motor turned, it sometimes hit C1 (the user, 2026-12-23). The CAD has 2.3 mm between C1 and the
motor's shaft boss, but it does not model the solder tabs and wires beside the boss.

- **C1 is now at the rear edge**, (-11.700, 70.400), 180°, on the same side, between C164 and C32. The motors sweep r
  35.1 to 64.1; C1's nearest corner is at r 67.6. Its keep-out block in the CAD ends at r 76.6, inside the dust
  collector's wall (r 77.0).
- It is a bulk capacitor on the VCC plane, not tied to one chip, so the place does not matter electrically. VCC faces
  the buck converter; GND faces C164 and the analog supply.
- No track moved. C1 has two vias to the VCC plane and one GND via, at y 69.200; the VCC via in its old pad is gone.
  C164's label moved to the other end of its part, (-17.800, 72.350): C1's GND pad is where it stood.
- **The other tall parts on this side** are the 10.5 mm cans, which hang 2.8 mm lower than C1 did:
  - C28 begins at r 64.1, just outside the motors' circle.
  - C74 and C75 are inside it, but over the back right motor, whose end is 12.5 mm below them. The back left motor's
    boss would reach C75 about 25° past straight back, its tabs a little earlier.

### Spindle motor connectors: Amass MR30 (`tools/v1.2_mr30_sch.py`, `tools/v1.2_mr30.py`)

CN9 and CN11 were JST B3B-XH-2: 3 A per contact, the weakest part of the spindle drive (it reaches its rating at 4.2 A of
motor current; the drive allows 8 A), and so wide that the dust riser needed pockets for their plugs. The user asked for a
connector that carries more and fits the riser without pockets (2026-12-23).

- **Part.** Amass MR30PB-M, upright, 3 pins at 3.5 mm, 15 A (LCSC C30170185). The motor's plug is MR30-FB (C99875).
- **Pins 1, 2, 3 are phases A, B, C on both connectors, as before.** All motors get the same plug, wired alike.
- **Places**, both on the bottom side, 21.15 mm from the spindle motors' axis:

  | | centre | rotation | pin 1 | pin 2 | pin 3 | moved |
  |---|---|---|---|---|---|---|
  | CN9 (motor 1) | (-21.053, -2.027) | -95.5° | (-20.72, -5.51) | (-21.05, -2.03) | (-21.39, 1.46) | 7.8 mm |
  | CN11 (motor 2) | (-16.226, -13.567) | 50.1° | (-18.47, -10.88) | (-16.23, -13.57) | (-13.98, -16.25) | 8.4 mm |

- **They stand between the upper motor (r 18.0) and the riser's wall (r 25).** The collar is 5.3 mm wide, so it has 0.5 mm
  to the motor. SOLDER THEM ON STRAIGHT: 1° of lean towards the motor uses 0.33 mm of it. The two collars are 0.9 mm
  apart. They could not stay where they were, because the riser's third screw column stands there.
- **CN9 is turned end for end**, or motor 1's three tracks would have to cross. Round the ring the pins now run 3-2-1
  (CN11), 1-2-3 (CN9). So, with all plugs wired alike, the three wires of one motor cross on their way up.
- **Hole size: 1.8 mm in 2.5 mm pads, as the maker asks** (checked 2026-12-24; it was an estimate until then).
  - The datasheet LCSC links for C30170185 (Amass MR30APB, 2021V1) draws three 1.80 +0.20/-0.00 mm holes, 3.50 ± 0.05 mm
    apart. The legs measure 1.6 mm in the catalogue's drawing.
  - EasyEDA's footprint for C30170185 (CONN-TH_MR30PB-M30.A.G.Y, by LCSC) has the same holes, pads and pitch, and pin 1
    at the same end.
  - JLCPCB's plated holes may come out 0.08 mm smaller or 0.13 mm larger than drawn. The smallest, 1.72 mm, still leaves
    the legs 0.12 mm.
- **Pin 1.** The part looks the same turned round, but for the narrow neck of its socket between pins 1 and 2. The
  silkscreen shows that neck under the part and a dot beside pin 1.
- **It holds by friction only.** There is no latch.
- **What gave way:**
  - The ends of the six motor tracks. PHB1 goes down to the bottom side through four vias at (-21.9, 6.4) and runs below
    PHA1 (x -18.4). PHA1 is 15 mm longer, PHB1 and PHA2 10 mm.
  - U2 moves 0.10 mm out, to (-20.324, -16.388). It stands between CN2 and CN11, whose pins are soldered from its side.
    The copper gap is 0.35 mm to CN2 (0.44 before) and 0.34 to CN11.
  - C56 (22 µF on 3V3) to (-8.500, -13.600), 0°, with its own GND via at (-6.20, -13.60). It must stay clear of the two
    M3 screws that hold the board to the upper spindle motor. Their ø6 heads are on this side, at (-9.14, -8.53) and
    (11.95, -3.66) in the CAD, and can stand up to 15° either way of (∓10.85, -6.26) in their slots. DRC does not know
    them. C56 keeps 1.07 mm to the head all along its slot. The nearest pad is R58's, 0.15 mm, as on the older boards.
  - TR IN1, TR IN2, BR IN2 and the current limits' IPROPI lines of U2 and U3, routed again by `tools/octoroute.py`
    (`tools/v1.2_mr30_routes.json`); BR IN1, VAC_CONTROL, VAC_TACH and U3's 3V3 via by hand.
  - PHA2's new lane cut C10's ground off. Two GND vias at (-26.85, 21.10) and (-26.85, 18.50) join it again.
  - The silkscreen labels TR and BR, to (-22.3, -8.2) and (-22.4, -11.4).
- **Plugs.** Motors with an XH plug need an MR30-FB soldered on.
- **The riser** needs no pockets for this board. Boards with the XH connectors (v1.0, v1.1) still need the riser with them.

### C49: out of the dust channel (`tools/v1.2_c49.py`)

Applied on 2026-12-24, after the MR30s.

- **Why.** Dust and air run along the board's top side between the two silkscreen lines (x -18.04 and 18.29), from the
  curved slot to the rear edge. No top-side part may stand there. The link change had put C49 (100 nF, 0603) back at
  (-14.30, 56.40), in the middle of it.
- **Where.** Bottom side, (-25.65, 56.50), 0°: under U20's pins 44-46, 1.7 mm from pin 48, the 3V3 pin it sat nearest to
  on v1.0 and v1.1. It shares the two vias of C143 (pin 48's own 100 nF, on the top side), over 0.3 mm tracks on B.Cu.
  Its two own vias and their tracks are gone.
- **Room below.** It is 0.8 mm tall. The arm motors pass about 10 mm below the board there.
- **Left in the channel** on the top side: only FID3, a bare copper fiducial.
- **Compared with the board before it:** every pad on its old net, no other part moved, no new DRC warning. The noise
  audit gives the same result.

### Current sense: 10 mΩ shunts (values only)

Applied on 2026-12-24, after C49. Twelve resistors have new values, on the same footprints in the same places. No copper
changed.

| | up to v1.1 | v1.2 |
|---|---|---|
| Shunts R113-R115, R143-R145 (1206, 1 W) | 5 mΩ, STE1206M1W0R005FS (C201272) | 10 mΩ, STE1206M1W0R010F (C201276) |
| Bias to 3V3A, R119-R121, R149-R151 (0402) | 31.6 kΩ, 0402WGF3162TCE (C11463) | 15 kΩ, 0402WGF1502TCE (C25756) |
| PGA gain (set by the firmware) | 16 | 8 |
| At U20's pin | 0.101 V + 4.85 mV/A | 0.206 V + 9.38 mV/A |
| At the ADC | 1.620 V + 77.5 mV/A | 1.650 V + 75.0 mV/A |
| Range | -20.9 to +21.7 A | ±22.0 A |
| Resolution | 10.4 mA per count | 10.7 mA per count |

- **Why.** Most of the error in the current readings is voltage added between the shunts and U20: the drop in the ground
  copper, and switching edges that couple into the sense inputs. Twice the resistance gives twice the signal, so the
  same voltage reads as half the current.
- **Why the gain and the bias too.** At gain 16 the range would halve, to about ±10.5 A. At gain 8 the old 31.6 kΩ would
  put the zero at 0.81 V, and negative currents would clip at -10.4 A. 15 kΩ puts it back in the middle.
- **What stays.** The ADC sees almost the same signal per amp, so its own noise counts for as much as before.
- **Speed.** The input filter stays about the same (94 ns, was 97). The PGA is twice as fast at gain 8 (typically 1.6 MHz,
  was 0.8), which helps when the low side is on only briefly. It also lets more fast noise through: at 1 MHz the error
  drops to about 0.7 of what it was, not to half. 220 pF instead of 100 pF in C106-C108 and C126-C128 would make it half
  there too. Not changed yet.
- **Heat.** 0.16 W per shunt while running at the firmware's 8 A limit (was 0.08 W), 0.64 W if a low side stayed on at 8 A.
  The part takes 1 W up to 70 °C.
- **Fit.** The maker's datasheet gives both values the same body, terminals and pads.
- **The firmware has to match**, see the next section. If it does not, the motors stay off.

### Schematic: redrawn as nine pages

Done on 2026-12-24, after the shunts. The circuit is the same, only the drawing is new. The old schematic was hard to
read for anyone but us: the main sheet ran out of its frame, and the spindle sheet had no wires, only net names on the
pins.

| Page | File | What is on it |
|---|---|---|
| 1 | `Unified Control Board.kicad_sch` | Overview: block diagram, supplies, connectors, how to read the pages, standoffs |
| 2 | `power-supply.kicad_sch` | 36 V input with soft start, bus capacitors, 3.3 V and 12 V supplies |
| 3 | `main-controller.kicad_sch` | ESP32-S3, USB-C, SD memory, board version, status LEDs |
| 4 | `belt-motor-drivers.kicad_sch` | The four DRV8251A |
| 5 | `belt-encoders.kicad_sch` | I2C switch and the four encoder connectors |
| 6 | `spindle-controller.kicad_sch` | STM32G474: signals, supply, debug port |
| 7, 8 | `spindle-motor-1.kicad_sch`, `spindle-motor-2.kicad_sch` | Gate driver, six MOSFETs, shunts and sense filters, MR30 |
| 9 | `sensors-and-fan.kicad_sch` | Beam sensor, MOSFET temperatures, bus voltage, vacuum fan |

`docs/schematic.pdf` is the printed version. After a change to the schematic, make it again:

```bash
kicad-cli sch export pdf --no-background-color -o docs/schematic.pdf "Unified Control Board.kicad_sch"
```

**The same circuit.** `tools/compare_netlists.py` compares the old and the new schematic: 242 parts, 192 nets, 764 pins.
Every net joins the same pins. Footprints, part numbers, fields, flags and symbol ids are the same. What it lists:
- **89 values are written differently.** Resistors from 1k up have no Ω any more (10k), below that they do (15Ω, 10mΩ).
  Capacitors show their rated voltage (100nF/50V), taken from the data of their LCSC parts. LED1 and LED2 show their
  colour, their part numbers are in the fields as before.
- **30 nets have another name.** `/YLED` is now `YLED`, `Net-(LED1-Pad1)` is `Net-(LED1-A)`, `Net-(LED2-+)` is
  `Net-(LED2-A)`, and KiCad names 27 unconnected pins by their new symbols. No rule uses any of them. Of the scripts, only
  `v1.2_link.py` and `v1.2_fantach.py` do, and those run on older boards only.

**The board file** got the new links to the schematic, values, pin names and net names. Nothing else: tracks, vias, pads
and pours are the same, and so is what the Gerber files draw. In `jlcpcb/` only the BOM's comment column changed.

**For the next change to the schematic:**
- Symbols come from the project library `UCB.kicad_sym`, drawn by function. U20 has two units, U21 and U22 have four
  each.
- Red flags (global labels) go to other pages, and KiCad prints the page number behind them. Grey flags (local labels)
  only name a net on its page. Thick wires carry more than about 1 A.
- `maslow.kicad_wks` is the drawing sheet with the logo and the title block.
- KiCad draws filled shapes in no fixed order, so none of them may lie on top of another one.
- The scripts in `tools/` that edited the schematic (`v1.1_schematic.py`, `v1.2_schematic.py` and the `v1.2_*_sch.py`
  ones) worked on the old two sheets. They don't run on these pages. The old sheets are in commit 14f87c23e.

### Firmware for the v1.2 and v1.3 pinout (not written yet)

- **G474** (`spindle-g474/`; lines as on Maslow-Main at 0b80e1723):
  - `main.cpp:27`: `HardwareSerial Link(PA_3_ALT1, PA_2_ALT1)` (USART2) becomes `HardwareSerial Link(PA_10, PA_9)`
    (USART1).
  - The register-level users change from USART2 to USART1 too: the polled fault writes (`fault.cpp` lines 17, 20 and
    50) and the ISR's UART error sampling (`foc.cpp:821`). Branch `ucb-v1.1-bringup` has two more, in its paced
    transmission: `linktx.h` lines 27-28 and `main.cpp` around lines 69-78.
  - Comments and checks follow: `board.h:20-21`, `link.h:2`, `hw.cpp:228`, the simulator's `USART2`
    (`test/sim/Arduino.h:30`), and `tools/check_pins.py:27` (pads 43/44 instead of 14/17).
  - The current sense (table above; lines as on Maslow-Main at b2b2a4e3e):
    - `board.h` lines 38-40 and 50: `SHUNT_OHMS` 0.010, `SENSE_DIVIDER` 15/16, `PGA_GAIN` 8, `VINP_ZERO_V` `ADC_VREF`/16;
    - `hw.cpp:231`: `OPAMP_PGA_GAIN_8_OR_MINUS_7`;
    - the nominal zero, 2048 counts instead of 2010: `foc.cpp:934` and `:963`, and the text at `main.cpp:589-593`;
    - `tools/check_pins.py:59-65`: 10mΩ and 15k.

    With constants that do not match the board, the zero at boot is far outside the ±310 counts that `foc.cpp:963` allows
    (near 4095 counts with today's constants on a v1.2 board, 1005 with v1.2's on an older one), and the motors stay off.
- **One image for v1.0 to v1.3.** Make the link's USART and the sense constants variables chosen at boot, and never
  drive the TX pin of the other pair: PA2 on a v1.2 or v1.3 board would put TX edges beside ISA1 again. Three ways to tell the
  boards apart:
  - **The sense bias** (no part; the simplest, possible since the 10 mΩ shunts). With the gate drivers off, each sense
    input rests at 3V3A/32.6 up to v1.1 and at 3V3A/16 from v1.2 on: 126 or 256 ADC counts, read without the PGA. 3V3A is the
    ADC's reference too, so the supply's exact voltage does not matter. Read it before the link's UART starts. The answer
    picks both the link's pins and the sense constants.
  - **Listen first** (no part). Set DBDIS, then put PA3 and PA10 in input mode with pull-downs. The XY board's TX idles
    high once its UART is up, so the pin that reads high is the link. If neither does yet, enable both USARTs as
    receive-only and take the one where the first byte arrives. Hold the reset-reason line in the queue until then.
  - **A strap** (one resistor). For example PD2 (pin 55, unconnected on v1.0/v1.1) to 3V3 through 10 kΩ on v1.2, read
    with the internal pull-down. It also gives the board-revision code that v1.1's to-do list asked for (the trip
    limits).
- **XY board** (`firmware/FluidNC/src/Spindles/`): no functional change.
  - The ESP32-S3 side (IO15/IO16) is the same.
  - The flasher sends 0x7F and the G474 bootloader answers on whichever of USART1/USART2 heard it.
  - Only text names the old pins: `SpindleBoard.cpp:111`'s "G474 RX PA3 ... TX PA2" warning, and `G474Flasher.h:8`'s
    comment ("USART2").
- The paced transmission (not on Maslow-Main) can stay; it still keeps TX edges away from samples on older boards. On
  v1.2 it could go, for the 13 % of throughput it costs.

### Checks (as of this commit)

- **ERC:** nothing, with every rule switched on. The old two sheets had 46 errors and 276 warnings, from the pin types of
  the imported symbols, library links and missing power flags.
- **Old and new schematic** (`tools/compare_netlists.py`): no differences.
- **DRC** with schematic parity: 0 errors, 0 unconnected items, parity clean. 171 warnings, compared item by item:
  - v1.1's 192, less the old CN10's six, the eleven that the connector move took away (six connector outlines on the
    board edge, four short TR OUT1 tracks, C162's library mismatch), and three silkscreen lines at the old tabs' edges
    (two of CN10's, one of D3's): 172.
  - The front motors' change took ten away and added twelve: four silkscreen outlines cut by the new edge (CN3's, CN6's,
    two of C74's), R8's and R13's library mismatches, four 0.3 mm USB5V straps between USB1's pads, and Q1's outline
    over D3's pad (twice).
  - C1's move changed none.
  - The MR30s took two away: the old CN9's and CN11's unmirrored texts.
  - C49's move took one away: its text, which was mirrored on the top side.
  - The new shunt values changed none, and neither did the new schematic.
- **GND:** `tools/repair.py --list` finds no cut-off GND island.
- **3V3 plane (In2):** 7 pieces (v1.1: 6). The new one is 1.1 mm² at CN4's 3V3 pin, which joins it to the main part. The
  main part is 3828 mm² (v1.1: 4588):
  - the old link's In2 runs are gone (+18 mm²);
  - the three sense-ground reroutes slot it (−95 mm²);
  - VAC_TACH, CN10's new pads and R180's via take 55 mm², the front tab's outline 2;
  - the front motors' pockets and the signals routed round them take 587 mm²;
  - C1's new vias take 2 mm²;
  - the MR30s' holes and the signals moved round them take 39 mm²;
  - C49's old GND via gives back 1 mm².

  C44's 3V3 via lands in it, and C143's, which C49 shares. In2's two GND islands: 622 and 109 mm², as before (the stage island +0.8 mm²,
  where DETECTORLED's via by the column was).
- **Vias:** 583 → 592 → 578 → 580 → 588 → 586. Up to the front tab:
  - GND 131 → 133: C49's new GND via, the two stitching vias, and C166's and R180's, less the three at pin 7 of U5, U2
    and U3. C44 uses v1.1's GND via.
  - VAC_CONTROL 3 → 5 (R180's tap), DETECTORLED 6 → 5, TEMP2 5 → 6, VAC_TACH 0 → 4.
  - 3V3 48 → 49 (R179's). BoardCOM1 7 → 7, BoardCOM2 4 → 4, INLA1 2 → 2 (C44's and C49's two old 3V3 vias out, two
    new in).

  The front motors' change: VCC 71 → 65 (the pour by CN4), BL IN2 7 → 3, GND 133 → 134, the other signals five fewer.
  C1's move: VCC 65 → 66, GND 134 → 135. The MR30s: PHB1 6 → 10, GND 135 → 138, BR IN2 2 → 3.
  C49's move: GND 138 → 137, 3V3 49 → 48.
- **Sense ground** (`v1.2_gnddrop.py`, `WIN=-46,14,4,78`, 0.15 mm), v1.1 → v1.2 (only the front motors' change moved the
  figures since the sense-ground fix, by a few hundredths; C1's move, by 0.003 and 0.06 mΩ at most; the MR30s, only
  the first figure, −0.13 → −0.10; C49's move, none):
  - 1 A of supply return moves the shunt pads 11.2-13.0 → −0.10 to −0.03 mV against VSSA.
  - VSSA to the shunt pads: 18.9 → 7.3 mΩ.
  - Motor 1 → motor 2 coupling +0.25 / +0.18 / +0.17 → +0.08 / +0.04 / +0.04.
  - Motor 2 → motor 1 coupling +0.10 / +0.02 / +0.01 → +0.06 / +0.03 / +0.02.
  - Fitted gains M1 0.85 / 1.01 / 1.15 → 1.07 / 0.96 / 0.98, M2 0.99 / 1.06 / 0.95 → 0.93 / 1.08 / 0.99.
  - All that is with 5 mΩ shunts. With 10 mΩ the first two lines stay, and the errors in amps halve: motor 1 → motor 2
    +0.04 / +0.02 / +0.02, motor 2 → motor 1 +0.03 / +0.01 / +0.01, gains M1 1.04 / 0.98 / 0.99, M2 0.96 / 1.04 / 1.00.

### What was open when v1.3 replaced it

The look over the four-layer layout in KiCad fell away with that layout. The audit's two proposals (INLC1 to PB9, INLA1's
route) were not taken up: v1.3 kept the circuit and drew INLA1 again with all other signals. Everything else moved to
"Still to do for v1.3".

## v1.3 (current)

A new layout of v1.2 on six layers, for less noise in the current readings. The circuit is v1.2's (`tools/compare_netlists.py`: no
differences), and so are the parts list, the outline and all holes, so the firmware notes above apply unchanged. While it was drawn it was
called "v1.2 on six layers" (branch `36V-board-6-layer`, silkscreen `v1.2-6L`). It became v1.3 on 25 December 2026.

- **Layers:** solid ground on 2 and 5 without a single track, 36 V and 3.3 V on 4, slower signals on 3. Every
  current-sense line has solid ground next to it all the way.
- **Capacitors:** each of the 87 was checked against the pin it serves. 51 moved (C162 only turned round), with 34
  small resistors. C54 now serves the SD card chip and C56 the ESP32. Their schematic notes say so.
- **Tracks:** all signals routed again, 45° and 90° only.
- **Motor phases:** the 1.4 mm tracks sit in pours now, about 40 % less resistance. `tools/six-layer/pour6.py` makes them
  after routing.
- **Rules:** `.kicad_dru` lets only the spindle phases have thin taps and warns below 1.4 mm on motor nets. The rule for
  the MP6541A, which is not on this board, is gone.
- **Vias:** 755, many of them in pads. They must be filled and capped, which JLCPCB includes with six layers.
- **After the third review (25 December):** C26, the ESP32's enable capacitor, moved 2.4 mm away from the soldered
  standoff H2: its pad stood 1.0 mm from the standoff's solder ring and pointed at it, and is 3.6 mm away now. On layer 4
  the 36 V and the 3.3 V areas keep 0.5 mm apart instead of 0.25 mm (a rule in `.kicad_dru`, read when the areas are
  filled). A check of every part against the housing in the CAD followed: C7 went back to its v1.2 place (turned by
  90°), because nearer to the fan connector it stood 0.5 mm from the dust collector's bolt post.
- **C27 moved 1.5 mm (25 December, the user's wish).** In the CAD its can and that bolt post took up the same 0.6 mm, as on
  every version before. It stands at (10.6, -20.7) now, 0.96 mm from the post and 0.95 mm from the ring of the printed inner
  wall. Its vias and C5's ground via moved with it. Nothing else changed.
- **Gold decoration (25 December, the user's wish), in the style of old Singer sewing machines.** Scrolls, border lines and
  "MASLOW" on both sides. They are openings in the coating over ground copper that is there anyway, so the board has to be
  **black with an ENIG finish**: the gold is the ENIG. No copper, part, hole or printed text changed.
  - In KiCad it is one locked group per side, "Gold decoration, top side" (243 pieces) and "Gold decoration, underside"
    (251), on F.Mask and B.Mask.
  - Distances: 0.3 mm to any other copper, 0.5 mm to open pads, 1 mm to 36 V and motor pads, 1.5 mm to hand-soldered pads.
    Nothing in the antenna's keep-out, nor where the motor and the dust riser sit on the underside.
  - After any change on the outer layers run `tools/v1.3_gold_check.py`, and delete or redraw the pieces in the way.
  - 488 mm² on top and 573 mm² on the underside, 29.8 % of the board with the pads. JLCPCB charges extra above 30 %.
  - The middle of the top side is the floor of the dust channel: expect the gold to wear there.

The comparison with the four-layer board, the table of all capacitors, what did not get better, and what is still
unproven: [`docs/six-layer-board.md`](docs/six-layer-board.md). How it was made: `tools/six-layer/README.md`.

### Still to do for v1.3

Ordered at JLCPCB on 25 December 2026: 5 boards, 3 of them assembled. `jlcpcb/` holds exactly the files that were sent, and
`jlcpcb/ORDER_NOTES.txt` the settings and remarks. Checked before that, the same day:

- The user looked the layout over in KiCad, and the parts were checked against the housing in the CAD
  (`docs/six-layer-board.md`, "The check against the housing in the CAD").
- JLCPCB had all 71 lines of the parts list for three boards, U7, the SD memory (C2830323), included.
- In its preview CN9 and CN11 stand on their outlines, turned as printed, with the pins on their pads. The order asks to
  solder both upright.

If the board changes, run `gen_jlcpcb.py` again and repeat the last two.

The next order must also keep JLCPCB's break-away tabs off the wide curved edge, where their bumps let air leak past the
inner wall. The remark, the picture to send and the rest are in `jlcpcb/ORDER_NOTES.txt`, "NEXT ORDER".

**Before using a board**

1. Firmware: the USART1 move, the sense constants and the board detection ("Firmware for the v1.2 and v1.3 pinout"), and
   the fan tach on PF1 (EXTI1 + TIM2, "Vacuum fan").
2. A fan cable with the Nano-Fit plug (housing 105308-1204, terminals 105300-1100). The vacuum's yellow wire is its
   speed output (the user, 2026-12-23), so it goes to pin 3. From the fan's datasheet, check:
   - the tach's pulses per revolution;
   - that its PWM input reads 3.3 V as high;
   - what voltage the fan pulls each line up to inside. Compare it with PB6's and PF1's pin types in the G474 datasheet.
3. MR30-FB plugs on the spindle motors, and the dust riser without the pockets for the motor connectors. The riser with
   the pockets, for boards with XH connectors, is in Maslow_Mini's commit 9b22ac98. The arm cables' plugs sit on the
   headers' pins, at JST's mated height (the end of the plug is 9.9 mm from the board).
4. A newly printed inner wall. The CAD (Maslow_Mini) shows v1.3's part places since 25 December 2026, commit f58d85243,
   and cuts the wall's pockets from them. An older print does not fit: its foot beside U20 would stand 0.2 mm in C141.
   The new wall fits v1.3 only. On v1.0, v1.1 and v1.2 it would sit on C145, C108 and C107, so those boards keep the old
   one; for v1.0 and v1.1 it is in commit 9b22ac98, like their riser. The measurements are in `docs/six-layer-board.md`,
   "The inner wall has to be printed again". Still open in the CAD: the board has no hole for the front bolt, and two M3
   standoffs at (±22.5, 23.0) are left over from holes that KiCad never had.
5. A smooth wide curved edge. The inner wall seals against it, and this order did not ask JLCPCB to keep its tabs off it:
   file any bump there flat.

**On the first board**

6. Measure what the comparison with v1.2 only computes: the readings with the vacuum on and off, and one motor alone while
   watching the other's readings (`#ONLY`). Computed is about 0.01 A for each ampere of the other motor; board 3, a v1.1,
   showed 0.15. Also expected: no common offset that grows with speed, and `#GCAL` gains within a few per cent of 1.

## Tools

`tools/` holds the scripts that made and checked the boards, v1.1's first. They need KiCad 10's Python:

```bash
KP=/Applications/KiCad/KiCad.app/Contents/Frameworks/Python.framework/Versions/Current/bin/python3
```

- `six-layer/`: how v1.3 was made from v1.2 and compared with it (its own README).
- `v1.3_gold_check.py`: checks that the gold decoration keeps its distances (a few seconds). KiCad's DRC reports only an opening
  that uncovers two nets.
- `v1.1_schematic.py`, `v1.1_pcb.py`: the v1.1 edits, applied to v1.0 (`$KP tools/v1.1_pcb.py .` from this
  folder). They are kept as the record of exactly what changed. They check v1.0's layout as they go, so they won't
  run a second time.
- `v1.1_u9move.py`: the buck move (change 4), applied after `v1.1_pcb.py`. Also a record; it checks U9's old
  position, so it won't run twice.
- `v1.1_buck_grounding.py`: the pre-order review's vias and In2 GND island (change 7). A record too: it stops if
  its zone already exists.
- `u9map.py <new> <old> <out.png>`: renders the buck before/after map in `docs/`.
- `v1.1_stubs.py [--apply]`: finds tracks that run past their last connection (DRC's `track_dangling`) and cuts each
  back to it, one pass per run. Three things learned the hard way:
  - KiCad's JSON report gives a dangling track's *start* as its position, not the loose end. The script finds the
    loose end itself, the way KiCad's test does.
  - The script only sees anchor connections (a track end, a via or a pad centre inside the track). KiCad also counts
    a track clipping a pad's edge, which is how it got U22 pin 12 wrong.
  - Never let it chase the next dangling item on its own: a wrong cut makes both halves of a real route dangle, and
    it then eats them. Run one pass, read what it did, and finish with DRC with schematic parity.
- `v1.1_stubs_fixups.py`: the two hand fixes that went with it (the dead PHC2 chain, U22 pin 12's link).
- `kirouter.py`: a small grid A* router and placement helper over pcbnew. It knows the net classes, the custom
  island rules and the keep-outs (including those drawn inside footprints), and it pulls the result into straight
  runs. It was used for SB1, the RT stub, the C164 link and the route review's re-routes.
- `gndcheck.py <board> [net]`: connected components of a net through its fills, vias, pads and tracks. It can't
  see thermal spokes or pad-to-track links, so use `repair.py --list` to find GND islands that are really cut off.
- Route review (`docs/route-review.md`):
  - `netreview.py <board> <out dir> [net ...]`: traces every net the way KiCad connects it. It reports:
    - dead copper;
    - loops;
    - one-layer vias;
    - pad-to-pad detours;
    - with `local_detours()`, detours inside a route.

    It also draws each net on its own and on contact sheets.
  - `route_fix.py <dir> <report.json> dead|tidy|via1|pull [--margin M] [net ...]`: the mechanical fixes:
    - trims dead copper;
    - removes fragments;
    - joins tracks across one-layer vias;
    - string-pulls staircases with full clearance plus M (default 0.03 mm).
  - `reroute.py <dir> <net> <end A> <end B> [options]`: takes out the worst stretch of copper between two pads (or
    two points, `In2.Cu@x,y`), joins the net again by kirouter's shortest route on top, In2 and bottom, and keeps
    the new route only if it meets the rule. The rules:
    - by default, 15 % and 2 mm shorter (`--accept`, `--save`, `--vias`);
    - or, with `--fewer K`, K fewer vias at no more than 0.5 mm longer.
  - `detours.py <dir> <log> [--local] [reroute.py options] [net ...]`: runs reroute.py on every detour, worst first,
    then `repair.py`. A full DRC follows each change, and the board goes back if anything new appears.
  - `octi.py <dir> [--nets RE] [--keep NET,...] [--adaptive] [--corridor MM]`: puts every off-angle run back on 45/90.
    Each run is routed again on its own layer by an A* over 45/90 moves with a cost on bends. A full DRC follows, and
    any run near something new goes back (step 8 of the route review). Pour splits it can't trace to a run still need
    finding by putting runs back one at a time; `repair.py --list` shows the GND ones.
  - `repair.py <dir> <net> --before islands.json`: after a re-route, removes the net's dead copper and stitches any
    GND pour island the change cut off from the main GND (the part with the most pads). `--snapshot islands.json`
    records the islands first, `--list` prints the cut-off islands and `--stitch-all` stitches them.
- `sb1map.py <new> <old> <out.png>`: renders the before/after map in `docs/`.
- v1.2:
  - `v1.2_schematic.py <dir>`: the link move in the schematic, applied to v1.1. It asserts on v1.1, so it won't run
    twice.
  - `v1.2_link.py <dir> [--dry] [--keep-is MM]`: the v1.2 layout steps, applied to v1.1's board (it asserts on it; to
    run it again, put v1.1's board back first, `git show 94d0de994:"Unified Control Board/Unified Control
    Board.kicad_pcb"`):
    - removes the old link copper near U20;
    - moves INLA1's stretch under the chip;
    - takes C44 / C49 out;
    - routes the link nets again;
    - puts C44 / C49 back at the nearest spots that cut no GND off;
    - adds the two GND stitching vias.
  - The router is a 45/90 A* (moves on 45/90 only, a cost per bend, no turn sharper than 90 degrees, also where it
    meets the kept route), with each net class's own clearance plus 0.05 mm (Fine to Fine 0.15). It keeps a hard 1 mm
    keep-out round the IS* nets on every layer and a 2.5× cost within 3 mm of them, and uses F.Cu and B.Cu only.
  - BoardCOM2 is routed first, with BoardCOM1's way out of the pocket by pad 43 held as real copper.
  - `gndislands.py`: the cut-off GND island check, shared by `repair.py` and `v1.2_link.py`.
  - `compare_netlists.py <old.xml> <new.xml> [-v]`: tells whether two versions of the schematic are the same circuit.
    Use it whenever a page is redrawn. It needs only Python.
  - `v1.2_audit.py <board> [label] [sense regex]`: how close switching nets come to the sense nets, on the same layer
    and across F.Cu / In1 and In2 / B.Cu, with the length of sense track within 1 mm.
  - `v1.2_gnddrop.py <board> [label] [--step MM]` (window: `WIN=x0,y0,x1,y1`, `WIN=-52,-46,52,78` for the whole
    board): the GND copper as a resistor mesh, with the shunts' value taken from the board. It prints:
    - each motor's reading error per amp of phase current, and the gains `#GCAL` would fit;
    - the shift between the shunt pads and VSSA for 1 A of supply return;
    - the resistance from VSSA to the shunt pads.

    `--ref X,Y,R` measures against one point of the column instead of VSSA (a star tie). `--flow prefix` maps where
    1 A from VSSA to the pads runs, per layer.
  - `v1.2_senseground.py <dir> [--dry]`: the sense-ground fix, applied after `v1.2_link.py`. It moves VAC_CONTROL, TEMP2
    and DETECTORLED off the B.Cu between U20's west side and the shunt column, onto In2 (the same 45/90 A*). It asserts
    on the copper it replaces, and checks GND islands after the refill.
  - `v1.2_fantach_sch.py <dir>` and `v1.2_fantach.py <dir> [--dry]`: the vacuum fan's tach, schematic then layout,
    applied after `v1.2_senseground.py` (both assert on what they replace, so neither runs twice). The layout script:
    - swaps CN10 in place;
    - places R179, C166 and R180 at the nearest free spots, with their vias;
    - routes the stubs and VAC_TACH by the same 45/90 A*. It adds a `hug` cost: on each layer, cells more than
      0.3 mm outside VAC_CONTROL's clearance cost 3×, so a new signal shares a slot in the planes instead of fencing
      off a strip of them.
    - Lesson: `FOOTPRINT.SetField()` adds the field visible on the silkscreen, unmirrored. Hide it and move it to the
      Fab layer, or DRC fills up with silk warnings.
  - `v1.2_connectors.py <dir> [--dry]`: the edge connectors' move, applied after `v1.2_fantach.py` (it asserts on the
    old positions and copper, so it won't run twice). The new places come from a few constants at the top: each edge's
    pin-row setback, and the positions along it. The tracks and pours after that are laid by hand for these values, so
    other values need them worked out again.
  - `v1.2_front_tab.py <dir> [--dry]`: the XT60 and the fan connector on one tab, applied after `v1.2_connectors.py` (it
    asserts too, so it won't run twice). It rebuilds only the front of the outline, from the CAD model's numbers.
    - Lesson: turning a part that sat at an odd angle leaves 1 nm rounding errors in its drawing, enough for DRC to say
      that it no longer matches its library. The script rounds them away.
  - `v1.2_motor_room_sch.py <dir>` and `v1.2_motor_room.py <dir>`: the front motors' room, schematic (USB1) then layout,
    applied after `v1.2_front_tab.py` (both assert too, so neither runs twice). `v1.2_motor_room_routes.json` holds the
    signals' new routes.
  - `v1.2_c1_move.py <dir> [--dry]`: C1 to the rear edge, applied after `v1.2_motor_room.py` (it asserts too, so it
    won't run twice).
  - `v1.2_mr30_sch.py <dir>` and `v1.2_mr30.py <dir> [--stage-a]`: the MR30 motor connectors, schematic (footprint, 3D
    model, symbols) then layout, applied after `v1.2_c1_move.py` (both assert too, so neither runs twice).
    `v1.2_mr30_routes.json` holds the routes of the five signals that `octoroute.py` laid; `--stage-a` stops before them.
  - `v1.2_c49.py <dir> [--dry]`: C49 to the bottom side, applied after `v1.2_mr30.py` (it asserts too, so it won't run
    twice).
  - `octoroute.py` with `octoroute.cpp`: routes a list of nets again inside a window, on F.Cu, In2 and B.Cu at 45/90 only.
    The planes give way; other pours and the rule areas do not. It compiles the C++ part when it is first used.
  - `v1.2_whatif.py <in> <out> NET:LAYER:x0,y0,x1,y1 ...`: a copy of the board with those runs taken out and the
    zones refilled, for asking the model what moving them would do.
    Grid steps of 0.2-0.3 mm do not resolve narrow necks in the pours. Use `WIN=-46,14,4,78` at 0.15 mm or finer,
    and compare more than one step.

DRC and ERC as run for this file:

```bash
kicad-cli pcb drc --schematic-parity --severity-all --format json -o drc.json "Unified Control Board.kicad_pcb"
kicad-cli sch erc --severity-all --format json -o erc.json "Unified Control Board.kicad_sch"
```
