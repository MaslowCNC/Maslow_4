# v1.2_c49.py <board dir> [--dry]: C49 out of the machine's dust channel, after tools/v1.2_mr30.py.  Run with KiCad
# 10's Python.  Kept as the record; it asserts on C49's old place and copper, so it does not run twice.
#
# The dust channel: the top side between the two silkscreen lines (x -18.04 and 18.29), from the curved slot (y 25.5) to
# the bottom edge.  Dust and air run along the board there, so no top-side parts go in it.  The printed channel's walls
# reach x +-19, so a top-side part stays at |x| >= 19.5, body and pads.  Tracks, vias and bottom-side parts are fine.
# tools/v1.2_link.py did not know that rule: it put C49 (100 nF, 0603) back at (-14.30, 56.40), in the middle of it.
#
#  1. C49's old copper goes: its GND track and via (-15.00, 57.95), its 3V3 track and via (-12.88, 57.12).
#  2. C49 goes to the bottom side, under U20's pins 44-46, next to C143 (pin 48's own 100 nF, on the top side):
#       No top-side 0603 spot with vias of its own is left within 14 mm of pin 48, the 3V3 pin C49 sat nearest to on
#       v1.0 and v1.1.
#       Its 3V3 pad is tied to C143's 3V3 via by a 0.3 mm track.  No new via fits there: In1 carries INHA1, INHB1 and
#       INHA2 through the gap between U20's pads and C143 (y 55.63, 55.94, 56.50).  Sharing that via costs nothing: In2,
#       the 3V3 plane, is 0.2 mm above B.Cu, so C49 uses the barrel below In2 and C143 the barrel above it.
#       Its GND pad is solid in the B.Cu pour, and a 0.3 mm track takes it to the GND via in C143's GND pad.
#  3. Zones refilled, GND islands checked, the channel checked for top-side parts, board saved.  The project file is put
#     back as it was: saving a board from Python drops its net classes.
import sys, os, math, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import pcbnew
from gndislands import cut_off_islands

TO, MM = pcbnew.ToMM, pcbnew.FromMM
args = sys.argv[1:]
D = args[0].rstrip("/") + "/"
PCB = D + "Unified Control Board.kicad_pcb"
PRO = D + "Unified Control Board.kicad_pro"
DRY = "--dry" in args

OLD = (-14.30, 56.40)
OLD_VIAS = {"GND": (-15.0, 57.95), "3V3": (-12.8818, 57.1182)}
NEW = (-25.65, 56.50)                      # bottom side, rotation 0: GND pad west, 3V3 pad east
C143_3V3, C143_GND = (-23.9, 57.075), (-24.1, 54.8)                    # C143's vias, already there
TRACKS = [("3V3", [(-24.95, 56.50), (-24.475, 56.50), C143_3V3]),      # 45/90, B.Cu
          ("GND", [(-26.35, 56.50), (-25.45, 55.60), (-24.90, 55.60), C143_GND])]
W = 0.3
CHANNEL = (-19.5, 25.5, 19.5, 80.0)        # no top-side pad or body in here

b = pcbnew.LoadBoard(PCB)
KEEP = []                                  # items taken off the board stay referenced, or SWIG may free them under it


def P(v):
    return (TO(v.x), TO(v.y))


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def vias_per_net():
    return collections.Counter(t.GetNetname() for t in b.GetTracks() if t.GetClass() == "PCB_VIA")


# ------------------------------------------------------------------ 0. the state this applies to
fp = b.FindFootprintByReference("C49")
assert math.dist(P(fp.GetPosition()), OLD) < 0.01 and not fp.IsFlipped(), "C49 is not where v1.2_link.py put it"
assert {p.GetNumber(): p.GetNetname() for p in fp.Pads()} == {"1": "GND", "2": "3V3"}
for net, at in (("3V3", C143_3V3), ("GND", C143_GND)):
    assert any(t.GetClass() == "PCB_VIA" and t.GetNetname() == net and math.dist(P(t.GetPosition()), at) < 0.001
               for t in b.GetTracks()), ("C143's via moved?", net, at)
vias_before = vias_per_net()

