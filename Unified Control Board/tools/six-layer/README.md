# How v1.3, the six-layer board, was made

`build.sh WORKDIR` makes the board again from the four-layer v1.2 (`8ceb44b15`) in about a minute and a half and runs the
rule check. It gives the committed board, apart from the exact corner points of the filled areas, which KiCad does not
repeat to the last digit. macOS with KiCad 10; no other Python packages than KiCad's own.

| Step | File |
|---|---|
| Where every moved part goes | `plan/placement.json` (x, y, side, direction from pad 1 to pad 2) |
| Which pin each capacitor serves | `plan/serve.py`; `plan/plan.py` checks a placement against the mechanical limits (among them the dust collector's bolt post and the inner wall's ring beside C7 and C27, measured in the CAD) |
| Layers, copper areas, fixed vias | `mk6.py`, `mk6b.py` |
| Routing problem: widths, spacings, forbidden areas, costs | `prob6.py`, `rules6.py` |
| Router for the three signal layers | `route.cpp`; its result is `routes.txt` |
| Tracks onto the board, labels, layer stack | `import6.py`, `silkfix.py`, `final6.py` |
| Wide copper around the motor phase tracks | `pour6.py` |
| Extra ground vias where a ground fill is more than 6 mm from one | `stitch6.py`; `stitch.txt` holds the 60 it found, so that a small change elsewhere does not move them |
| The last fill of all copper | `kicad-cli`, inside the finished project: `.kicad_dru` holds a rule that shapes copper (0.5 mm between the 36 V and the 3.3 V area on layer 4). Filled on a copy without that file, the gap falls back to 0.25 mm |

To move something: change `plan/placement.json`, then `build.sh WORKDIR route`. That routes again on eight cores and takes
some minutes, and it finds the extra ground vias again. A small move can also be made by hand, which leaves every other
track where it is: change the part's line in `plan/placement.json` and the lines of its nets in `routes.txt` (`R` name and
net, `P` points as layer x y class with layers 0 top, 1 layer 3, 2 bottom, `V` vias), then `build.sh WORKDIR`. C26, C7
and C27 were moved that way after the third review. If something in KiCad was changed by hand, these scripts would undo it: from then on work in KiCad.

Measuring (all read-only, KiCad's Python unless noted):

| | |
|---|---|
| `compare_boards.py a.kicad_pcb b.kicad_pcb` | track lengths, vias, distances between sense and switching tracks |
| `gnddrop.py board` | how the motors' currents get into each other's readings through the ground copper. The figures in `docs/` are for the whole board: `WIN=-52,-46,52,78`, `--step 0.25` |
| `netres.py board STEP net:partA.pin:partB.pin` | resistance of a net's copper between two pads |
| `heat.py board PHASE_RMS SUPPLY` | how warm the copper gets, from its own losses only, in still air (`5.657 12` = 8 A peak in both motors) |
| `isl6.py board net,net` | copper areas cut off from the rest of their net |
| `slots.py board layer` | holes in the ground layers |
| `capvia.py board out.json` | distance from each capacitor pad to its next via |
| `captable.py`, `fig6.py`, `draw.py` (plain Python) | the table and the pictures in `docs/` from `geo.py`'s export |
