# v1.2_front_tab.py <board dir> [--dry]: the XT60 (U1) and the fan connector (CN10) side by side on one shared tab,
# after tools/v1.2_connectors.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on the copper it changes,
# so it does not run twice.
#
# The outline follows the CAD model (Maslow_Mini, "Unified Control Board 36V"): the two tabs, 20 x 12 at -12 degrees and
# 12 x 9 at 18 degrees, are now one rounded rectangle, 26.4 x 14 with 2 mm corners, centred 36 mm in front of the
# spindle and square to the board.  The rest of the outline is untouched, point for point.
#
# How close the two can go is set by the plugs, not by the parts on the board:
#   - outside its header, the fan plug (Molex 105308-1204) is 7.7 mm wide where the header is 5.94: ears for the
#     terminal retainer stick out 0.9 mm on each side;
#   - the XT60 is 15.5 mm wide (16.0 over two small ribs by the board).
#   At 12.1 mm between their centres the plug's ears pass the XT60 with 0.5 mm to spare; the two bodies on the board are
#   1.13 mm apart.
# CN10 is turned 90 degrees so that its latch faces the middle of the board, 8 mm from the dust shoot.  Before, it faced
# the XT60, where there is no room for a finger any more.
#
# What had to follow:
#   - VIN_RAW's pour from the XT60 to Q1's source (and its rule area ISL_06), redrawn for the new pad;
#   - VAC_CONTROL (B.Cu) and VAC_TACH (F.Cu) to CN10's new pins, 45/90 only;
#   - C166 and its GND via stood on the old fan tab, where the board now ends: C166 moves to VAC_TACH's new run.
#     R179 moves in 0.15 mm, to keep 0.5 mm from the edge.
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
F, B = pcbnew.F_Cu, pcbnew.B_Cu


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def P(v):
    return (TO(v.x), TO(v.y))


def near(p, q, tol=0.006):
    return math.dist(p, q) <= tol


fp = b.FindFootprintByReference


def pos(ref, num):
    p = P(next(p for p in fp(ref).Pads() if p.GetNumber() == str(num)).GetPosition())
    return (round(p[0], 3), round(p[1], 3))


def tidy(q, o):
    """q, rounded to 10 nm from o"""
    return pcbnew.VECTOR2I(o.x + 10 * round((q.x - o.x) / 10), o.y + 10 * round((q.y - o.y) / 10))


def put(ref, was, was_rot, new, rot):
    f = fp(ref)
    assert near(P(f.GetPosition()), was), "%s is at %s, not %s" % (ref, P(f.GetPosition()), was)
    assert abs(f.GetOrientationDegrees() - was_rot) < 0.01, "%s rot %s" % (ref, f.GetOrientationDegrees())
    f.SetPosition(V(new))
    f.SetOrientationDegrees(rot)
    for t in f.GetFields():
        if not t.IsVisible():
            t.SetTextAngleDegrees(0)
    for g in f.GraphicalItems():        # the old angle left 1 nm rounding errors in the drawing; at 0 and 90 degrees it is exact
        if g.GetClass() == "PCB_SHAPE" and g.GetShape() == pcbnew.SHAPE_T_SEGMENT:
            g.SetStart(tidy(g.GetStart(), f.GetPosition()))
            g.SetEnd(tidy(g.GetEnd(), f.GetPosition()))
    print("  %-4s (%8.3f, %8.3f) %6.1f -> (%8.3f, %8.3f) %6.1f   moved %.2f mm" % ((ref,) + was + (was_rot,) + new + (rot, math.dist(was, new))))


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


def move_via(net, at, to):
    hit = [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == net and near(P(t.GetPosition()), at)]
    assert len(hit) == 1, "%s via at %s: %d" % (net, at, len(hit))
    hit[0].SetPosition(V(to))


def reshape(was, name, pts):
    """gives every zone or rule area called name the outline pts; checks the old one's first corner"""
    hit = [z for z in b.Zones() if z.GetZoneName() == name]
    assert len(hit) == 1 and near(P(hit[0].Outline().Outline(0).CPoint(0)), was), name
    o = hit[0].Outline()
    o.RemoveAllContours()
    o.NewOutline()
    for p in pts:
        o.Append(MM(p[0]), MM(p[1]))
    hit[0].HatchBorder()


# ---- 1. the outline.  CAD values (y up there, down here): round front edge r 34; tab 26.4 x 14, corners 2, centre (0, 36)
R_EDGE, TAB_X, TAB_Y, TAB_R = 34.0, 26.4 / 2, 36.0 + 14.0 / 2, 2.0
edge = [d for d in b.GetDrawings() if d.GetLayer() == pcbnew.Edge_Cuts and d.GetShape() == pcbnew.SHAPE_T_POLY
        and d.GetPolyShape().OutlineCount()]
