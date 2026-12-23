# v1.2_connectors.py <board dir> [--dry]: the edge connectors of the four arms moved in by 1 mm and evenly spaced,
# after tools/v1.2_fantach.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on the copper it changes,
# so it does not run twice.
#
# The eight JST PA connectors (CN1-CN8, bottom side) stood out past the board edge.  Each one moves in from the edge by
# 0.95-1.27 mm, so that the pin rows line up:
#   - on the round edge (CN5 / CN1, CN7 / CN2) every pin row is 30.6 mm from the centre, square to the edge, at 54.0 and
#     34.4 degrees from horizontal;
#   - on the straight 15-degree edges (CN6 / CN8, CN3 / CN4) every pin row is 3.8 mm in from the edge (3.4 on the round
#     one, whose curve takes the plugs' corners further in);
#   - each arm's motor and encoder plugs stay a pair, 2.5 mm apart at the pin row on all four arms, and left mirrors
#     right.
# Their labels stay where they were, just outside the board outline (not printed).
# What had to make room (everything else stays):
#   - U5, U2, U3 pin 7 (GND): the stub and via under the motor plug go; pin 7 ties straight to the exposed pad and its
#     eight vias instead.  U4's stays.
#   - U2 moves in 0.4 mm and U3 0.3 mm, so that their pin 7 stays 0.4 mm from the motor plug's pads (as far as those
#     pads are from each other: they are soldered from the top, right next to the drivers).  The nets beside them move
#     over: VAC_CONTROL (B.Cu), VAC_TACH (In2), BR IN2, U3's 3V3 via, and the bend of PHA2 (B.Cu) by 0.4 mm.
#   - C162 (U4's VM cap, bottom) was where CN6 goes: it moves to CN6's inner side, outside the r27 contact circle.  BL
#     IN2's via beside it slides 0.7 mm along its own track.
#   - SCL0-3 and SDA0-3 end at the new pads, 45/90 only; SCL0's via slides 0.5 mm along its In1 run; BEAMBREAK's run
#     past CN4 moves 0.25 mm.
#   - BR and TR OUT1 / OUT2 pours are redrawn round the moved pads (the track fragments that bridged TR's go).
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
F, B, IN1, IN2 = pcbnew.F_Cu, pcbnew.B_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def P(v):
    return (TO(v.x), TO(v.y))


def near(p, q, tol=0.006):
    return math.dist(p, q) <= tol


# ---- frames: N points out through the board edge, T along it (towards +y); y is down
class Frame:
    def __init__(self, side, deg):
        a = math.radians(deg)
        self.N = (side * math.cos(a), -math.sin(a))
        self.T = (side * math.sin(a), math.cos(a))
        self.rot = side * (90 + deg)

    def xy(self, d, t=0.0):
        return (d * self.N[0] + t * self.T[0], d * self.N[1] + t * self.T[1])

    def dt(self, p):
        return (p[0] * self.N[0] + p[1] * self.N[1], p[0] * self.T[0] + p[1] * self.T[1])


R_ARC, A_MOTOR, A_ENC = 30.6, 34.4, 54.0             # round edge: pin-row radius, angles
D_STR, T_MOTOR, T_ENC = 30.2, 6.8432, 17.3432        # straight edges: pin-row setback, positions along the edge
#   T_ENC puts CN8's SCL2 pad exactly on SCL2's own 45-degree run

fp = b.FindFootprintByReference


def pad(ref, num):
    return next(p for p in fp(ref).Pads() if p.GetNumber() == str(num))


def pos(ref, num):
    return P(pad(ref, num).GetPosition())


def put(ref, was, new, rot, was_rot):
    f = fp(ref)
    assert near(P(f.GetPosition()), was), "%s is at %s, not %s" % (ref, P(f.GetPosition()), was)
    assert abs(f.GetOrientationDegrees() - was_rot) < 0.01, "%s rot %s" % (ref, f.GetOrientationDegrees())
    label = P(f.Reference().GetPosition())
    f.SetPosition(V(new))
    f.SetOrientationDegrees(rot)
    if ref.startswith("CN"):        # their labels sit just outside the board outline (not printed): leave them there
        f.Reference().SetPosition(V(label))
    print("  %-4s (%8.3f, %8.3f) %7.1f -> (%8.3f, %8.3f) %7.1f   moved %.2f mm" % ((ref,) + was + (was_rot,) + new + (rot, math.dist(was, new))))


