# v1.2_mr30.py <board dir> [--stage-a]: the spindle motor connectors CN9 and CN11 become Amass MR30, after
# tools/v1.2_c1_move.py and tools/v1.2_mr30_sch.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on what it
# changes, so it does not run twice.
#
# Why: JST XH is rated 3 A per contact and was the weakest part of the spindle drive; and its plugs stuck into the wall of
# the dust riser, which had to be pocketed for them.  MR30 (15 A) is thin enough to hang between the motor (r 18) and the
# wall (r 25), once both connectors have moved 20.7 and 22.2 degrees round the ring, clear of the riser's screw column.
#
# Angles here are the CAD's: seen from above, anticlockwise, 0 = KiCad's -x; a point at r, a is KiCad (-r cos a, r sin a).
#
# What had to give way:
#   - CN9 is turned end for end, or motor 1's tracks would have to cross.  Its pins keep their nets, so the motor plugs are
#     all wired alike; the three wires of one motor cross on their way up instead.
#   - the ends of the six motor tracks; PHB1 changes to the bottom side through four vias, below PHA1;
#   - C56 (3V3 bulk) and U2 (0.1 mm: 0.35 mm of copper gap to both connectors, they are soldered from the top beside it);
#   - U3's 3V3 via, BR IN1, VAC_CONTROL and VAC_TACH, by hand; five more signals with tools/octoroute.py:
#     v1.2_mr30_routes.json holds the result;
#   - C10's ground, which PHA2's new lane cut off, gets two vias of its own; the labels TR and BR move.
import json
import math
import os
import shutil
import sys

import pcbnew

TO, MM = pcbnew.ToMM, pcbnew.FromMM
D = sys.argv[1].rstrip("/")
STAGE_A = "--stage-a" in sys.argv                    # stop before the routed signals (for octoroute.py)
PCB = os.path.join(D, "Unified Control Board.kicad_pcb")
PRO = os.path.join(D, "Unified Control Board.kicad_pro")
ROUTES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "v1.2_mr30_routes.json")
b = pcbnew.LoadBoard(PCB)
KEEP = []           # removed items must stay referenced, or pcbnew crashes
F, B, IN2 = pcbnew.F_Cu, pcbnew.B_Cu, pcbnew.In2_Cu

R = 21.15                                            # 0.5 mm from the collar to the motor, 0.6 to the riser
A9, A11 = -5.5, -39.9
NAME = "CONN-TH_MR30PB-M"
CATALOGUE = "https://www.china-amass.com/public/upload/20260207/7fa24f5a6f35ec66c7a115c07a34ab06.pdf"


def V(p):
    return pcbnew.VECTOR2I(MM(round(p[0], 6)), MM(round(p[1], 6)))


def P(v):
    return (TO(v.x), TO(v.y))


def near(p, q, tol=0.006):
    return math.dist(p, q) <= tol


fp = b.FindFootprintByReference


def pos(ref, num):
    p = P(fp(ref).FindPadByNumber(str(num)).GetPosition())
    return (round(p[0], 3), round(p[1], 3))


def put(ref, was, was_rot, new, rot):
    f = fp(ref)
    assert near(P(f.GetPosition()), was), "%s is at %s, not %s" % (ref, P(f.GetPosition()), was)
    assert abs(f.GetOrientationDegrees() - was_rot) < 0.01, "%s rot %s" % (ref, f.GetOrientationDegrees())
    f.SetPosition(V(new))
    f.SetOrientationDegrees(rot)
    for t in f.GetFields():
        if not t.IsVisible():
            t.SetTextAngleDegrees(0)
    print("  %-4s (%.3f, %.3f) %.0f -> (%.3f, %.3f) %.0f   moved %.2f mm" % ((ref,) + was + (was_rot,) + tuple(new) + (rot, math.dist(was, new))))


def cut(net, layer, *pts):
    """removes the run of tracks through pts; returns its width"""
    w = None
    for a, c in zip(pts, pts[1:]):
        hit = [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and t.GetNetname() == net and t.GetLayer() == layer
               and ((near(P(t.GetStart()), a) and near(P(t.GetEnd()), c)) or (near(P(t.GetStart()), c) and near(P(t.GetEnd()), a)))]
        assert len(hit) == 1, "%s %s %s-%s: %d tracks" % (net, b.GetLayerName(layer), a, c, len(hit))
        w = TO(hit[0].GetWidth())
        b.Remove(hit[0])
        KEEP.append(hit[0])
    return w


