# v1.2_motor_room.py <board dir> [--stage-a]: room for the two front motors to swing, after tools/v1.2_front_tab.py and
# tools/v1.2_motor_room_sch.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on what it changes, so it
# does not run twice.
#
# Each front motor (radius 14.5) turns round the spindle on a 49.6 mm circle.  Before, the board stopped it: at the back
# at 85 degrees (from straight ahead) on the right and 93 on the left, at the front at 34 and 32.  The outline now
# follows the motor's path with 1.1 mm of air, from 30.5 to 110 degrees, on both sides: that is as far as the board
# decides anything, because at the front the vacuum fan's shroud stops the motor at 31.
#
# What had to give way:
#   - the XT60 and the fan connector stand behind each other on a tab 19.4 mm wide instead of side by side on 26.4 mm;
#     Q1, D3, C16, C166 and R180 are arranged round them;
#   - CN4 and CN8 (encoders) come in to the same 30.6 mm circle as CN1, CN2, CN5 and CN7;
#   - USB1 is an upright socket, 10 mm further in, with its resistors and capacitors round it;
#   - C60 moves between U2 and U3, C10 and C74 move in, SW1, LED4 and R175 move back, FID1 and FID2 get new places;
#   - a VCC pour with nine vias by CN4 that no part used is gone.
# The signals round both pockets were routed again with tools/octoroute.py; v1.2_motor_room_routes.json holds the result.
import json
import math
import os
import re
import shutil
import sys

import pcbnew

TO, MM = pcbnew.ToMM, pcbnew.FromMM
D = sys.argv[1].rstrip("/")
STAGE_A = "--stage-a" in sys.argv                    # stop before the routed signals (for octoroute.py)
PCB = os.path.join(D, "Unified Control Board.kicad_pcb")
PRO = os.path.join(D, "Unified Control Board.kicad_pro")
ROUTES = os.path.join(os.path.dirname(os.path.abspath(__file__)), "v1.2_motor_room_routes.json")
b = pcbnew.LoadBoard(PCB)
KEEP = []           # removed items must stay referenced, or pcbnew crashes
F, B, IN1, IN2 = pcbnew.F_Cu, pcbnew.B_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu
LAYER = {"F": F, "I1": IN1, "I2": IN2, "B": B}


def V(p):
    return pcbnew.VECTOR2I(MM(round(p[0], 6)), MM(round(p[1], 6)))


def P(v):
    return (TO(v.x), TO(v.y))


def near(p, q, tol=0.006):
    return math.dist(p, q) <= tol


fp = b.FindFootprintByReference


def pos(ref, num):
    p = P(next(p for p in fp(ref).Pads() if p.GetNumber() == str(num)).GetPosition())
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
    print("  %-4s (%8.3f, %8.3f) %6.1f -> (%8.3f, %8.3f) %6.1f   moved %5.2f mm" % ((ref,) + was + (was_rot,) + tuple(new) + (rot, math.dist(was, new))))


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


def named_zone(name):
    hit = [z for z in b.Zones() if z.GetZoneName() == name]
    assert len(hit) == 1, name
    return hit[0]


def reshape(was, name, pts):
    """gives the zone or rule area called name the outline pts; checks the old one's first corner"""
    z = named_zone(name)
    assert near(P(z.Outline().Outline(0).CPoint(0)), was), (name, P(z.Outline().Outline(0).CPoint(0)))
    o = z.Outline()
    o.RemoveAllContours()
    o.NewOutline()
    for p in pts:
        o.Append(MM(p[0]), MM(p[1]))
    z.HatchBorder()
    return z


# ---------------------------------------------------------------- 1. the outline (CAD values; y up there, down here)
R_PATH, R_ROOM, A_FRONT, A_BACK = 49.6, 15.6, 30.5, 110.0       # the motor's path: circle, half width, first and last angle
TAB_X, TAB_Y, TAB_R = 9.7, 45.1, 2.0
edge = [d for d in b.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts and d.GetShape() == pcbnew.SHAPE_T_POLY
        and d.GetPolyShape().OutlineCount()]
edge = max(edge, key=lambda d: d.GetPolyShape().BBox().GetWidth())
line = edge.GetPolyShape().Outline(0)
old = [line.CPoint(i) for i in range(line.PointCount())]
assert len(old) == 134 and near(P(old[17]), (50.7903, 57.8736), 0.001) and near(P(old[49]), (-50.7903, 57.8736), 0.001), (P(old[17]), P(old[49]))
assert near(P(old[16]), (32.9318, -8.4554), 0.001) and near(P(old[50]), (-32.9318, -8.4554), 0.001), (P(old[16]), P(old[50]))
back = old[17:50]                                    # the round back edge stays, point for point