def track(net, layer, a, c):
    """the one track of net on layer between a and c (either way round)"""
    hit = [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and t.GetNetname() == net and t.GetLayer() == layer
           and ((near(P(t.GetStart()), a) and near(P(t.GetEnd()), c)) or (near(P(t.GetStart()), c) and near(P(t.GetEnd()), a)))]
    assert len(hit) == 1, "%s %s %s-%s: %d tracks" % (net, b.GetLayerName(layer), a, c, len(hit))
    return hit[0]


def cut(net, layer, *pts):
    """removes the run of tracks through pts; returns its width"""
    w = None
    for a, c in zip(pts, pts[1:]):
        t = track(net, layer, a, c)
        w = TO(t.GetWidth())
        b.Remove(t)
        KEEP.append(t)
    return w


def lay(net, layer, w, *pts):
    for a, c in zip(pts, pts[1:]):
        if math.dist(a, c) < 1e-4:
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


def via(net, at):
    hit = [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == net and near(P(t.GetPosition()), at)]
    assert len(hit) == 1, "%s via at %s: %d" % (net, at, len(hit))
    return hit[0]


def move_via(net, at, to):
    via(net, at).SetPosition(V(to))


def drop_via(net, at):
    v = via(net, at)
    b.Remove(v)
    KEEP.append(v)


def reshape(net, name, layer, first, pts):
    """gives the zone (or, with net None, the rule area called name) whose first corner is `first` a new outline"""
    hit = [z for z in b.Zones() if z.GetLayerSet().Contains(layer) and near(P(z.Outline().Outline(0).CPoint(0)), first)
           and (z.GetNetname() == net if net else (z.GetIsRuleArea() and z.GetZoneName() == name))]
    assert len(hit) == 1, "%s %s: %d zones" % (net, name, len(hit))
    o = hit[0].Outline()
    o.RemoveAllContours()
    o.NewOutline()
    for p in pts:
        o.Append(MM(round(p[0], 3)), MM(round(p[1], 3)))
    hit[0].HatchBorder()


def r3(p):
    return (round(p[0], 3), round(p[1], 3))


# ---- 1. the connectors
print("connectors")
arc = {s: (Frame(s, A_MOTOR), Frame(s, A_ENC)) for s in (1, -1)}
strt = {s: Frame(s, 15.0) for s in (1, -1)}
for ref, was, was_rot, new, rot in (
        ("CN1", (26.0, -18.0), 125.0, arc[1][0].xy(R_ARC), arc[1][0].rot),
        ("CN5", (18.808133, -25.731637), 140.0, arc[1][1].xy(R_ARC), arc[1][1].rot),
        ("CN2", (-26.0, -18.0), -125.0, arc[-1][0].xy(R_ARC), arc[-1][0].rot),
        ("CN7", (-18.738133, -25.411637), -140.0, arc[-1][1].xy(R_ARC), arc[-1][1].rot),
        ("CN6", (32.0, -1.5), 105.0, strt[1].xy(D_STR, T_MOTOR), 105.0),
        ("CN8", (34.493543, 8.102223), 105.0, strt[1].xy(D_STR, T_ENC), 105.0),
        ("CN3", (-32.0, -1.5), -105.0, strt[-1].xy(D_STR, T_MOTOR), -105.0),
        ("CN4", (-34.393543, 8.022223), -105.0, strt[-1].xy(D_STR, T_ENC), -105.0)):
    put(ref, was, r3(new), rot, was_rot)

# ---- 2. bottom left arm: CN1, CN5, U5
print("BL")
cut("GND", F, (23.574, -15.785), (24.599, -16.810))
drop_via("GND", (24.599, -16.810))
q = r3(pos("U5", 7))
lay("GND", F, 0.5, q, (q[0] - 0.974, q[1] + 0.974))
q = r3(pos("CN5", 2))
w = cut("SCL3", B, (18.042, -20.358), (18.042, -26.374))
lay("SCL3", B, w, q, (q[0], -22.9), (18.0, -22.9 + 18.0 - q[0]), (18.0, -20.4))
q = r3(pos("CN5", 3))
w = cut("SDA3", B, (19.574, -13.815), (19.574, -25.089))
lay("SDA3", B, w, q, (q[0], -22.9), (19.574, -22.9 + 19.574 - q[0]), (19.574, -13.815))