# ------------------------------------------------------------------ 1. the old copper
gone = [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and
        any(p.GetNetname() == t.GetNetname() and (p.HitTest(t.GetStart()) or p.HitTest(t.GetEnd())) for p in fp.Pads())]
gone += [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() in OLD_VIAS and
         math.dist(P(t.GetPosition()), OLD_VIAS[t.GetNetname()]) < 0.01]
assert collections.Counter((t.GetClass(), t.GetNetname()) for t in gone) == {
    ("PCB_TRACK", "GND"): 1, ("PCB_TRACK", "3V3"): 1, ("PCB_VIA", "GND"): 1, ("PCB_VIA", "3V3"): 1}, "C49's copper is not v1.2's"
for t in gone:
    b.Remove(t)
    KEEP.append(t)

# ------------------------------------------------------------------ 2. C49 on the bottom side
fp.Flip(fp.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
fp.SetOrientationDegrees(0)
fp.SetPosition(V(NEW))
for x in list(fp.GetFields()) + [g for g in fp.GraphicalItems() if g.GetClass() == "PCB_TEXT"]:
    if b.GetLayerName(x.GetLayer()).startswith("B."):
        x.SetMirrored(True)                # the part's texts were mirrored on the top side, so the flip unmirrors them
pads = {p.GetNetname(): P(p.GetPosition()) for p in fp.Pads()}
for net, pts in TRACKS:
    assert math.dist(pads[net], pts[0]) < 0.001, (net, "pad not where its track starts", pads[net])
    for p, q in zip(pts, pts[1:]):
        dx, dy = abs(q[0] - p[0]), abs(q[1] - p[1])
        assert min(dx, dy, abs(dx - dy)) < 1e-6, (net, "not on 45/90", p, q)
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(V(p)); t.SetEnd(V(q)); t.SetWidth(MM(W)); t.SetLayer(pcbnew.B_Cu); t.SetNet(b.FindNet(net))
        b.Add(t)
        KEEP.append(t)
pin48 = next(P(p.GetPosition()) for p in b.FindFootprintByReference("U20").Pads() if p.GetNumber() == "48")
print("C49: (%.2f, %.2f) top -> (%.2f, %.2f) bottom, rotation %g; pads GND (%.2f, %.2f), 3V3 (%.2f, %.2f), %.1f mm from U20 pin 48" % (
    *OLD, *P(fp.GetPosition()), fp.GetOrientationDegrees(), *pads["GND"], *pads["3V3"], math.dist(pads["3V3"], pin48)))

# ------------------------------------------------------------------ 3. refill, checks, save
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
cut = cut_off_islands(b)[0]
assert not cut, ("GND islands cut off", cut)


def reach(f):
    """the footprint's pads and its Fab outline as one box (x0, y0, x1, y1), texts left out"""
    bbs = [p.GetBoundingBox() for p in f.Pads()]
    bbs += [g.GetBoundingBox() for g in f.GraphicalItems() if g.GetClass() != "PCB_TEXT" and g.GetLayer() == pcbnew.F_Fab]
    return (min(TO(q.GetLeft()) for q in bbs), min(TO(q.GetTop()) for q in bbs),
            max(TO(q.GetRight()) for q in bbs), max(TO(q.GetBottom()) for q in bbs)) if bbs else None


inside = []
for f in b.GetFootprints():
    r = None if f.IsFlipped() else reach(f)
    if r and r[0] < CHANNEL[2] and r[2] > CHANNEL[0] and r[1] < CHANNEL[3] and r[3] > CHANNEL[1]:
        inside.append(f.GetReference())
print("top-side footprints in the dust channel: %s" % (", ".join(inside) or "none"))
assert not [x for x in inside if not x.startswith("FID")], "a part is in the dust channel"      # a fiducial is bare copper
vias_after = vias_per_net()
print("vias: all nets %d -> %d; changed: %s" % (sum(vias_before.values()), sum(vias_after.values()), {
    n: (vias_before[n], vias_after[n]) for n in set(vias_before) | set(vias_after) if vias_before[n] != vias_after[n]}))
if DRY:
    sys.exit(0)
pro = open(PRO, "rb").read()
pcbnew.SaveBoard(PCB, b)
open(PRO, "wb").write(pro)
print("saved")