def on(r, a):
    """the point at radius r, a degrees to the right of straight ahead"""
    return (r * math.sin(math.radians(a)), -r * math.cos(math.radians(a)))


def arc(c, p, q, step=3.0, cw=True):
    """points on the circle round c from p to q, without p; cw as seen on the screen"""
    r = (math.dist(c, p) + math.dist(c, q)) / 2
    a0, a1 = (math.degrees(math.atan2(k[1] - c[1], k[0] - c[0])) for k in (p, q))
    if cw:
        a1 += 360 * math.ceil((a0 - a1) / 360)
    else:
        a1 -= 360 * math.ceil((a1 - a0) / 360)
    n = max(1, math.ceil(abs(a1 - a0) / step))
    return [(c[0] + r * math.cos(math.radians(a0 + (a1 - a0) * k / n)), c[1] + r * math.sin(math.radians(a0 + (a1 - a0) * k / n))) for k in range(1, n + 1)]


front_c, back_c = on(R_PATH, A_FRONT), on(R_PATH, A_BACK)       # the slot's end circles
neck = (TAB_X, front_c[1] + math.sqrt(R_ROOM ** 2 - (front_c[0] - TAB_X) ** 2))        # tab side meets the front one
s0, s1 = P(old[16]), P(old[17])                      # the straight side: where it leaves the back one
ux, uy = (s1[0] - s0[0]) / math.dist(s0, s1), (s1[1] - s0[1]) / math.dist(s0, s1)
k = (back_c[0] - s0[0]) * ux + (back_c[1] - s0[1]) * uy
h = abs((back_c[0] - s0[0]) * uy - (back_c[1] - s0[1]) * ux)
k += math.sqrt(R_ROOM ** 2 - h ** 2)
side = (s0[0] + k * ux, s0[1] + k * uy)
r_in = R_PATH - R_ROOM
right = [(TAB_X - TAB_R, -TAB_Y)] + arc((TAB_X - TAB_R, -(TAB_Y - TAB_R)), (TAB_X - TAB_R, -TAB_Y), (TAB_X, -(TAB_Y - TAB_R)))
right += [neck] + arc(front_c, neck, on(r_in, A_FRONT), cw=False)
right += arc((0, 0), on(r_in, A_FRONT), on(r_in, A_BACK)) + arc(back_c, on(r_in, A_BACK), side, cw=False)
new = pcbnew.SHAPE_POLY_SET()
new.NewOutline()
for p in right:
    new.Append(V(p))
for q in back:
    new.Append(q.x, q.y)
for p in reversed(right):
    new.Append(V((-p[0], p[1])))
edge.SetPolyShape(new)
print("outline: %d points kept, %d new; pocket: round edge r %.1f from %.1f to %.1f degrees, side starts at (%.3f, %.3f)" % (
    len(back), 2 * len(right), r_in, A_FRONT, A_BACK, side[0], side[1]))

# ---------------------------------------------------------------- 2. the parts
print("parts")


def spot(r, a):
    return tuple(round(v, 3) for v in on(r, a))


put("U1", (3.6, -39.23), 0.0, (0.0, -41.3), 0.0)
put("CN10", (-7.25, -39.04), 90.0, (-8.3, -32.15), 180.0)       # position = pin 1; the latch faces the middle of the board
put("D3", (-3.5, -31.5), 180.0, (-1.9, -33.4), 180.0)
put("Q1", (6.5, -31.6), 180.0, (6.95, -31.6), -90.0)
# the fan connector's peg comes up beside D3's corner: the courtyard follows D3's body and leads instead of a box round both
d3 = fp("D3")
for g in list(d3.GraphicalItems()):
    if g.GetLayer() == pcbnew.F_CrtYd:
        d3.Remove(g)
        KEEP.append(g)