# ---- 3. bottom right arm: CN2, CN7, U2 and C160's side of it
print("BR")
f35 = Frame(-1, 35.0)
X2 = 0.4
u2 = (-20.570, -16.560)
put("U2", u2, r3((u2[0] - X2 * f35.N[0], u2[1] - X2 * f35.N[1])), 145.0, 145.0)
cut("GND", F, (-23.033, -17.510), (-24.059, -18.535))
drop_via("GND", (-24.059, -18.535))
q = r3(pos("U2", 7))
lay("GND", F, 0.5, q, (q[0] + 0.974, q[1] + 0.974))
q = r3(pos("U2", 4))
w = cut("3V3", F, (-17.378, -16.651), (-17.053, -17.436))
lay("3V3", F, w, (-17.053, q[1]), (-17.053, -17.436))
w = cut("VCC", F, (-21.577, -19.590), (-21.251, -19.916), (-21.251, -20.376))
lay("VCC", F, w, (-21.251, r3(pos("U2", 5))[1]), (-21.251, -20.376))
q = r3(pos("U2", 2))
w = cut("BR IN2", F, (-18.835, -14.570), (-15.665, -14.570), (-15.135, -15.100))
lay("BR IN2", F, w, q, (-15.135 - (q[1] + 15.100), q[1]), (-15.135, -15.100))
# VAC_CONTROL past U2's exposed pad and BR IN1's via
w = cut("VAC_CONTROL", B, (-14.070, -29.310), (-14.070, -21.910), (-18.370, -17.610), (-18.370, -15.760), (-21.170, -12.960), (-21.170, -9.460),
        (-24.970, -5.660), (-24.970, -0.360), (-25.620, 0.290), (-25.620, 2.390), (-27.820, 4.590))
lay("VAC_CONTROL", B, w, (-14.070, -29.310), (-14.070, -21.480), (-18.030, -17.520), (-18.030, -16.000), (-21.170, -12.860), (-21.170, -9.460),
    (-24.690, -5.940), (-24.690, -0.360), (-25.280, 0.230), (-25.280, 2.050), (-27.820, 4.590))
# SCL0, SDA0
w = cut("SCL0", F, (-19.504, -24.769), (-15.885, -21.150), (-14.000, -21.150))
w1 = cut("SCL0", IN1, (-14.000, -21.250), (-13.900, -21.350), (-2.250, -21.350))
move_via("SCL0", (-14.000, -21.150), (-13.500, -21.350))
q = r3(pos("CN7", 2))
lay("SCL0", F, w, q, (q[0] + (-21.350 - q[1]), -21.350), (-13.500, -21.350))
lay("SCL0", IN1, w1, (-13.500, -21.350), (-2.250, -21.350))
w = cut("SDA0", B, (-14.650, -23.250), (-17.454, -26.054))
q = r3(pos("CN7", 3))
lay("SDA0", B, w, q, (q[0] + (-23.250 - q[1]), -23.250), (-14.650, -23.250))
# VAC_TACH on In2: round CN7's 3V3 pad, then past U3's vias
w = cut("VAC_TACH", IN2, (-14.975, -28.759), (-14.975, -25.750), (-22.975, -17.750), (-22.975, -0.950), (-26.675, 2.750), (-26.725, 2.750))
lay("VAC_TACH", IN2, w, (-14.975, -28.759), (-14.500, -28.284), (-14.500, -25.600), (-22.975, -17.125), (-22.975, -0.625), (-26.350, 2.750), (-26.725, 2.750))
# pours, in the driver's frame (distance out, distance along the edge)
edge = [(33.485, 0.32), (29.75, 0.32), (29.5, -0.35)]
out1 = edge + [(27.7, -1.75), (27.7, -3.1), (28.336, -5.965), (33.057, -5.556)]
out2 = edge + [(27.5, -0.35), (27.555, 0.0), (27.844, 4.917), (29.343, 4.819), (29.497, 4.927), (33.161, 4.464)]
reshape("BR OUT1", "", F, (-27.553, -19.030), [f35.xy(*p) for p in out1])
reshape("BR OUT2", "", F, (-25.629, -11.943), [f35.xy(*p) for p in out2])
reshape(None, "ISL_09", F, (-25.629, -11.943), [f35.xy(*p) for p in out2])