edge = max(edge, key=lambda d: d.GetPolyShape().BBox().GetWidth())
line = edge.GetPolyShape().Outline(0)
old = [line.CPoint(i) for i in range(line.PointCount())]
at = lambda p: min(range(len(old)), key=lambda i: math.dist(P(old[i]), p))
first, last = at((16.483092, -29.737259)), at((-16.047796, -29.974433))      # the round edge's ends at the old tabs
assert (first, last) == (46, 112), (first, last)
rest = old[first:last + 1]


def arc(c, r, a0, a1, step):
    """points from angle a0 to a1 (degrees, y up), without the first"""
    n = max(1, math.ceil(abs(a1 - a0) / step))
    return [(c[0] + r * math.cos(math.radians(a0 + (a1 - a0) * k / n)), c[1] - r * math.sin(math.radians(a0 + (a1 - a0) * k / n))) for k in range(1, n + 1)]


ang = lambda p: math.degrees(math.atan2(-p[1], p[0]))
root = -math.sqrt(R_EDGE ** 2 - TAB_X ** 2)          # where the tab's sides meet the round edge
front = arc((0, 0), R_EDGE, ang(P(rest[-1])), ang((-TAB_X, root)), 3.0)
front += [(-TAB_X, -(TAB_Y - TAB_R))] + arc((-(TAB_X - TAB_R), -(TAB_Y - TAB_R)), TAB_R, 180, 90, 3.0)
front += [(TAB_X - TAB_R, -TAB_Y)] + arc((TAB_X - TAB_R, -(TAB_Y - TAB_R)), TAB_R, 90, 0, 3.0)
front += [(TAB_X, root)] + arc((0, 0), R_EDGE, ang((TAB_X, root)), ang(P(rest[0])), 3.0)[:-1]
new = pcbnew.SHAPE_POLY_SET()
new.NewOutline()
for q in rest:
    new.Append(q.x, q.y)
for p in front:
    new.Append(MM(round(p[0], 6)), MM(round(p[1], 6)))
edge.SetPolyShape(new)
print("outline: %d points kept, %d dropped, %d new" % (len(rest), len(old) - len(rest), len(front)))

# ---- 2. the parts
print("parts")
put("U1", (8.524823, -38.295081), -12.0, (3.6, -39.23), 0.0)
put("CN10", (-12.155102, -36.720655), -162.0, (-7.25, -39.04), 90.0)         # position = pin 1; the four pins' centre is (-8.5, -40.29)
put("R179", (-12.744, -30.3783), 0.0, (-12.744, -30.228), 0.0)
put("C166", (-14.3608, -29.8529), 90.0, (-11.754, -33.0), 0.0)
label = fp("U1").Reference()
label.SetPosition(V((-1.6, -34.2)))
label.SetTextAngleDegrees(0)

# ---- 3. VIN_RAW: from the XT60's + pad to Q1's source, 3.4 mm wide at its narrowest
vin = [(4.6, -42.5), (12.7, -42.5), (12.7, -33.23), (9.3, -33.23), (9.3, -35.3), (4.6, -35.3)]
reshape((10.39, -37.547), "VIN_RAW Q1 source", vin)
reshape((10.39, -37.547), "ISL_06", vin)

# ---- 4. the fan's two signals
w = cut("VAC_CONTROL", B, (-11.755, -31.625), (-9.220, -34.160), (-9.220, -36.310), (-9.970, -37.060), (-11.816, -37.060), (-12.155, -36.721))
q = pos("CN10", 1)
lay("VAC_CONTROL", B, w, (-11.755, -31.625), (q[0], -31.625 - (q[0] + 11.755)), q)
w = cut("VAC_TACH", F, (-14.975, -28.759), (-14.361, -29.373), (-13.711, -28.723), (-13.011, -28.723), (-12.234, -29.500), (-12.234, -30.378),
        (-14.884, -33.028), (-14.884, -35.597), (-14.533, -35.948))
x, q = pos("R179", 2)[0], pos("CN10", 3)
mid = q[1] + 1.25                                    # between the two rows of pins
assert near(pos("C166", 1), (x, -33.0))              # C166 and R179 sit on the run
lay("VAC_TACH", F, w, (-14.975, -28.759), (x - 0.813, -28.759), (x, -29.572), pos("R179", 2), pos("C166", 1), (x, mid + 1.0), (x + 1.0, mid), (q[0] - 1.25, mid), q)
w = cut("3V3", F, (-13.254, -30.378), (-13.254, -29.308))
lay("3V3", F, w, pos("R179", 1), (-13.254, -29.308))
w = cut("GND", F, (-14.361, -30.333), (-15.121, -30.333))
move_via("GND", (-15.121, -30.333), (-11.274, -33.9))
lay("GND", F, w, pos("C166", 2), (-11.274, -33.9))

# ---- 5. refill, save (pcbnew rewrites the project file on save: put it back)
if not DRY:
    pcbnew.ZONE_FILLER(b).Fill(b.Zones())
    shutil.copy2(PRO, PRO + ".keep")
    pcbnew.SaveBoard(PCB, b)
    shutil.move(PRO + ".keep", PRO)
    print("saved")