g = pcbnew.PCB_SHAPE(d3, pcbnew.SHAPE_T_POLY)
g.SetLayer(pcbnew.F_CrtYd)
g.SetWidth(MM(0.05))
g.SetFilled(False)
c = P(d3.GetPosition())
bx, by, lx, ly = 3.98, 3.24, 5.2, 1.65                # half sizes: body and leads (half the pads' width), with 0.12 to 0.25 of air
plus = [(-bx, -by), (bx, -by), (bx, -ly), (lx, -ly), (lx, ly), (bx, ly), (bx, by), (-bx, by), (-bx, ly), (-lx, ly), (-lx, -ly), (-bx, -ly)]
g.SetPolyPoints([V((c[0] - x, c[1] - y)) for x, y in plus])       # D3 is turned by 180 degrees
d3.Add(g)
KEEP.append(g)
LIB = os.path.join(D, "ProPrj_Dri-easyedapro.pretty", "SMC_L7.1-W6.2-LS8.1-R-RD.kicad_mod")       # and the same in the library
s = open(LIB, encoding="utf-8").read()
s, k = re.subn(r"\(fp_rect(\s+)\(start -5\.2 -3\.257433\)\s+\(end 5\.2 3\.228\)", lambda m: "(fp_poly%s(pts %s)" % (m.group(1), " ".join("(xy %g %g)" % q for q in plus)), s)
assert k == 1
open(LIB, "w", encoding="utf-8").write(s)
put("C16", (-11.399, -30.063), 3.0, (1.4, -33.2), -90.0)
put("C166", (-11.754, -33.0), 0.0, (-10.5, -34.5), 90.0)
put("R180", (-10.647, -31.027), 0.0, (-8.3, -34.5), 90.0)
A_ENC = 108.2                                        # CN3 and CN6 stay where they are, at 87.8 degrees
for s, ref in ((-1, "CN4"), (1, "CN8")):
    x, y = spot(30.6, A_ENC)
    put(ref, (s * 33.660, 8.936), s * 105.0, (s * x, y), s * (180 - A_ENC))
put("C60", (-34.97, 19.39), 0.0, (-28.2, -9.2), -90.0)
put("C10", (-27.075, 20.43), -90.0, (-25.0, 21.0), -90.0)
put("C74", (-34.25, 28.5), 0.0, (-29.2, 29.9), -90.0)
put("LED4", (-38.6, 31.6), 0.0, (-38.6, 32.3), 0.0)
put("R175", (-36.0, 31.6), 0.0, (-36.0, 32.3), 0.0)
put("SW1", (41.908, 31.859), 105.0, (43.073, 36.206), 105.0)
put("FID1", (-28.0, -9.0), fp("FID1").GetOrientationDegrees(), (-27.1, 4.5), fp("FID1").GetOrientationDegrees())     # C60 stands here now
put("FID2", (31.0, 11.0), fp("FID2").GetOrientationDegrees(), (29.8, -8.7), fp("FID2").GetOrientationDegrees())      # off the new edge
put("FID5", (-2.0, -30.0), 0.0, (-1.8, -30.0), 0.0)             # out of the fan connector's courtyard

# USB1: the new footprint in the old one's place in the netlist
NAME = "USB_C_Receptacle_G-Switch_GT-USB-7051A"
o = fp("USB1")
assert o.GetFPIDAsString() == "MaslowMerged:USB-C-SMD_KH-TYPE-C-16P"
nets = {p.GetNumber(): p.GetNetname() for p in o.Pads() if p.GetNumber()}
n = pcbnew.FootprintLoad(os.path.join(D, "MaslowMerged.pretty"), NAME)
n.SetParent(b)
n.SetFPID(pcbnew.LIB_ID("MaslowMerged", NAME))
n.SetPosition(V((30.2, 28.0)))
n.SetOrientationDegrees(90.0)
n.SetReference("USB1")
n.SetValue("GT-USB-7051A")
n.SetPath(o.GetPath())
n.SetSheetname(o.GetSheetname())
n.SetSheetfile(o.GetSheetfile())
for key, v in (("Datasheet", "https://datasheet.lcsc.com/lcsc/2108072030_G-Switch-GT-USB-7051A_C2843970.pdf"),
               ("Description", "USB-C 2.0 socket, 16 pins, upright (plug goes in from above), 10.5 mm tall"),
               ("MPN", "GT-USB-7051A"), ("Manufacturer", "G-Switch"), ("Supplier Part", "C2843970"), ("Supplier", "LCSC")):
    n.SetField(key, v)
for t in n.GetFields():
    if t.GetName() != "KiLib_Generator":
        t.SetVisible(False)
        t.SetLayer(pcbnew.F_Fab)
        t.SetPosition(n.GetPosition())
        t.SetTextAngleDegrees(0)
