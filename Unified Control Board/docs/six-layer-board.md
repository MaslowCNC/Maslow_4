# v1.3: the board on six layers

v1.3 is v1.2 (commit `8ceb44b15`) with a new layout, made on 25 December 2026. The circuit, the parts, the connectors,
the outline and every hole are the same as on v1.2. Two copper layers were added, 85 parts moved (51 capacitors
and 34 resistors), and every signal track was drawn again.

**Status: the layout is complete, passes every check a script can do, and was ordered on 25 December 2026 (5 boards, 3 of
them assembled). No board has been built or measured yet: all numbers below come from the two board files. Two separate AI
reviews went over an earlier version, and nearly everything they suggested is done; the rest is listed below. The user
looked at the finished board in KiCad on 25 December. A third review of the finished board found no fault and led to two
small changes, and a check against the housing in the CAD to two more: see "After the third review".**

## In short

| | v1.2, four layers | v1.3, six layers |
|---|---|---|
| Solid ground layers | none | 2 |
| Tracks cut through the 36 V and 3.3 V layers | 1,721 mm | 0 |
| Switching tracks within 1 mm of a current-sense line, with no solid ground between | 183 mm | 8 mm |
| Sense filter capacitor to the processor input, motor 1 | 9.4 to 14.4 mm | 0.4 to 0.5 mm |
| Motor 1's current showing up in motor 2's readings (computed) | 1.3 to 3.0 % | 0.7 to 1.2 % |
| Motor 2's current showing up in motor 1's readings (computed) | 1.5 to 3.2 % | 0.1 to 0.5 % |
| Ground from the power connector to the motor shunts | 7.6 mΩ | 1.1 mΩ |
| Hottest copper, above room temperature, with both spindle motors held at 8 A (computed, still air, copper losses only) | +88 °C | +49 °C |
| Five bare boards with filled vias (JLCPCB, 24 December) | $396 | $59 |

![Sense lines and the switching tracks close to them](six-layer-sense-lines.png)

![Capacitors around U20](six-layer-u20-capacitors.png)

## The layers

| | Copper | Use |
|---|---|---|
| 1, top | 1 oz | parts, short tracks, motor phases, ground fill |
| 2 | ½ oz | **solid ground, no tracks** |
| 3 | ½ oz | slower signals: PWM, gate lines, serial, buttons; ground fill between them |
| 4 | ½ oz | 36 V in front and under the motor stages, 3.3 V behind, a separate piece (3V3A) under the analog corner of U20; no tracks; 0.5 mm between the 36 V and the 3.3 V area |
| 5 | ½ oz | **solid ground, no tracks** |
| 6, bottom | 1 oz | motor stages, current-sense lines, parts, motor phases, ground fill |