def lay(net, layer, w, *pts):
    for a, c in zip(pts, pts[1:]):
        if near(a, c, 0.0005):
            continue
        dx, dy = abs(a[0] - c[0]), abs(a[1] - c[1])
        assert min(dx, dy) < 0.0021 or abs(dx - dy) < 0.0021, "%s %s-%s is not 45/90" % (net, a, c)
        t = pcbnew.PCB_TRACK(b)
        t.SetNet(b.FindNet(net))
        t.SetLayer(layer)
        t.SetWidth(MM(w))
        t.SetStart(V(a))
        t.SetEnd(V(c))
        b.Add(t)
        KEEP.append(t)


def find_via(net, at):
    hit = [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == net and near(P(t.GetPosition()), at)]
    assert len(hit) == 1, "%s via at %s: %d" % (net, at, len(hit))
    return hit[0]


def cut_via(net, *ats):
    for at in ats:
        v = find_via(net, at)
        b.Remove(v)
        KEEP.append(v)


def lay_via(net, *ats):
    for at in ats:
        v = pcbnew.PCB_VIA(b)
        v.SetNet(b.FindNet(net))
        v.SetPosition(V(at))
        v.SetWidth(MM(0.6))
        v.SetDrill(MM(0.3))
        v.SetLayerPair(F, B)
        b.Add(v)
        KEEP.append(v)