for p in n.Pads():
    if p.GetNumber():
        p.SetNet(b.FindNet(nets[p.GetNumber()]))
b.Remove(o)
KEEP.append(o)
b.Add(n)
KEEP.append(n)
print("  USB1 KH-TYPE-C-16P (35.859, 20.652) -> GT-USB-7051A (30.2, 28.0), upright")
put("R13", (30.882, 20.212), 15.0, (33.95, 28.6), 90.0)
put("C25", (30.8, 23.6), 15.0, (36.65, 33.1), 0.0)
put("C24", (30.3, 21.9), 15.0, (40.3, 33.3), 180.0)
r8 = fp("R8")
assert near(P(r8.GetPosition()), (31.5, 24.8))
r8.Flip(r8.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
r8.SetPosition(V((27.6, 29.2)))
r8.SetOrientationDegrees(0.0)
print("  R8   to the bottom side, (27.6, 29.2); its CC1 pad at %s" % (pos("R8", 2),))

# ---------------------------------------------------------------- 3. the front: input power and the fan's two signals
print("copper")
# VIN_RAW: from the XT60's + pad straight to Q1's source; a via beside the source feeds the gate circuit on the bottom
vin = [(0.6, -44.5), (8.9, -44.5), (8.9, -38.6), (8.2, -37.9), (8.2, -35.2), (0.6, -35.2)]
reshape((4.6, -42.5), "VIN_RAW Q1 source", vin)
reshape((4.6, -42.5), "ISL_06", vin)
w = cut("VIN_RAW", F, (8.3, -23.5), (10.1, -25.3), (10.1, -33.0), (10.6, -33.5))
cut("VIN_RAW", B, (8.3, -23.1), (8.3, -23.5))
cut_via("VIN_RAW", (8.3, -23.5))
lay_via("VIN_RAW", (3.4, -35.75))
lay("VIN_RAW", B, w, (3.4, -35.75), (3.4, -24.6))
# VCC behind Q1: D3 and the tab on one pour, nine vias in the tab as before, clear of C18's pads on the bottom
vcc = [(-0.4, -34.9), (9.75, -34.9), (9.95, -34.7), (9.95, -26.9), (3.4, -26.9), (3.4, -30.8), (-0.4, -30.8)]
reshape((1.74, -34.8), "VCC Q1 tab", vcc)
reshape((1.74, -34.8), "ISL_13", vcc)
cut_via("VCC", *[(x, y) for x in (3.24, 5.24, 7.24) for y in (-33.3, -31.6, -29.9)])
lay_via("VCC", *[(x, y) for x in (5.15, 6.95, 8.75) for y in (-32.7, -31.2, -28.5)])
for x in (5.15, 6.95):
    lay("VCC", B, 1.0, (x, -31.2), (x, -28.5))
cut_via("VCC", (-10.7, -30.1))                       # C16's old one
lay_via("VCC", (1.4, -31.4))
lay("VCC", B, 0.5, (1.4, -31.4), pos("C16", 2))
# the gate
w = cut("SS_GATE", F, (11.7, -29.3), (11.7, -25.1), (9.9, -23.3))
q = pos("Q1", 1)
lay("SS_GATE", F, w, (q[0], q[1] + 0.64), (10.4, q[1] + 0.64 + 10.4 - q[0]), (10.4, -23.8), (9.9, -23.3))
# GND: C16's and R180's old stubs go; D3, C18, C166 and R180 get vias
cut("GND", B, (-12.098, -30.027), (-12.098, -28.754), (-11.554, -28.754), (-11.5, -28.7))
cut("GND", F, (-10.137, -31.027), (-9.417, -31.027))
cut("GND", F, (-11.274, -33.0), (-11.274, -33.9))
cut_via("GND", (-9.417, -31.027), (-11.274, -33.9), (9.5, -30.2))
lay_via("GND", (-9.4, -35.3), (11.6, -31.3))
c, r = pos("C166", 2), pos("R180", 2)
lay("GND", F, 0.3, c, (-9.4 - (c[1] + 35.3), c[1]), (-9.4, -35.3))
lay("GND", F, 0.3, r, (-9.4 + (r[1] + 35.3), r[1]), (-9.4, -35.3))
for x in (-5.9, -4.7, -3.5):
    lay_via("GND", (x, -35.7))
    lay("GND", F, 0.8, (x, -35.7), (x, -34.3))
# the fan's PWM and tach
cut("VAC_CONTROL", F, (-11.157, -31.027), (-11.755, -31.625))
w = cut("VAC_CONTROL", B, (-7.25, -39.04), (-7.25, -36.13), (-11.755, -31.625), (-14.07, -29.31))
cut_via("VAC_CONTROL", (-11.755, -31.625))
q = pos("CN10", 1)
mid = q[1] + 1.25                                    # between the two rows of pins
lay("VAC_CONTROL", B, w, q, (q[0] - 1.25, mid), (-14.07 + (mid + 29.31) * -1, mid), (-14.07, -29.31))
lay("VAC_CONTROL", F, w, q, pos("R180", 1))
w = cut("VAC_TACH", F, (-12.234, -30.228), (-12.234, -33.0), (-12.234, -39.29), (-11.234, -40.29), (-8.5, -40.29), (-7.25, -41.54))
q, c = pos("CN10", 3), pos("C166", 1)
lay("VAC_TACH", F, w, (-12.234, -30.228), (-12.234, q[1] + (q[0] + 12.234)), q, (q[0], c[1] + (c[0] - q[0]) * -1 * -1), c)

# ---------------------------------------------------------------- 4. the left side: phase rails, C10, C74, LED4
cut("PHC1", F, (-31.45, 45.9), (-31.45, 14.25), (-29.25, 12.05), (-27.85, 12.05), (-25.3, 9.5), (-25.3, 6.6))
lay("PHC1", F, 1.4, (-31.45, 45.9), (-31.45, 24.4), (-29.8, 22.75), (-29.8, 16.95), (-25.3, 12.45), (-25.3, 6.6))
cut("PHB1", F, (-29.76, 44.2), (-29.76, 14.95), (-23.6, 14.95), (-23.6, 7.5))
lay("PHB1", F, 1.4, (-29.76, 44.2), (-29.76, 25.11), (-28.1, 23.45), (-28.1, 17.65), (-23.6, 13.15), (-23.6, 7.5))
cut("PHA2", B, (-26.56, 28.9), (-26.56, 14.5), (-23.9, 0.6))        # leans over a little earlier, clear of CN4
for q in (((-26.56, 28.9), (-26.56, 15.8)), ((-26.56, 15.8), (-23.9, 0.6))):
    t = pcbnew.PCB_TRACK(b)
    t.SetNet(b.FindNet("PHA2"))
    t.SetLayer(B)
    t.SetWidth(MM(1.4))
    t.SetStart(V(q[0]))
    t.SetEnd(V(q[1]))
    b.Add(t)
    KEEP.append(t)
cut("VCC", F, (-27.075, 17.76), (-28.225, 17.76))    # C10
cut_via("VCC", (-28.225, 17.76))
cut_via("GND", (-28.3, 22.8))
lay_via("VCC", (-23.7, 17.6))
lay("VCC", F, 0.5, (-25.0, 17.6), (-23.7, 17.6))
lay_via("GND", (-23.9, 21.2))
lay("GND", F, 0.5, (-25.0, 22.3), (-23.9, 21.2))
cut_via("VCC", (-36.55, 28.5))                       # C74: its VCC pad on a pour of its own with four vias
vias = [(-32.8, 26.4), (-32.8, 27.4), (-32.8, 28.4), (-33.8, 28.4)]
lay_via("VCC", *vias)
z = pcbnew.ZONE(b)
z.SetLayer(B)
z.SetNet(b.FindNet("VCC"))
z.SetZoneName("VCC C74")
z.SetAssignedPriority(10)
z.SetLocalClearance(MM(0.2))
z.SetMinThickness(MM(0.2))
z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL)
z.Outline().NewOutline()
for p in ((-30.2, 23.0), (-28.2, 23.0), (-28.2, 29.0), (-34.3, 29.0), (-34.3, 27.9), (-33.3, 26.9), (-33.3, 25.9), (-30.2, 25.9)):
    z.Outline().Append(MM(p[0]), MM(p[1]))