# ---- 4. top right arm: CN3, CN4, U3
print("TR")
f15 = strt[-1]
X3 = 0.3
u3 = (-26.671, -0.293)
put("U3", u3, r3((u3[0] - X3 * f15.N[0], u3[1] - X3 * f15.N[1])), 165.0, 165.0)
cut("GND", F, (-29.311, -0.343), (-30.761, -0.343))
drop_via("GND", (-30.761, -0.343))
q = r3(pos("U3", 7))
lay("GND", F, 0.5, q, (-27.6, q[1]))
w = cut("3V3", F, (-23.703, -1.470), (-24.143, -2.532))
move_via("3V3", (-24.143, -2.532), (-23.900, -2.650))
lay("3V3", F, w, (-23.900, -2.650), (-23.900, -1.525))
w = cut("PHA2", B, (-26.560, 14.500), (-24.300, 0.600), (-21.840, -4.350))
for a, c in (((-26.560, 14.500), (-23.900, 0.600)), ((-23.900, 0.600), (-21.840, -4.350))):     # any-angle, as it was
    t = pcbnew.PCB_TRACK(b)
    t.SetNet(b.FindNet("PHA2")); t.SetLayer(B); t.SetWidth(MM(w)); t.SetStart(V(a)); t.SetEnd(V(c))
    b.Add(t); KEEP.append(t)
w = cut("SDA1", IN2, (-11.809, 11.450), (-30.475, 11.450), (-34.135, 7.790))
q = r3(pos("CN4", 3))
lay("SDA1", IN2, w, (-11.809, 11.450), (q[0] + 11.450 - q[1], 11.450), q)
w = cut("SCL1", IN2, (-11.975, 11.850), (-31.500, 11.850), (-34.362, 8.988))
q = r3(pos("CN4", 2))
lay("SCL1", IN2, w, (-11.975, 11.850), (q[0] + 11.850 - q[1], 11.850), q)
w = cut("BEAMBREAK", B, (-30.050, 9.875), (-33.125, 12.950), (-35.525, 12.950))
move_via("BEAMBREAK", (-35.525, 12.950), (-35.525, 13.200))
lay("BEAMBREAK", B, w, (-30.050, 9.875), (-33.375, 13.200), (-35.525, 13.200))
w = cut("BEAMBREAK", F, (-35.400, 13.150), (-34.950, 13.600), (-34.950, 35.650))
lay("BEAMBREAK", F, w, (-35.525, 13.200), (-34.950, 13.775), (-34.950, 35.650))
cut("TR OUT1", F, (-29.700, -2.000), (-29.900, -2.000), (-30.000, -2.100), (-30.100, -2.100), (-30.500, -2.500))
cut("TR OUT2", F, (-30.300, 0.900), (-30.400, 1.000), (-30.500, 1.000))
edge = [(33.41, 6.843), (29.6, 6.843)]
out1 = edge + [(29.2, 6.55), (27.3, 6.45), (27.3, 5.3), (27.825, 4.948), (27.850, 2.042), (33.433, 2.783)]
out2 = edge + [(28.9, 7.9), (27.25, 8.0), (27.106, 11.502), (32.943, 11.408), (33.259, 11.493), (33.412, 10.92)]
reshape("TR OUT1", "", F, (-34.0, -2.2), [f15.xy(*p) for p in out1])
reshape("TR OUT2", "", F, (-35.1, 1.9), [f15.xy(*p) for p in out2])

# ---- 5. top left arm: CN6, CN8, C162
print("TL")
g15 = strt[1]
put("C162", (28.6, 1.1), r3(g15.xy(26.55, 8.5)), -75.0, -90.0)
w = cut("GND", B, (28.600, 0.400), (26.403, 0.324))
q = r3(pos("C162", 1))
lay("GND", B, w, q, (q[0] - (q[1] - 0.324), 0.324), (26.403, 0.324))
q = r3(pos("C162", 2))
lay("VCC", B, 0.5, q, (28.901 - (q[1] - 1.827), q[1]), (28.901, 1.827))
move_via("BL IN2", (27.800, 2.600), (28.300, 3.100))
w = cut("BL IN2", F, (27.800, 2.600), (29.400, 4.200))
lay("BL IN2", F, w, (28.300, 3.100), (29.400, 4.200))
lay("BL IN2", IN2, w, (27.800, 2.600), (28.300, 3.100))
w = cut("SCL2", B, (18.271, 23.100), (34.235, 7.136))
lay("SCL2", B, w, (18.271, 23.100), r3(pos("CN8", 2)))
w = cut("SDA2", B, (18.050, 24.350), (33.332, 9.068), (34.752, 9.068))
q = r3(pos("CN8", 3))
lay("SDA2", B, w, (18.050, 24.350), (18.050 + 24.350 - q[1], q[1]), q)

# ---- 6. refill, save (pcbnew rewrites the project file on save: put it back)
if not DRY:
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    shutil.copy2(PRO, PRO + ".keep")
    pcbnew.SaveBoard(PCB, b)
    shutil.move(PRO + ".keep", PRO)
    print("saved")
