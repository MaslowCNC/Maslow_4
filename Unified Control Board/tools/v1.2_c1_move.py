# v1.2_c1_move.py <board dir> [--dry]: C1 out of the back left motor's way, after tools/v1.2_motor_room.py.
# Run with KiCad 10's Python.  Kept as the record; it asserts on what it changes, so it does not run twice.
#
# C1 (22 uF, 7.7 mm tall, VCC) stood under the board at (13.8, 46.8), 45.7 to 51.9 mm from the spindle.  That is right
# over the middle of the back left motor's end, where its shaft boss, solder tabs and wires are.  The motor sometimes hit
# it (the user, 2026-12-23).  The CAD model has 2.3 mm to the boss, but leaves the tabs out.
#
# It moves to the rear edge, between C164 and C32.  The motors sweep r 35.1 to 64.1 mm; C1's nearest corner is now at
# r 67.6.  It is a bulk capacitor on the VCC plane, not tied to one chip, so the place does not matter electrically.
# VCC faces the buck converter, GND faces C164 and the analog supply.  Its 9 mm keep-out block in the CAD model ends at
# r 76.6, inside the dust collector's wall (r 77.0).
#
# No track moves: SPINDLE_RST_X (B.Cu, y 72.49) passes under the can, 1.4 mm clear of the pads.
import math
import os
import shutil
import sys

import pcbnew

TO, MM = pcbnew.ToMM, pcbnew.FromMM
D = sys.argv[1].rstrip("/")
DRY = "--dry" in sys.argv
PCB = os.path.join(D, "Unified Control Board.kicad_pcb")
PRO = os.path.join(D, "Unified Control Board.kicad_pro")
b = pcbnew.LoadBoard(PCB)
KEEP = []           # removed items must stay referenced, or pcbnew crashes

WAS, WAS_ROT = (13.8, 46.8), 90.0
NEW, ROT = (-11.7, 70.4), 180.0
LABEL = (-11.7, 66.0)               # beside the can, clear of the two GND vias at x -10.8
VIA_Y = 69.2                        # between the pads (y 69.8) and INLA1 on F.Cu (y 68.6)
C164_LABEL = (-17.8, 72.35)         # was (-16.1, 69.7), under C1's new GND pad


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def P(v):
    return (TO(v.x), TO(v.y))


def near(p, q, tol=0.006):
    return math.dist(p, q) <= tol


def pad(num):
    return P(next(p for p in c1.Pads() if p.GetNumber() == num).GetPosition())


def tie(net, x, y, w):
    """a via at (x, VIA_Y), joined to the pad centred on y by a short straight track"""
    v = pcbnew.PCB_VIA(b)
    v.SetNet(b.FindNet(net))
    v.SetPosition(V((x, VIA_Y)))
    v.SetWidth(MM(0.6))
    v.SetDrill(MM(0.3))
    t = pcbnew.PCB_TRACK(b)
    t.SetNet(b.FindNet(net))
    t.SetLayer(pcbnew.B_Cu)
    t.SetWidth(MM(w))
    t.SetStart(V((x, VIA_Y)))
    t.SetEnd(V((x, y)))
    for i in (v, t):
        b.Add(i)
        KEEP.append(i)


c1 = b.FindFootprintByReference("C1")
assert c1.IsFlipped() and near(P(c1.GetPosition()), WAS) and abs(c1.GetOrientationDegrees() - WAS_ROT) < 0.01, (P(c1.GetPosition()), c1.GetOrientationDegrees())

# the via in C1's old VCC pad served nothing else
at = pad("1")
via = [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and near(P(t.GetPosition()), at)]
assert len(via) == 1 and via[0].GetNetname() == "VCC", len(via)
assert not [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and t.GetNetname() == "VCC" and (near(P(t.GetStart()), at) or near(P(t.GetEnd()), at))]
b.Remove(via[0])
KEEP.append(via[0])

c1.SetPosition(V(NEW))
c1.SetOrientationDegrees(ROT)
for t in c1.GetFields():
    if not t.IsVisible():
        t.SetTextAngleDegrees(0)
c1.Reference().SetPosition(V(LABEL))
c1.Reference().SetTextAngleDegrees(0)
other = b.FindFootprintByReference("C164").Reference()
assert near(P(other.GetPosition()), (-16.1, 69.7), 0.06), P(other.GetPosition())
other.SetPosition(V(C164_LABEL))
other.SetTextAngleDegrees(0)
vcc, gnd = pad("1"), pad("2")
assert vcc[0] > NEW[0] > gnd[0], (vcc, gnd)
print("C1 (%.1f, %.1f) %.0f -> (%.1f, %.1f) %.0f; VCC pad (%.2f, %.2f), GND pad (%.2f, %.2f)" % (WAS + (WAS_ROT,) + NEW + (ROT,) + vcc + gnd))

# two vias to the VCC plane (In1), one between the GND pours; the GND pad itself sits in the B.Cu pour
tie("VCC", vcc[0] - 0.6, vcc[1], 0.6)
tie("VCC", vcc[0] + 0.6, vcc[1], 0.6)
tie("GND", gnd[0], gnd[1], 0.6)

# refill, save (pcbnew rewrites the project file on save: put it back)
if not DRY:
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    shutil.copy2(PRO, PRO + ".keep")
    pcbnew.SaveBoard(PCB, b)
    shutil.move(PRO + ".keep", PRO)
    print("saved")
sys.stdout.flush()
os._exit(0)