b.Add(z)
KEEP.append(z)
w = cut("LED_A", F, (-35.6, 31.6), (-36.2, 31.0), (-37.2, 31.0), (-37.8, 31.6))
lay("LED_A", F, w, (-35.6, 32.3), (-36.2, 31.7), (-37.2, 31.7), (-37.8, 32.3))
w = cut("SPINDLE_LED", F, (-36.5, 31.6), (-35.6, 32.5))
lay("SPINDLE_LED", F, w, (-36.5, 32.3), (-35.6, 33.2))
find_via("SPINDLE_LED", (-35.6, 32.5)).SetPosition(V((-35.6, 33.2)))
w = cut("SPINDLE_LED", B, (-35.6, 32.5), (-34.6, 33.5), (-34.6, 41.3))
lay("SPINDLE_LED", B, w, (-35.6, 33.2), (-34.6, 34.2), (-34.6, 41.3))
find_via("GND", (-40.4, 31.6)).SetPosition(V((-40.4, 32.3)))
# a VCC pour with nine vias where CN4 now stands: no pad on it, a leftover of an older motor driver
z = [z for z in b.Zones() if z.GetNetname() == "VCC" and not z.GetIsRuleArea() and near(P(z.Outline().Outline(0).CPoint(0)), (-31.5, 7.0), 0.001)]
assert len(z) == 1 and z[0].GetAssignedPriority() == 12
for q in (z[0], named_zone("ISL_07")):
    b.Remove(q)
    KEEP.append(q)
