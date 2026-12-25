#!/bin/sh
# build.sh WORKDIR [route] : makes the six-layer board, v1.3, again from the four-layer v1.2 board (commit 8ceb44b15)
#   placement  plan/placement.json   where every moved capacitor and resistor goes
#   planes     mk6.py, mk6b.py       layers, copper areas, fixed vias
#   tracks     routes.txt            the routed result; "route" routes again instead (8 cores, some minutes)
#   last       pour6.py, stitch6.py  wide copper for the motor phases, extra ground vias (stitch.txt; "route" finds them again)
#   fill       kicad-cli             the last fill runs inside the project, so that the project's own rules
#                                    (.kicad_dru: 0.5 mm between 36 V and 3.3 V on layer 4) shape the copper
# The result is WORKDIR/project/, with the rule check in WORKDIR/drc.json.
set -e
HERE=$(cd "$(dirname "$0")" && pwd); BOARD="Unified Control Board"; REPO=$(cd "$HERE" && git rev-parse --show-toplevel)
mkdir -p "$1"; WORK=$(cd "$1" && pwd)
KICAD=/Applications/KiCad/KiCad.app/Contents
kp() { "$KICAD/Frameworks/Python.framework/Versions/Current/bin/python3" "$@" 2>&1 | grep -v -i "fontconfig\|wxApp\|not found; substituting\|stdpbase\|leak\|assert" || true; }
cp "$HERE"/*.py "$HERE/route.cpp" "$WORK/"; mkdir -p "$WORK/plan"; cp "$HERE"/plan/* "$WORK/plan/"
cd "$WORK"
git -C "$REPO" show "8ceb44b15:$BOARD/$BOARD.kicad_pcb" > v12.kicad_pcb
kp dump.py v12.kicad_pcb v12.json; kp geo.py v12.kicad_pcb v12.geo.json
python3 plan/plan.py plan/placement.json | grep -v note || true
kp mk6.py v12.kicad_pcb plan/placement.json step1.kicad_pcb
kp mk6b.py step1.kicad_pcb step2.kicad_pcb
kp export6.py step2.kicad_pcb x2.json
python3 prob6.py x2.json regions.json problem.txt
if [ "$2" = route ]; then
    clang++ -O3 -march=native -std=c++17 -o route route.cpp
    for s in 1 2 3 4 5 6 7; do ./route problem.txt r$s.txt $s 400 400 > r$s.out 2> r$s.log & done; wait
    python3 score.py problem.txt.json r?.txt
    routes=$(cat best.txt)
else routes="$HERE/routes.txt"; fi
kp import6.py step2.kicad_pcb "$routes" problem.txt.json step3.kicad_pcb
python3 -c "import json;json.dump(sorted(k for k in json.load(open('plan/placement.json')) if k[0]!='_'),open('moved.json','w'))"
kp silkfix.py step3.kicad_pcb step4.kicad_pcb moved.json --bl
kp pour6.py step4.kicad_pcb step5.kicad_pcb
kp fill6.py step5.kicad_pcb step6.kicad_pcb
if [ "$2" = route ]; then kp stitch6.py step6.kicad_pcb step7.kicad_pcb 6; else kp stitch6.py step6.kicad_pcb step7.kicad_pcb 6 "$HERE/stitch.txt"; fi
kp fill6.py step7.kicad_pcb step8.kicad_pcb
mkdir -p project; cp -R "$HERE/../../"*.kicad_sch "$HERE/../../"*.kicad_sym "$HERE/../../"*.pretty "$HERE/../../"*-lib-table "$HERE/../../$BOARD.kicad_pro" "$HERE/../../$BOARD.kicad_dru" project/
python3 final6.py step8.kicad_pcb "project/$BOARD.kicad_pcb"
"$KICAD/MacOS/kicad-cli" pcb drc --refill-zones --save-board --format json --severity-all --schematic-parity -o drc.json "project/$BOARD.kicad_pcb" 2>&1 | grep -v -i "fontconfig\|^$" | tail -2
python3 sumdrc.py drc.json