The stack is JLCPCB's standard one for six layers, JLC06161H-3313, 1.6 mm. The thicknesses in the board file are from
[jlcpcb.com/impedance](https://jlcpcb.com/impedance).

## The noise we have seen, and what this layout does about it

The history is in `REVISIONS.md`.

| Seen or found | On v1.2 | On v1.3 |
|---|---|---|
| Converter ripple in all six current readings (v1.0) | converter moved away and synchronised (v1.1); its input capacitor C28 still 14 mm from the chip | C28 at 2.5 mm, C1 at 5 mm from the input diode; solid ground above and below every sense line |
| One motor's current in the other motor's readings through shared ground | ground is a patchwork on the outer layers: 6.3 mΩ from the processor's reference to the shunts | two solid layers: 1.3 mΩ |
| Vacuum motor noise on all readings (v1.1) | C7 and C9 at 10 and 7.5 mm from the fan connector | C9 at 1.2 mm. C7 at 8.8 mm: nearer, it would stand against a post of the dust collector |
| PWM and serial tracks beside the sense lines | 56 mm closer than 0.5 mm, the closest 0.15 mm | 1.6 mm closer than 0.5 mm, the closest 0.31 mm |
| Sense lines straight over or under a switching track, no ground between | 25 mm | 0 |
| Filters of motor 1 far from the processor: 16 to 23 mm of unfiltered input track | 81 mm of input tracks in all, 14 vias | 12 mm in all, no via |
| Sense lines | 275 mm, 26 vias | 184 mm, 8 vias |
| Gate tracks | 398 mm, 0.15 mm wide | 289 mm, 0.25 mm wide |
| 36 V and 3.3 V layers cut up by tracks | 1,330 mm through 3.3 V, 370 mm through 36 V | whole |

## The other numbers

| | v1.2, four layers | v1.3, six layers |
|---|---|---|
| All signal tracks | 5,166 mm | 4,126 mm |
| ... compared with the shortest possible | 23 % longer | 2 % longer |
| Narrowest track and gap | 0.1 mm (2 m of tracks) | 0.15 mm |
| PWM tracks | 713 mm, 41 vias | 570 mm, 37 vias |
| Vias, ground vias among them | 586, 137 | 755, 320 |
| Ground pads of the capacitors to the next ground via, on average | 0.93 mm | 0.07 mm |
| ... pads with more than 1 mm | 26 | 2 |
| Ground from the power connector to the processor's reference (VSSA) | 11.5 mΩ | 1.5 mΩ |
| VSSA to the motor shunts | 6.3 mΩ | 1.3 mΩ |
| 36 V from the switch to the motor stages | 5.4 to 6.7 mΩ | 5.1 to 5.9 mΩ |
| 36 V to the belt motor drivers U2 / U5 | 4.8 / 3.4 mΩ | 2.8 / 2.5 mΩ |
| 3.3 V to the ESP32 / to U20 | 10.5 / 23.4 mΩ | 7.1 / 8.8 mΩ |
| 12 V gate supply to U21 / U22 | 197 / 222 mΩ | 85 / 97 mΩ |
| Motor phases, transistor to connector | 18.4 to 27.5 mΩ | 10.6 to 16.5 mΩ |
| Heat lost in the copper with both spindle motors held at 8 A | 5.9 W | 3.6 W |
| Error of a motor's own current readings (computed, before calibration) | +2 to +16 % | +1 to +3 % |
| Rule check | 0 errors, 171 notes | 0 errors, 114 notes |

The motor phases are 1.4 mm tracks as on v1.2, but now each sits in a pour that takes the free space around it, 2 to 3 mm
wide in most places. The heat figures assume the firmware's limit of 8 A in both motors at once, 12 A from the supply and
no moving air, and leave out what the transistors add. A normal cut draws less.

The ground figures come from `gnddrop.py`, a model of the ground copper that sends each motor's currents through its
shunts and works out what that adds to the readings. Lengths, distances and resistances come from the board files.

## What did not get better, and what is unproven

- **Nothing is measured.** The model covers shared ground copper only. How much of the ripple in the readings came from
  the ground, how much from coupling and how much from inside the chips is not known.
- **The ringing after each switching edge (1.15 MHz) may stay.** It is probably the bulk capacitors' own inductance or
  the amplifiers inside U20, and neither changed.
- **C74 and C75, the large 36 V capacitors at the motor stages, stand where they stood.** Closer places are inside the
  ring under the board that has to stay free. C27, the one at the input, moved 1.5 mm, for the housing only (see below).
- **36 V to the converter goes a longer way** (6.5 to 11.2 mΩ). It carries well under an ampere, so that is a few
  millivolts.
- **3.3 V to the front is a 0.5 mm track now, not a layer.** To the encoder connector CN7 it has 93 instead of 30 mΩ,
  again a few millivolts at the encoders' current.
- **Layer 3 is close to layer 4.** In this stack they are 0.11 mm apart, so the PWM tracks lie next to the 3.3 V layer
  rather than next to ground, and cross its border to 36 V on the way to the gate drivers. They are digital, and
  the sense lines are on the other side of a ground layer. One PWM track, INHA2, runs 6.5 mm over the analog supply
  area. That couples less than 1 pF into a supply with 24 µF, a few microvolts.
- **Two on/off lines run beside a motor phase:** VAC_CONTROL for 26 mm on the bottom (5 mm on v1.2) and BEAMBREAK for
  7 mm (3 mm). The estimate is spikes of about 0.2 V, too small to switch either one.
- **One of the two USB lines still changes layers**, as on v1.2, and they are 1 mm different in length. The ESP32's USB
  is slow (12 Mbit/s), so it will work, but it is not the textbook way.
- **C42 stands closer to the soldered standoff H2 than on v1.2:** 4.9 mm from the middle of its hole instead of 7.7,
  which is 1.6 mm from the standoff's solder ring. It moved to the ESP32 pin it serves. If the board bends at the
  standoff, small ceramic capacitors near it can crack; C42 lies sideways to the standoff, the safer way round. C26
  stood closer still and pointed at the standoff: it was moved away after the third review.
- **C123, the boot capacitor of motor 2's phase C, still reaches its phase over 7 mm of track and two vias.** The gate
  resistors are 15 Ω, so this should not matter.
- **The notes of the rule check** are nearly all old ones: library versions, texts, labels over copper.

## After the third review

A third review on 25 December went over the finished board: every layer and every critical area by eye, the rule
check again after filling all copper anew, the order files made a second time (identical), and every part against the
housing's limits. It found no fault. Two small things were changed afterwards:

- **C26, the ESP32's enable capacitor, moved 2.4 mm away from the soldered standoff H2.** Its pad stood 1.0 mm from the
  standoff's solder ring and pointed straight at it, the direction in which a bending board cracks ceramic capacitors.
  A cracked C26 could hold the ESP32 in reset. It is 3.6 mm from the ring now and reaches pin 3 over 3.9 mm of track.
- **On layer 4 the 36 V area and the 3.3 V area keep 0.5 mm apart**, not 0.25 mm, along the 136 mm where they meet. A
  bridge there is the one defect that would destroy every logic chip. The rule is in `.kicad_dru` and shapes the copper
  when the areas are filled. It costs 35 mm² of the 3.3 V area: 3.3 V to the ESP32 has 7.1 instead of 6.9 mΩ. Where a
  single via carries 36 V through the 3.3 V area, or 3.3 V through the 36 V area, the usual ring of 0.2 to 0.25 mm
  around it remains, as on any board with inner layers.

The ground and heat figures above were worked out again after these changes and are the same.

### The check against the housing in the CAD

The same day every part of the board was checked against the housing in the CAD (Maslow_Mini): each part as a box or a
can of its height, against the dust collector, the dust shoot and the bolts as exported from the CAD. That export lacked
the foot of the inner wall beside U20, so this check missed C141: see "The inner wall has to be printed again" below.

| Tall part that moved | Nearest housing part | v1.2 | v1.3 |
|---|---|---|---|
| C7 (top side, 7.7 mm tall) | the dust collector (its bolt post at (0, -23.5) is 1.4 mm away) | 1.2 mm | 1.2 mm |
| C27 (top side, 10.5 mm) | the same bolt post | 0.6 mm inside it | 0.96 mm |
| C28 (bottom, 10.5 mm) | the collector's wall | 1.7 mm | 0.7 mm |
| C1 (bottom, 7.7 mm) | the collector's wall | 1.8 mm | more than 2 mm |

- **C7 went back to its v1.2 place**, turned by 90°. At 3.5 mm from the fan connector, where the six-layer placement
  first had it, it stood 0.5 mm from the bolt post, which is 10 mm across from 3 mm above the board. Now it is 8.8 mm from
  the connector. That should cost nothing: C9, the small capacitor for the fast edges, stays 1.2 mm from the connector,
  and C7 reaches it over the 36 V layer and two ground layers.
- **C27 moved 1.5 mm away from the bolt post**, from (9.075, -20.95) to (10.6, -20.7). On every version up to v1.2 its can
  and the post took up the same 0.6 mm. Now there is 0.96 mm of air to the post and 0.95 mm to the inner wall, which has a
  ring of 16.5 mm radius round the middle of the board with a notch beside C27. The notch was cut for the old place and
  fits the new one. CN5's nearest pin is 0.9 mm from the base. Closer to the board's edge would be CN5, closer to the middle
  the ring, so this is the middle of the room there is. C27 is one of the large 36 V capacitors, and 1.5 mm changes nothing
  for it: 36 V to the belt motor drivers has the same resistance to 0.02 mΩ. C5, the small capacitor under its plus pad,
  stayed.
- **C28's base comes within 0.7 mm of the collector's wall** at one corner; its can has 1.8 mm. Small parts at the
  board's edge are as close to that wall (R120 0.7 mm, C33 0.9 mm).
- **The rear motors** pass below C28 and C1 with room: the end of the higher motor is 13.8 mm below the board, 3.3 mm
  below the end of a 10.5 mm can, and the tabs that reach higher sit near the motor's middle, 9 mm or more inside the
  circle on which C28 and C1 stand.
- **No other part that moved** comes closer than 0.5 mm to the housing in that export. C26 and C9 have more than 2 mm.
- **The dust riser's rim runs over C72 and C5** on the bottom. Both stand where they stood on v1.1, and the riser has a
  pocket for each. The pockets are as deep as the parts are tall (1.25 and 0.8 mm), with nothing to spare.

Apart from C26, C7, C27 and the wider gap, nothing changed: the same tracks, and the same vias except those in the pads of
these three and C5's ground via, which made room for C27's plus pad (0.3 mm). C27 has 12 vias now, not 10.

The gold decoration added after that (`REVISIONS.md`, v1.3) is openings in the coating only. It changes no copper.

### The inner wall has to be printed again

The CAD cuts the pockets in the inner wall from the part places in its own board model. That model showed v1.2's until the
evening of 25 December, and v1.3's since then (Maslow_Mini, commit f58d85243). The parts of every version were then
measured against the wall from before and the new one, in two ways (distances in 3D and flat cuts) with the same result:

| Board | Old wall | New wall |
|---|---|---|
| v1.0, v1.1 | fits, though C49 touches it by 0.1 mm | does not fit: C145 and C108 would lie wholly under plastic, C107 half |
| v1.2 (never ordered) | fits | does not fit: the same three, and most of C56 |
| v1.3 | does not fit: C141 would stand 0.2 mm in the plastic, R120 0.1 mm beside it | fits: 0.7 mm or more to every part |

Not counted here: C27 and the bolt post, which take up the same 0.6 mm on v1.0 to v1.2 with either wall (see above).

So v1.3 needs a new print of the inner wall, and the older boards keep the old one. No other printed part changed with
that update. The dust riser had changed two days earlier: boards with MR30 connectors need the one without pockets
(`REVISIONS.md`, "Still to do for v1.3").

In the CAD a wall always fits, because its pockets follow the board model. After parts have moved, check them against the
wall as it was before, foot included.

## Cost

JLCPCB's quote page on 24 December 2026, bare boards, 102 x 122 mm, 1.6 mm, ENIG, without assembly and shipping:

| | 5 boards | 100 boards |
|---|---|---|
| Six layers, vias filled and capped | $59 | $255 |
| Four layers, vias filled (copper paste) | $396 | $754 |
| Four layers, vias not filled | $54 | $216 |

Both versions have vias in solder pads, which want filling: JLCPCB includes it with six layers and has only the
expensive kind with four. Six layers take three or four days longer to make.

## Every capacitor

The distance is measured from the edge of the capacitor's pad to the edge of the pin it serves, seen from above.
`↕` means it sits on the other side of the board.

| | Value | Job | Pin it serves | v1.2, mm | v1.3, mm | |
|---|---|---|---|---|---|---|
| C1 | 22µF/63V | 36 V bulk at the converter input | `D1.2` | 16.0 | 5.2 | moved |
| C5 | 100nF/100V | HF bypass of C27 | `C27.1` | 0.0 ↕ | same | stays: sits on the bulk capacitor it relieves |
| C7 | 22µF/63V | reservoir for the fan | `CN10.2` | 10.3 | 8.8 | turned only: 3.5 mm from the connector it stood 0.5 mm from the dust collector's bolt post (CAD) |
| C8 | 1µF/25V | ADC filter BR | `U8.7` | 2.4 ↕ | 0.0 ↕ | moved |
| C9 | 100nF/100V | HF bypass at the fan | `CN10.2` | 7.5 | 1.2 | moved |
| C10 | 22µF/63V | 36 V bulk, left neck | `Q24.5` | 12.8 ↕ | same | stays: at the narrow neck, where the 36 V path is longest; the room nearer to the transistors is taken by a motor phase |
| C11 | 1µF/25V | ADC filter TR | `U8.6` | 3.8 ↕ | 0.0 ↕ | moved |
| C16 | 100nF/100V | HF bypass at the TVS | `D3.2` | 0.0 ↕ | same | stays: right at the surge diode |
| C18 | 22µF/63V | 36 V bulk after the soft start | `Q1.2` | 0.0 ↕ | same | stays: right at the switch |
| C19 | 1µF/25V | ADC filter TL | `U8.11` | 1.0 ↕ | 0.0 ↕ | moved |
| C20 | 1µF/25V | ADC filter BL | `U8.12` | 4.6 ↕ | 0.0 ↕ | moved |
| C21 | 22µF/25V | 3.3 V at the belt drivers, right | `U5.4` | 3.1 | 0.7 | moved |
| C22 | 100nF/50V | I2C switch supply | `U6.16` | 0.9 | same | stays: right at the chip |
| C23 | 10µF/25V | converter output | `L1.2` | 0.8 | same | stays: right at the coil |
| C24 | 22pF/50V | USB D+ | `U8.14` | 4.5 | 0.6 | moved |
| C25 | 22pF/50V | USB D- | `U8.13` | 6.4 | 0.6 | moved |
| C26 | 1µF/25V | ESP32 enable delay | `U8.3` | 6.6 ↕ | 1.7 ↕ | moved; kept 3.6 mm clear of the standoff H2 |
| C27 | 330µF/50V | 36 V bulk, front | `Q1.2` | 5.6 | 6.5 | moved 1.5 mm: it overlapped the dust collector's bolt post by 0.6 mm (CAD) |
| C28 | 220µF/50V | converter input bulk | `U9.2` | 14.2 | 2.5 | moved |
| C29 | 12nF/50V | compensation | `R31.2` | 0.6 | 0.5 | moved |
| C30 | 82pF/50V | compensation | `U9.6` | 4.3 | 2.0 | moved |
| C31 | 100nF/50V | converter boot | `U9.1` | 0.9 | same | stays: right at the chip |
| C32 | 10µF/50V | converter input, HF | `U9.2` | 0.5 | 0.5 | moved |
| C33 | 22µF/25V | converter output | `L1.2` | 0.8 | same | stays: right at the coil |
| C34 | 100nF/50V | STM32 reset | `U20.7` | 4.2 | 0.6 | moved |
| C36 | 100nF/50V | boot button | `SW3.1` | 0.9 | same | stays: right at the button |
| C39 | 100µF/50V | bulk of the right belt drivers | `U4.5` | 10.2 | same | stays: tall can beside the two drivers it feeds, reaches them over the 36 V layer |
| C40 | 1µF/25V | STM32 VDD, 1 µF | `U20.32` | 7.4 | 0.7 | moved |
| C42 | 100nF/50V | ESP32 supply | `U8.2` | 2.6 ↕ | 0.0 ↕ | moved |
| C44 | 1µF/25V | STM32 VDD, 1 µF | `U20.48` | 5.0 | 2.0 | moved |
| C49 | 100nF/50V | STM32 VDD | `U20.48` | 0.9 ↕ | 0.1 ↕ | moved |
| C54 | 100nF/50V | SD card chip supply (was: ESP32 supply (2nd) at `U8.2`) | `U7.8` | 2.6 ↕ | 0.7 | moved |
| C56 | 22µF/25V | ESP32 supply, 22 µF (was: 3.3 V at the belt drivers, left at `U2.4`) | `U8.2` | 6.4 | 1.6 ↕ | moved |
| C60 | 100µF/50V | bulk of the left belt drivers | `U3.5` | 7.0 | same | stays: tall can, as C39 |
| C61 | 100nF/50V | reference of U2 | `U2.4` | 4.8 | 0.5 | moved |
| C63 | 22µF/25V | 3.3 V at the encoder connector | `CN7.4` | 2.6 | 0.5 | moved |
| C72 | 10µF/25V | soft start | `Q1.3` | 10.5 ↕ | same | stays: sets the slow start, place not critical |
| C73 | 220nF/100V | soft start | `Q1.1` | 14.6 ↕ | same | stays: as C72 |
| C74 | 330µF/50V | spindle bulk, motor 2 | `Q24.5` | 15.1 | same | stays: tall can; nearer to the transistors is inside the ring that must stay free |
| C75 | 330µF/50V | spindle bulk, motor 1 | `Q14.5` | 17.9 | same | stays: as C74 |
| C101 | 100nF/50V | boot A1 | `U21.20` | 4.4 | 3.3 | moved |
| C102 | 100nF/50V | boot B1 | `U21.17` | 2.7 | 1.9 | moved |
| C103 | 100nF/50V | boot C1 | `U21.14` | 3.0 | 2.6 | moved |
| C104 | 10µF/25V | gate supply 10 µF | `U21.4` | 1.9 | 2.1 | moved |
| C105 | 100nF/50V | gate supply 100 nF | `U21.4` | 3.2 | 0.6 | moved |
| C106 | 100pF/50V | sense filter A1 | `U20.13` | 14.4 | 0.4 | moved |
| C107 | 100pF/50V | sense filter B1 | `U20.21` | 10.7 | 0.5 | moved |
| C108 | 100pF/50V | sense filter C1 | `U20.24` | 9.4 | 0.5 | moved |
| C109 | 1µF/100V | half bridge A1 | `Q10.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C110 | 1µF/100V | half bridge B1 | `Q12.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C111 | 1µF/100V | half bridge C1 | `Q14.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C112 | 100nF/100V | half bridge A1/A2 | `Q10.5` | 1.8 | same | stays: between two half bridges, as close as the parts allow |
| C113 | 100nF/100V | half bridge A1/B1 | `Q12.5` | 1.8 | same | stays: between two half bridges, as close as the parts allow |
| C114 | 100nF/100V | half bridge B1/C1 | `Q14.5` | 1.8 | same | stays: between two half bridges, as close as the parts allow |
| C121 | 100nF/50V | boot A2 | `U22.20` | 4.6 | 3.3 | moved |
| C122 | 100nF/50V | boot B2 | `U22.17` | 2.7 | 2.0 | moved |
| C123 | 100nF/50V | boot C2 | `U22.14` | 2.8 | 2.8 | moved |
| C124 | 10µF/25V | gate supply 10 µF | `U22.4` | 1.9 | 2.1 | moved |
| C125 | 100nF/50V | gate supply 100 nF | `U22.4` | 3.2 | 0.6 | moved |
| C126 | 100pF/50V | sense filter A2 | `U20.33` | 2.7 | 0.5 | moved |
| C127 | 100pF/50V | sense filter B2 | `U20.36` | 2.6 | 0.5 | moved |
| C128 | 100pF/50V | sense filter C2 | `U20.35` | 2.6 | 0.5 | moved |
| C129 | 1µF/100V | half bridge A2 | `Q20.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C130 | 1µF/100V | half bridge B2 | `Q22.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C131 | 1µF/100V | half bridge C2 | `Q24.5` | 0.8 | same | stays: 0.85 mm from the transistor, as close as the parts allow |
| C132 | 100nF/100V | half bridge A2/B2 | `Q20.5` | 1.8 | same | stays: between two half bridges, as close as the parts allow |
| C133 | 100nF/100V | half bridge B2/C2 | `Q22.5` | 1.8 | same | stays: between two half bridges, as close as the parts allow |
| C134 | 100nF/100V | half bridge C2 | `Q24.5` | 1.2 | same | stays: between two half bridges, as close as the parts allow |
| C140 | 100nF/50V | STM32 VDD | `U20.64` | 0.7 | same | stays: right at the pin |
| C141 | 100nF/50V | STM32 VDD | `U20.16` | 1.4 | 1.6 | moved |
| C142 | 100nF/50V | STM32 VDD | `U20.32` | 1.4 | 0.5 | moved |
| C143 | 100nF/50V | STM32 VDD | `U20.48` | 0.9 | 0.7 | moved |
| C144 | 4.7µF/16V | STM32 VBAT/VDD 4.7 µF | `U20.1` | 1.7 | 0.5 | moved |
| C145 | 1µF/50V | analog supply 1 µF | `U20.29` | 4.8 | 0.0 ↕ | moved |
| C146 | 100nF/50V | analog supply 100 nF | `U20.29` | 2.4 | 0.5 | moved |
| C147 | 100nF/50V | reference 100 nF | `U20.28` | 4.8 | 0.2 ↕ | moved |
| C150 | 100nF/50V | 12 V reference | `Q30.1` | 6.9 | same | stays: feeds a transistor base slowly, not critical |
| C151 | 10µF/25V | 12 V output | `Q30.3` | 3.9 | same | stays: at the 12 V source; the drivers have their own (C104, C124) |
| C152 | 100nF/50V | 12 V output | `Q30.3` | 2.6 | same | stays: as C151 |
| C153 | 100nF/50V | bus voltage filter | `U20.12` | 5.6 | 0.6 | moved |
| C160 | 100nF/100V | VM of U2 | `U2.5` | 1.3 | same | stays: right at the chip |
| C161 | 100nF/100V | VM of U3 | `U3.5` | 0.9 | same | stays: right at the chip |
| C162 | 100nF/100V | VM of U4 | `U4.5` | 0.1 ↕ | 0.0 ↕ | turned round: its 36 V pad is now under the pin |
| C163 | 100nF/100V | VM of U5 | `U5.5` | 1.0 | same | stays: right at the chip |
| C164 | 22µF/25V | analog supply 22 µF | `U20.29` | 11.8 ↕ | 1.6 ↕ | moved |
| C165 | 10pF/50V | sync coupling | `U9.4` | 1.0 | same | stays: right at the chip |
| C166 | 1nF/50V | fan tach filter | `CN10.3` | 0.7 | same | stays: right at the connector |