cut_via("VCC", (-30.5, 5.7), (-30.3, 7.1), (-29.7, 5.5), (-30.0, 6.3), (-30.8, 6.5), (-30.2, 4.8), (-29.3, 6.1), (-29.5, 6.9), (-29.0, 4.9))

# ---------------------------------------------------------------- 5. the USB socket
for net in ("USBD+", "USBD-", "Net-(USB1-CC1)", "Net-(USB1-CC2)", "USB5V"):
    for t in list(b.GetTracks()):
        p = [P(v) for v in ((t.GetPosition(),) if t.GetClass() == "PCB_VIA" else (t.GetStart(), t.GetEnd()))]
        if t.GetNetname() == net and t.GetLayer() != IN1 and all(q[0] > 28 or (net == "USB5V" and q[0] > 24.39 and t.GetLayer() == B) for q in p) \
                and not (t.GetClass() == "PCB_VIA" and (near(p[0], (40.3, 37.0)) or near(p[0], (41.0, 40.07)))):
            b.Remove(t)
            KEEP.append(t)
usb = lambda n: pos("USB1", n)
# 5 V: both pairs of pads, a via between the rows for each, then 1 mm wide on the bottom to the old via
for a5, b5 in (("A4", "B9"), ("A9", "B4")):
    m = ((usb(a5)[0] + usb(b5)[0]) / 2, usb(a5)[1])
    lay("USB5V", F, 0.3, usb(a5), m, usb(b5))
    lay_via("USB5V", m)
lay("USB5V", B, 0.7, (30.2, usb("A4")[1]), (30.2, 26.74), (30.2, usb("A9")[1]))
lay("USB5V", B, 0.7, (30.2, 26.74), (27.0, 26.74), (24.4, 29.34), (24.4, 31.5))
# D+ crosses between the rows; D- passes under the socket on In2; both then run side by side round the pocket
k = usb("A6")[1] - usb("B6")[1]
lay("USBD+", F, 0.2, (30.2 - k / 2, usb("A6")[1]), (30.2 + k / 2, usb("B6")[1]))
lay("USBD+", F, 0.2, (31.2, 27.62), (31.43, 27.62), (31.98, 27.07), (32.87, 27.07), (33.05, 27.25), (33.05, 29.2), (33.65, 29.8), (35.3, 29.8),
    (39.6, 34.1), (41.0, 35.5), (41.0, 38.8))
lay("USBD+", F, 0.2, (39.6, 34.1), pos("C24", 2))
lay_via("USBD-", (28.75, 27.62), (31.65, 28.41))
lay("USBD-", F, 0.2, (29.3, 27.62), (28.75, 27.62))
lay("USBD-", IN2, 0.2, (28.75, 27.62), (29.54, 28.41), (31.65, 28.41))
lay("USBD-", F, 0.2, (31.1, 28.41), (31.65, 28.41), (31.65, 28.85), (31.85, 29.05), (32.4, 29.05), (33.5, 30.15), (35.15, 30.15), (37.725, 32.725),
    (40.3, 35.3), (40.3, 37.0))