# ---------------------------------------------------------------- 1. the two connectors
def mr30(ref, motor, was, a, sign):
    """MR30 in ref's place in the netlist, on the bottom side, at angle a; pin 1 towards larger angles (sign 1) or smaller"""
    o = fp(ref)
    assert o.GetFPIDAsString() == "ProPrj_Dri-easyedapro:CONN-TH_B3B-XH-2-LF-SN" and o.IsFlipped() and near(P(o.GetPosition()), was), ref
    nets = {p.GetNumber(): p.GetNetname() for p in o.Pads()}
    assert nets == {"1": "PHA%d" % motor, "2": "PHB%d" % motor, "3": "PHC%d" % motor}, nets
    n = pcbnew.FootprintLoad(os.path.join(D, "MaslowMerged.pretty"), NAME)
    n.SetParent(b)
    n.SetFPID(pcbnew.LIB_ID("MaslowMerged", NAME))
    t = math.radians(a)
    at = (-R * math.cos(t), R * math.sin(t))
    along = (math.sin(t), math.cos(t))                               # towards larger angles, in KiCad's axes
    n.SetPosition(V(at))
    n.Flip(n.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
    want = (at[0] + sign * 3.5 * along[0], at[1] + sign * 3.5 * along[1])
    for k in (90 + a, a - 90):
        n.SetOrientationDegrees(k)
        if near(P(n.FindPadByNumber("1").GetPosition()), want, 0.01):
            break
    else:
        raise SystemExit("pin 1 of %s is not where it should be" % ref)
    n.SetReference(ref)
    n.SetValue("MR30PB-M")
    n.SetPath(o.GetPath())
    n.SetSheetname(o.GetSheetname())
    n.SetSheetfile(o.GetSheetfile())
    for key, v in (("Datasheet", CATALOGUE),
                   ("Description", "Spindle motor %d: 1 phase A, 2 phase B, 3 phase C. Plug on the motor: Amass MR30-FB (C99875)" % motor),
                   ("MPN", "MR30PB-M30.A.G.Y"), ("Manufacturer", "Amass"), ("Supplier Part", "C30170185"), ("Supplier", "LCSC")):
        n.SetField(key, v)
    for t in n.GetFields():
        if t.GetName() != "KiLib_Generator":
            t.SetVisible(False)
            t.SetLayer(pcbnew.B_Fab)
            t.SetMirrored(True)
            t.SetPosition(n.GetPosition())
            t.SetTextAngleDegrees(0)
    for p in n.Pads():
        p.SetNet(b.FindNet(nets[p.GetNumber()]))
        p.SetPinFunction("Pin_%s" % p.GetNumber())
        p.SetPinType("passive")
    b.Remove(o)
    KEEP.append(o)
    b.Add(n)
    KEEP.append(n)
    print("  %s B3B-XH-2 (%.3f, %.3f) -> MR30PB-M (%.3f, %.3f) %.1f, at %.1f degrees; pins %s" % (
        ref, *was, *P(n.GetPosition()), n.GetOrientationDegrees(), a, ", ".join("%s %s (%.2f, %.2f)" % (k, nets[k], *pos(ref, k)) for k in "123")))


print("parts")
mr30("CN9", 1, (-21.285, 5.789), A9, -1)
mr30("CN11", 2, (-20.985, -6.699), A11, 1)
u2 = P(fp("U2").GetPosition())
n35 = (math.cos(math.radians(35)), math.sin(math.radians(35)))        # U2's way out to its belt motor plug, CN2
put("U2", (-20.242, -16.331), 145.0, (u2[0] - 0.1 * n35[0], u2[1] - 0.1 * n35[1]), 145.0)
w = cut("GND", F, (-22.705, -17.281), (-21.731, -16.307))             # U2 pin 7 to its exposed pad
q = pos("U2", 7)
lay("GND", F, w, q, (q[0] + 0.974, q[1] + 0.974))
put("C56", (-13.475, -15.7), 90.0, (-8.5, -13.6), 0.0)                 # 1 mm clear of the M3 head at (-9.14, -8.53), wherever the board is turned

# ---------------------------------------------------------------- 2. the motor tracks
W = 1.4
LANE = -18.4                                                          # PHA1 (top) over PHB1 (bottom), between U3 and the ring's inside
cut("PHC1", F, (-25.3, 6.6), (-22.14, 3.44))
cut("PHB1", F, (-23.6, 13.15), (-23.6, 7.5), (-21.285, 5.789))
cut("PHA1", F, (-21.9, 9.6), (-20.43, 8.138))
q = pos("CN9", 3)
lay("PHC1", F, W, (-25.3, 6.6), (q[0], 6.6 - (q[0] + 25.3)), q)
q = pos("CN9", 1)
lay("PHA1", F, W, (-21.9, 9.6), (LANE, 9.6 - (LANE + 21.9)), (LANE, q[1] + (LANE - q[0])), q)
C = (-21.9, 6.4)                                                      # PHB1's four vias
lay("PHB1", F, W, (-23.6, 13.15), (-23.6, C[1] + 1.7), C)
lay_via("PHB1", *[(C[0] + i, C[1] + j) for i in (-0.4, 0.4) for j in (-0.4, 0.4)])
q = pos("CN9", 2)
lay("PHB1", B, W, C, (LANE, C[1] - (LANE - C[0])), (LANE, q[1] + (LANE - q[0])), q)
cut("PHA2", B, (-26.56, 28.9), (-26.56, 15.8), (-23.9, 0.6), (-21.84, -4.35))        # this one leaned at an odd angle
q = pos("CN11", 1)
k = q[0] + q[1] - 0.1
lay("PHA2", B, W, (-26.56, 28.9), (-26.56, 23.0), (-25.4, 21.84), (-25.4, 4.84), (-24.2, 3.64), (-24.2, 0.55), (-23.4, -0.25), (-23.4, k + 23.4), (k - q[1], q[1]), q)
cut("PHB2", B, (-16.51, 11.0), (-16.51, -2.75), (-20.459, -6.699))
q = pos("CN11", 2)
lay("PHB2", B, W, (-16.51, 11.0), (-16.51, -7.5), (q[0], -7.5 - abs(q[0] + 16.51)), q)
cut("PHC2", F, (-16.5, 11.4), (-16.5, -9.048), (-20.13, -9.048))
q = pos("CN11", 3)
lay("PHC2", F, W, (-16.5, 11.4), (-16.5, -7.5), (-13.6, -10.4), (-13.6, q[1] + abs(-13.6 - q[0])), q)

# ---------------------------------------------------------------- 3. what stood in their way
w = cut("3V3", F, (-13.47, -14.7), (-12.2, -14.524), (-11.3, -14.4))          # C56 feeds C61 from the other side now
p, q = pos("C56", 1), pos("C61", 2)
lay("3V3", F, w, p, (q[0] + p[1] - q[1], p[1]), q, (-12.076, q[1]), (-12.2, -14.524))
q = pos("C56", 2)
lay("GND", F, 0.4, q, (-6.2, q[1]))
lay_via("GND", (-6.2, q[1]))
w = cut("3V3", F, (-23.9, -2.65), (-23.9, -1.525))                            # U3's via, in PHA2's way
cut_via("3V3", (-23.9, -2.65))
q = pos("U3", 4)
v = (-22.05, -2.74 - (-22.05 - q[0]))
lay("3V3", F, w, q, (q[0], -2.74), v)
lay_via("3V3", v)
lay_via("GND", (-26.85, 21.1), (-26.85, 18.5))                                # C10's ground, into the pour left of PHA2
cut_via("GND", (-13.5, -18.0))                                                # too near CN11's pin 3
lay_via("GND", (-13.3, -18.4))
# BR IN1 keeps its via in U2's pad; its bottom track passes between CN11's pins 2 and 3
w = cut("BR IN1", B, (-10.307, -13.91), (-16.407, -13.91), (-17.907, -15.41))
p2, p3 = pos("CN11", 2), pos("CN11", 3)
g = (p2[1] + p3[1]) / 2 - (p2[0] + p3[0]) / 2                                 # the 45 degree line through the middle of the gap: y = x + g
y1 = round((p2[1] + p3[1]) / 2 - 0.9, 3)
lay("BR IN1", B, w, (-17.907, -15.41), (-17.907 + (-15.41 - y1), y1), (y1 - g, y1), (-13.91 - g, -13.91), (-10.307, -13.91))
# VAC_CONTROL's via 0.3 mm further from PHA2
cut_via("VAC_CONTROL", (-24.65, -6.0))
w = cut("VAC_CONTROL", B, (-24.63, -6.0), (-21.17, -9.46), (-21.17, -12.86))
cut("VAC_CONTROL", IN2, (-24.63, -6.0), (-24.63, -4.87), (-31.05, 1.55))
lay("VAC_CONTROL", IN2, w, (-31.05, 1.55), (-24.95, -4.55), (-24.95, -6.0))
lay_via("VAC_CONTROL", (-24.95, -6.0))
lay("VAC_CONTROL", B, w, (-24.95, -6.0), (-24.95, -6.13), (-21.17, -9.91), (-21.17, -12.86))
# VAC_TACH stays on In2 past CN9; its short bottom piece ends above PHA1's and PHB1's lane
cut_via("VAC_TACH", (-19.1, 4.0), (-19.85, 11.3))
w = cut("VAC_TACH", B, (-19.85, 11.3), (-19.85, 10.35), (-19.1, 9.6), (-19.1, 4.0))
cut("VAC_TACH", IN2, (-25.15, 20.2), (-19.85, 14.9), (-19.85, 11.3))
cut("VAC_TACH", IN2, (-19.1, 4.0), (-22.975, 0.125), (-22.975, -6.0), (-22.975, -17.125))
lay("VAC_TACH", IN2, w, (-25.15, 20.2), (-20.15, 15.2), (-20.15, 12.9))
lay_via("VAC_TACH", (-20.15, 12.9), (-18.2, 7.7))
lay("VAC_TACH", B, w, (-20.15, 12.9), (-20.15, 9.35), (-18.5, 7.7), (-18.2, 7.7))
lay("VAC_TACH", IN2, w, (-18.2, 7.7), (-18.6, 7.7), (-23.55, 2.75), (-23.55, -7.425), (-22.975, -8.0), (-22.975, -17.125))
for t in b.GetDrawings():                                                     # the names of the belt motors that U3 and U2 drive
    if t.GetClass() == "PCB_TEXT" and t.GetLayer() == pcbnew.F_SilkS and t.GetText() in ("TR", "BR"):
        t.SetPosition(V({"TR": (-22.3, -8.2), "BR": (-22.4, -11.4)}[t.GetText()]))

# ---------------------------------------------------------------- 4. the signals at U3 and U2 (tools/octoroute.py)
if not STAGE_A:
    sys.path.insert(0, os.path.dirname(ROUTES))
    import octoroute
    for r in json.load(open(ROUTES))["results"]:
        octoroute.put(b, r, KEEP)

pcbnew.ZONE_FILLER(b).Fill(b.Zones())
shutil.copy2(PRO, PRO + ".keep")
pcbnew.SaveBoard(PCB, b)
shutil.move(PRO + ".keep", PRO)
print("saved")
sys.stdout.flush()
os._exit(0)