lay("USBD-", F, 0.2, (37.725, 32.725), pos("C25", 2))
lay("Net-(USB1-CC1)", F, 0.2, (29.3, 29.2), (28.75, 29.2))
lay_via("Net-(USB1-CC1)", (28.75, 29.2))
lay("Net-(USB1-CC1)", B, 0.2, (28.75, 29.2), pos("R8", 2))
lay("Net-(USB1-CC2)", F, 0.15, (31.1, 26.83), (31.4, 26.83), (31.62, 26.61), (33.0, 26.61), (33.95, 27.56), (33.95, 28.1))
for a1, leg in (("A1", "1"), ("B12", "2"), ("A12", "3"), ("B1", "4")):
    y, x = usb(a1)[1], usb(leg)[0]
    lay("GND", F, 0.3, (x + (0.25 if x < 30.2 else -0.25), y), usb(a1))
lay("GND", F, 0.3, usb("4"), (usb("4")[0] - 0.9, usb("4")[1] - 0.9))        # a spoke, where the pour reaches the leg from one side only
z = pcbnew.ZONE(b)                                   # a sliver of the GND pour between a shell leg, R13's track and the edge
z.SetIsRuleArea(True)
z.SetLayer(F)
z.SetZoneName("USB1 shell: no sliver")
z.SetDoNotAllowZoneFills(True)
for off in (z.SetDoNotAllowTracks, z.SetDoNotAllowVias, z.SetDoNotAllowPads, z.SetDoNotAllowFootprints):
    off(False)
z.Outline().NewOutline()
for q in ((32.2, 25.95), (34.0, 25.7), (34.0, 26.7), (32.2, 26.7)):
    z.Outline().Append(MM(q[0]), MM(q[1]))
b.Add(z)
KEEP.append(z)
lay_via("GND", (35.1, pos("R13", 1)[1]), (41.9, 33.3))
lay("GND", F, 0.3, pos("R13", 1), (35.1, pos("R13", 1)[1]))
lay("GND", F, 0.5, pos("C24", 1), (41.9, 33.3))
cut_via("GND", (39.1, 30.4), (28.8, 22.7), (29.3, 24.4))        # now off the board, or in the signals' way round the socket

# ---------------------------------------------------------------- 6. the signals round the pockets (tools/octoroute.py)
if not STAGE_A:
    sys.path.insert(0, os.path.dirname(ROUTES))
    import octoroute
    for r in json.load(open(ROUTES))["results"]:
        octoroute.put(b, r, KEEP)

# ---------------------------------------------------------------- 7. the connectors' names, on the board again
for ref, x, y, a in (("U1", 6.8, -35.9, 0), ("CN1", 28.48, -14.59, 27), ("CN2", -27.5, -12.48, -24), ("CN3", -29.39, -4.94, -10),
                     ("CN4", -25.97, 16.18, 32), ("CN5", 12.91, -22.57, -30), ("CN6", 28.82, -5.83, 11), ("CN7", -15.64, -20.77, 37),
                     ("CN8", 24.84, 7.7, 73)):
    t = fp(ref).Reference()
    t.SetHorizJustify(pcbnew.GR_TEXT_H_ALIGN_CENTER)
    t.SetVertJustify(pcbnew.GR_TEXT_V_ALIGN_CENTER)
    t.SetPosition(V((x, y)))
    t.SetTextAngleDegrees(a)

tb = b.GetTitleBlock()                                # the silkscreen's "v${REVISION}" reads it; the schematic has 1.2 already
assert tb.GetRevision() == "1.1"
tb.SetRevision("1.2")
b.SetTitleBlock(tb)

# ---------------------------------------------------------------- 8. the design rules that name what changed
DRU = os.path.join(D, "Unified Control Board.kicad_dru")
s = open(DRU).read()
i = s.index("# USB1 (KH-TYPE-C-16P)")
j = s.index("# C60 (100 uF THT bulk cap)")
s = s[:i] + """# USB1 (GT-USB-7051A) has two pads 0.42 mm from its own oval locating hole, as KiCad's footprint and the maker's drawing
# have it. Allow it for that footprint only.
(rule "USB1 locating holes"
\t(constraint edge_clearance (min 0.4mm))
\t(condition "A.memberOfFootprint('USB1') && B.memberOfFootprint('USB1')"))

""" + s[j:]
i = s.index('(rule "ISL_07: ')
s = s[:i] + s[s.index('(rule "ISL_08: '):]
open(DRU, "w").write(s)

pcbnew.ZONE_FILLER(b).Fill(b.Zones())
shutil.copy2(PRO, PRO + ".keep")
pcbnew.SaveBoard(PCB, b)
shutil.move(PRO + ".keep", PRO)
print("saved")
