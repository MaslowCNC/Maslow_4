# v1.2_link.py <board dir> [--dry] [--keep-is MM]: the v1.2 layout change, applied to v1.1's board after
# tools/v1.2_schematic.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on v1.1's copper, so it does
# not run twice (to run it again, put v1.1's board back first: git show 94d0de994:"Unified Control Board/Unified
# Control Board.kicad_pcb").
#
# The XY <-> G474 link moves from U20 pads 14/17 (PA2/PA3) to pads 43/44 (PA9/PA10), on U20's east side:
#  1. Each net's copper near U20 is removed; the part out to U8 stays as it was:
#       BoardCOM1 (G474 TX): kept from its via at (15.95, 47.1) (In2 / B.Cu on to U8).  Removed: the route from pad 14
#         west of U20, along In2 beside ISB1 and around the bottom edge through the bundle above the buck, and its
#         F.Cu run up to that via.
#       BoardCOM2 (G474 RX): kept from (-4.1, 56.52) on B.Cu.  Removed: the route from pad 17 under U20 (F.Cu within
#         0.15-0.18 mm of ISA1 for ~7 mm) and its B.Cu / In2 run past SA2 and SB1.
#  1b. INLA1's first stretch under U20 moves 1.85 mm further in (same layer), to free a via spot behind pad 44.
#  1c. C44 / C49 (3V3 decoupling) come out of the one gap where both nets can cross SA2's B.Cu run on F.Cu.
#  2. U20's pad nets follow the schematic: pad 43 BoardCOM1, pad 44 BoardCOM2, pads 14/17 unconnected.
#  3. The nets are routed again from their new pads to those junctions: 45/90 only (an A* over 45/90 moves on a grid
#     laid through the pad centre, a cost per 45 degrees of bend, no turn sharper than 90 degrees, also not where the
#     new route meets the kept one), 0.15 mm track, 0.6/0.3 vias, F.Cu and B.Cu only (never In1, the VCC plane, nor
#     In2, the 3V3 plane).  Clearance: each net class's rule + 0.05 mm (to Fine nets 0.15, Default 0.2, Power 0.25).
#     No copper of the new routes, track or via, comes within --keep-is (default 1.0 mm, edge to edge) of the six
#     sense nets IS[ABC][12] on any layer; cells within 3 mm of them cost 2.5x (within 1 mm of the shunt-side
#     S[ABC][12] 1.5x).  BoardCOM2 goes first, with BoardCOM1's way out of the pocket by pad 43 held as real copper.
#  4. C44 / C49 go back at the nearest free spots, each pad tied to a via of its net, without cutting GND off.
#  4b. Two GND stitching vias over the east runs, for the sense ground (tools/v1.2_gnddrop.py).
#  5. Zones refilled, board saved.  Then DRC with schematic parity, and tools/repair.py --list for GND islands.
import sys, os, re, math, heapq, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pcbnew
import kirouter as kr
from gndislands import cut_off_islands

TO, MM = pcbnew.ToMM, pcbnew.FromMM
args = sys.argv[1:]
D = args[0].rstrip("/") + "/"
PCB = D + "Unified Control Board.kicad_pcb"
DRY = "--dry" in args
KEEP_IS = float(args[args.index("--keep-is") + 1]) if "--keep-is" in args else 1.0
SOFT_IS, SOFT_S = 3.0, 1.0
W, VIA_D, VIA_H = 0.15, 0.6, 0.3
MARGIN = 0.05    # over the design rule, for every clearance the router keeps
# Net classes (Unified Control Board.kicad_pro): the link nets are Fine, so the rule to another Fine net is 0.1 mm,
# to a Default net 0.15 and to Power / Motor 0.2.  The router keeps each plus MARGIN.
FINE = re.compile(r"IN[HL][ABC][12]|IS[ABC][12]|TEMP[12]|VBUS_SENSE|SPINDLE_.*|SWDIO|SWCLK|BoardCOM.*|BEAMBREAK|"
                  r"DETECTORLED|VAC_CONTROL|LED_A|SDA.*|SCL.*")
STEP, BEND, VIA_COST = 0.05, 0.6, 5.0
STRAIGHT = 0.8   # mm straight out of the pad (centre) before the first bend or via: 0.05 mm past the pad's end
IS = re.compile(r"IS[ABC][12]")
SHUNT = re.compile(r"S[ABC][12]")
LAYERS = ("F.Cu", "B.Cu")         # never In1 (the VCC plane) nor In2 (the 3V3 plane)
LAYER_COST = {"F.Cu": 1.0, "B.Cu": 1.0}
b = pcbnew.LoadBoard(PCB)
dru = open(D + "Unified Control Board.kicad_dru").read()
KEEP = []   # every item added to or taken off the board stays referenced here, or SWIG may free it under the board


def P(v):
    return (TO(v.x), TO(v.y))


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def vias_per_net(board):
    c = collections.Counter()
    for t in board.GetTracks():
        if t.GetClass() == "PCB_VIA":
            c[t.GetNetname()] += 1
    return c


# ------------------------------------------------------------------ 0. the v1.1 state this applies to
u20 = b.FindFootprintByReference("U20")
pad = {p.GetNumber(): p for p in u20.Pads()}
assert pad["14"].GetNetname() == "BoardCOM1" and pad["17"].GetNetname() == "BoardCOM2", "not v1.1's U20 pads"
assert pad["43"].GetNetname() == "unconnected-(U20-PA9-Pad43)" and pad["44"].GetNetname() == "unconnected-(U20-PA10-Pad44)"
vias_before = vias_per_net(b)
print("vias before: BoardCOM1 %d, BoardCOM2 %d, all nets %d" % (vias_before["BoardCOM1"], vias_before["BoardCOM2"], sum(vias_before.values())))

# ------------------------------------------------------------------ 1. old copper west of the junctions
# BoardCOM1 is kept from its via at (15.95, 47.1), where its In2 run to U8 starts; the new route arrives there on B.Cu.
# (Its old F.Cu run from (11.85, 58.0) up to that via goes: INLA1 runs right beside it, so a route from the west could
# only reach it by hopping layers twice.)
JUNCTION = {"BoardCOM1": ((15.95, 47.1), "B.Cu", None),       # a via: arrive from any direction
            "BoardCOM2": ((-4.1, 56.52), "B.Cu", (1, -1))}    # kept run heads north-east (to (-0.2, 52.62))
XKEEP = {"BoardCOM1": 16.01, "BoardCOM2": -4.11}              # items wholly east of this stay, and the junction via
removed = {}
for net, xk in XKEEP.items():
    J, jl, _ = JUNCTION[net]
    gone, length = [], collections.Counter()
    kept_ends = []
    for t in list(b.GetTracks()):
        if t.GetNetname() != net:
            continue
        if t.GetClass() == "PCB_VIA":
            east = P(t.GetPosition())[0] >= xk or math.dist(P(t.GetPosition()), J) < 1e-3
            if east:
                kept_ends.append(P(t.GetPosition()))
        else:
            a, c = P(t.GetStart()), P(t.GetEnd())
            east = a[0] >= xk and c[0] >= xk
            if east and b.GetLayerName(t.GetLayer()) == jl:
                kept_ends += [a, c]
        if not east:
            gone.append(t)
            if t.GetClass() != "PCB_VIA":
                length[b.GetLayerName(t.GetLayer())] += TO(t.GetLength())
    assert any(math.dist(e, J) < 1e-3 for e in kept_ends), (net, "junction not on a kept via or track end")
    for t in gone:
        b.Remove(t)
        KEEP.append(t)
    removed[net] = (sum(1 for t in gone if t.GetClass() != "PCB_VIA"), sum(1 for t in gone if t.GetClass() == "PCB_VIA"),
                    {k: round(v, 2) for k, v in length.items()})
    print("%s: removed %d tracks (%s mm), %d vias" % (net, removed[net][0], removed[net][2], removed[net][1]))

# ------------------------------------------------------------------ 1b. INLA1 makes way under the chip
# On v1.1 nothing used PA9/PA10, and the copper round U20 pads 41-44 filled up.  East of them: C143's 3V3 via
# (-23.9, 57.075) 1.9 mm out, INHC2 crossing in front of pads 41-43, INHB2's via behind it; no via fits beside the pad
# ends there, and the two pads cannot both reach one.  West, under the chip: INLA1 (motor 1 phase A low side, pad 45)
# runs along the inner ends of pads 42-44 at x -26.9 before it turns west along y 58.0.  That first stretch of INLA1
# (pad 45 to (-28.75, 58.65), where its run south starts) moves 1.85 mm further in: south-west off the pad, west along
# y 56.3, south along x -28.45, south-west onto the kept run.  Same layer (F.Cu), no via, 6.6 mm instead of 5.9.  The
# link pads then leave west to vias under the chip, where v1.1's BoardCOM2 already had one.
OLD_INLA1 = [((-26.6, 56.55), (-26.9, 56.85)), ((-26.9, 56.85), (-26.9, 57.7)), ((-26.9, 57.7), (-27.2, 58.0)),
             ((-27.2, 58.0), (-28.1, 58.0)), ((-28.1, 58.0), (-28.75, 58.65))]
NEW_INLA1 = [(-26.6, 56.55), (-26.85, 56.3), (-28.45, 56.3), (-28.45, 58.35), (-28.75, 58.65)]
gone = []
for t in list(b.GetTracks()):
    if t.GetNetname() == "INLA1" and t.GetClass() == "PCB_TRACK" and t.GetLayer() == pcbnew.F_Cu:
        a, c = P(t.GetStart()), P(t.GetEnd())
        for o in OLD_INLA1:
            if (math.dist(a, o[0]) < 0.01 and math.dist(c, o[1]) < 0.01) or (math.dist(a, o[1]) < 0.01 and math.dist(c, o[0]) < 0.01):
                gone.append(t)
assert len(gone) == len(OLD_INLA1), ("INLA1 under the chip is not v1.1's", len(gone))
w_inla1 = gone[0].GetWidth()
for t in gone:
    b.Remove(t)
    KEEP.append(t)
for a, c in zip(NEW_INLA1, NEW_INLA1[1:]):
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(V(a)); t.SetEnd(V(c)); t.SetWidth(w_inla1); t.SetLayer(pcbnew.F_Cu); t.SetNet(b.FindNet("INLA1"))
    b.Add(t); KEEP.append(t)
print("INLA1 under U20: %s -> %s" % (" ".join("(%.2f,%.2f)" % o[0] for o in OLD_INLA1) + " (%.2f,%.2f)" % OLD_INLA1[-1][1],
                                      " ".join("(%.2f,%.2f)" % q for q in NEW_INLA1)))

# ------------------------------------------------------------------ 1c. C44 / C49 make way
# East of U20, SA2's B.Cu run walls off the board from y 42 to 63, so both link nets cross it on F.Cu.  The only gap
# there is between U9_SYNC (y 56.6) and C44 / C49 (1 uF 0402 + 100 nF 0603, general 3V3 decoupling from the root
# sheet's capacitor bank, with C40 / C42 / C54), and it takes one track.  The two capacitors and their 3V3 tracks and
# vias are taken out here, the nets routed, and the capacitors put back (step 4) at the nearest spot that fits, each
# with its own 3V3 and GND via.
CAPS = {"C44": (-20.7, 58.545), "C49": (-19.3, 58.7)}
cap_home = {}
gone = []
for ref, home in CAPS.items():
    fp = b.FindFootprintByReference(ref)
    assert math.dist(P(fp.GetPosition()), home) < 0.01, (ref, "moved?")
    cap_home[ref] = (P(fp.GetPosition()), fp.GetOrientationDegrees())
    p3 = [p for p in fp.Pads() if p.GetNetname() == "3V3"][0]
    for t in list(b.GetTracks()):
        if t.GetNetname() == "3V3" and t.GetClass() == "PCB_TRACK" and (p3.HitTest(t.GetStart()) or p3.HitTest(t.GetEnd())):
            if t not in gone:
                gone.append(t)
ends = set()
for t in gone:
    ends.add(P(t.GetStart())); ends.add(P(t.GetEnd()))
for t in list(b.GetTracks()):
    if t.GetClass() == "PCB_VIA" and t.GetNetname() == "3V3" and any(math.dist(P(t.GetPosition()), e) < 0.01 for e in ends):
        gone.append(t)
assert sum(1 for t in gone if t.GetClass() == "PCB_VIA") == 2 and len(gone) == 5, ("C44/C49 3V3 copper not as on v1.1", len(gone))
for t in gone:
    b.Remove(t)
    KEEP.append(t)
for ref in CAPS:                                  # parked off the board until step 4
    b.FindFootprintByReference(ref).SetPosition(V((150.0, 150.0 + 5 * list(CAPS).index(ref))))
print("C44, C49: taken out with their 3V3 tracks and vias (%d items)" % len(gone))

# ------------------------------------------------------------------ 2. pad nets
def net_named(name):
    ni = b.FindNet(name)
    if ni is None:
        ni = pcbnew.NETINFO_ITEM(b, name)
        b.Add(ni)
        KEEP.append(ni)
    return ni


pad["43"].SetNet(net_named("BoardCOM1"))
pad["44"].SetNet(net_named("BoardCOM2"))
pad["14"].SetNet(net_named("unconnected-(U20-PA2-Pad14)"))
pad["17"].SetNet(net_named("unconnected-(U20-PA3-Pad17)"))

# ------------------------------------------------------------------ 3. the 45/90 router
DIRS = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]


def near_mask(R, rx, layer_names, amount):
    """cells within `amount` mm of copper of nets matching rx on any of layer_names (vias count on every layer)"""
    g = R.grid
    m = np.zeros((g.ny, g.nx), dtype=bool)
    for ln in layer_names:
        L = R.L[ln]
        for fp in b.GetFootprints():
            if not R._near(fp):
                continue
            for p in fp.Pads():
                if p.IsOnLayer(L) and rx.fullmatch(p.GetNetname() or ""):
                    for pts in R._grow(p, L, amount):
                        g.fill(m, pts)
        for t in b.GetTracks():
            if R._near(t) and rx.fullmatch(t.GetNetname() or "") and (t.GetClass() == "PCB_VIA" or t.GetLayer() == L):
                for pts in R._grow(t, L, amount):
                    g.fill(m, pts)
    return m


def cls_clr(net):
    if FINE.fullmatch(net or ""):
        return 0.10
    if kr.POWER_RE.fullmatch(net or ""):
        return 0.20
    return 0.15


def class_mask(R, ln, own, add):
    """cells within (rule + MARGIN + add) of copper of nets whose rule to a Fine net is above Fine's own 0.1 mm
    (Default, Power, Motor).  R.blocked(..., 0.1 + MARGIN + add) covers everything else at the Fine rule."""
    g = R.grid
    m = np.zeros((g.ny, g.nx), dtype=bool)
    L = R.L[ln]
    for fp in b.GetFootprints():
        if not R._near(fp):
            continue
        for p in fp.Pads():
            n = p.GetNetname()
            if p.IsOnLayer(L) and n != own and cls_clr(n) > 0.10 and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH:
                for pts in R._grow(p, L, cls_clr(n) + MARGIN + add):
                    g.fill(m, pts)
    for t in b.GetTracks():
        n = t.GetNetname()
        if R._near(t) and n != own and cls_clr(n) > 0.10 and (t.GetClass() == "PCB_VIA" or t.GetLayer() == L):
            for pts in R._grow(t, L, cls_clr(n) + MARGIN + add):
                g.fill(m, pts)
    bg = R.BACKGROUND[ln]
    for z in b.Zones():
        n = z.GetNetname()
        if z.GetIsRuleArea() or not z.IsOnLayer(L) or not R._near(z) or n == own or cls_clr(n) <= 0.10:
            continue
        if bg is None or n in bg:
            continue
        ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(L))
        ps.Inflate(MM(cls_clr(n) + MARGIN + add), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
        for pts in kr.poly_outlines(ps):
            g.fill(m, pts)
    return m


def route45(net, A, A_dirs, Z, Z_layer, Z_dir, region):
    """A: (x, y) pad centre on F.Cu, left straight in one of A_dirs (along the pad); Z: junction on Z_layer whose kept
    run leaves in Z_dir.  Returns [(layer, [points])] runs, vias between consecutive runs."""
    x0 = A[0] - math.ceil((A[0] - region[0]) / STEP) * STEP
    y0 = A[1] - math.ceil((A[1] - region[1]) / STEP) * STEP
    R = kr.Router(b, dru, (x0, y0, region[2], region[3]), step=STEP)
    g = R.grid
    li = {ln: k for k, ln in enumerate(LAYERS)}
    blk, cost = [], []
    for ln in LAYERS:
        m = R.blocked(ln, net, 0.10 + MARGIN + W / 2.0) | class_mask(R, ln, net, W / 2.0) | near_mask(R, IS, (ln,), KEEP_IS + W / 2.0)
        blk.append(m)
        c = np.full((g.ny, g.nx), LAYER_COST[ln])
        c[near_mask(R, IS, (ln,), SOFT_IS + W / 2.0)] *= 2.5
        s_near = near_mask(R, SHUNT, (ln,), SOFT_S + W / 2.0)
        c[s_near] *= 1.5
        cost.append(c)
    vb = np.zeros((g.ny, g.nx), dtype=bool)
    for ln in ("F.Cu", "In1.Cu", "In2.Cu", "B.Cu"):
        vb |= R.blocked(ln, net, 0.10 + MARGIN + VIA_D / 2.0, for_via=True) | class_mask(R, ln, net, VIA_D / 2.0)
    for z in R._zones():
        if z.GetIsRuleArea() and z.GetDoNotAllowVias() and R._near(z):
            ps = pcbnew.SHAPE_POLY_SET(z.Outline())
            ps.Inflate(MM(VIA_D / 2.0), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
            for pts in kr.poly_outlines(ps):
                g.fill(vb, pts)
    vb |= near_mask(R, IS, ("F.Cu", "In2.Cu", "B.Cu"), KEEP_IS + VIA_D / 2.0)
    for p in u20.Pads():          # no via in or beside U20's own pads, the new pads included
        for pts in R._grow(p, pcbnew.F_Cu, cls_clr(p.GetNetname()) + MARGIN + VIA_D / 2.0):
            g.fill(vb, pts)
    si, sj = g.ij(*A)
    gi, gj = g.ij(*Z)
    zl = li[Z_layer]
    zd = DIRS.index(Z_dir) if Z_dir else None
    st = g.step
    assert not blk[0][sj, si], "start blocked"
    for k in (range(len(LAYERS)) if zd is None else (zl,)):   # a via junction can be reached on any layer
        blk[k][max(0, gj - 1):gj + 2, max(0, gi - 1):gi + 2] = False

    def h(i, j):
        dx, dy = abs(i - gi), abs(j - gj)
        return (max(dx, dy) + 0.41421356 * min(dx, dy)) * st
    best, prev, pq = {}, {}, []
    for A_dir in A_dirs:
        start = (0, si, sj, DIRS.index(A_dir))
        best[start] = 0.0
        pq.append((h(si, sj), 0.0, start))
    heapq.heapify(pq)

    def straight_dir(i, j):
        """inside the straight zone along the pad row: the only direction allowed out of cell (i, j), else None"""
        if j != sj or abs(i - si) * st >= STRAIGHT - 1e-9 or i == si:
            return None
        return 0 if i > si else 4
    found = None
    while pq:
        f, c, s = heapq.heappop(pq)
        if c > best.get(s, 1e18) + 1e-9:
            continue
        l, i, j, d = s
        if (l == zl or zd is None) and i == gi and j == gj and d >= 0 and (zd is None or min((zd - d) % 8, (d - zd) % 8) <= 2):
            found = s
            break
        for nd in range(8):
            if d >= 0:
                turn = min((nd - d) % 8, (d - nd) % 8)
                if turn > 2:
                    continue
                pen = BEND * turn
            else:
                pen = 0.0
            di, dj = DIRS[nd]
            ni, nj = i + di, j + dj
            if not (0 <= ni < g.nx and 0 <= nj < g.ny) or blk[l][nj, ni]:
                continue
            if di and dj and (blk[l][j, ni] or blk[l][nj, i]):
                continue
            # leave the pad straight for STRAIGHT mm (no bend while still beside U20's pad row)
            if l == 0:
                sd_ = straight_dir(i, j)
                if (sd_ is not None and nd != sd_) or ((i, j) == (si, sj) and nd != d):
                    continue
            sl = st * (1.41421356 if di and dj else 1.0) * cost[l][nj, ni]
            t = (l, ni, nj, nd)
            nc = c + sl + pen
            if nc < best.get(t, 1e18) - 1e-12:
                best[t] = nc
                prev[t] = s
                heapq.heappush(pq, (nc + h(ni, nj), nc, t))
        if d >= 0 and not vb[j, i] and not (j == sj and abs(i - si) * st < STRAIGHT - 1e-9 and l == 0):
            for l2 in range(len(LAYERS)):
                if l2 != l and not blk[l2][j, i]:
                    t = (l2, i, j, -1)
                    nc = c + VIA_COST
                    if nc < best.get(t, 1e18) - 1e-12:
                        best[t] = nc
                        prev[t] = s
                        heapq.heappush(pq, (nc + h(i, j), nc, t))
        if len(best) > 6_000_000:
            return None
    if not found:
        return None
    cells = [found]
    while cells[-1] in prev:
        cells.append(prev[cells[-1]])
    cells.reverse()
    # split into layer runs, keep corners
    runs = []
    for k, (l, i, j, d) in enumerate(cells):
        if not runs or runs[-1][0] != l:
            runs.append([l, []])
        runs[-1][1].append((i, j, d))
    out = []
    for l, cs in runs:
        pts = [cs[0]]
        for k in range(1, len(cs) - 1):
            if cs[k + 1][2] != cs[k][2]:
                pts.append(cs[k])
        if len(cs) > 1:
            pts.append(cs[-1])
        out.append((LAYERS[l], [list(g.xy(i, j)) for i, j, _ in pts]))
    out[0][1][0] = [A[0], A[1]]
    # land exactly on Z: stretch the last run's last two non-parallel segments (as tools/octi.py does)
    last = out[-1][1]
    dx, dy = Z[0] - last[-1][0], Z[1] - last[-1][1]
    if (abs(dx) > 1e-7 or abs(dy) > 1e-7) and len(last) >= 3:
        segs = []
        for k in range(len(last) - 1):
            vx, vy = last[k + 1][0] - last[k][0], last[k + 1][1] - last[k][1]
            ln_ = math.hypot(vx, vy)
            segs.append((vx / ln_, vy / ln_, ln_) if ln_ > 0 else (0, 0, 0))
        done = False
        for k2 in range(len(segs) - 1, -1, -1):
            for k1 in range(k2 - 1, -1, -1):
                u1x, u1y, l1 = segs[k1]
                u2x, u2y, l2 = segs[k2]
                det = u1x * u2y - u1y * u2x
                if abs(det) < 0.5:
                    continue
                a = (dx * u2y - dy * u2x) / det
                bb = (u1x * dy - u1y * dx) / det
                if l1 + a < 0.03 or l2 + bb < 0.03:
                    continue
                for q in range(k1 + 1, len(last)):
                    last[q][0] += a * u1x; last[q][1] += a * u1y
                for q in range(k2 + 1, len(last)):
                    last[q][0] += bb * u2x; last[q][1] += bb * u2y
                done = True
                break
            if done:
                break
        assert done, "could not land on the junction"
    last[-1] = [Z[0], Z[1]]
    return [(ln, [tuple(p) for p in pts]) for ln, pts in out]


def add(net, runs):
    ni = b.FindNet(net)
    made = []
    for k, (ln, pts) in enumerate(runs):
        for p, q in zip(pts, pts[1:]):
            if math.dist(p, q) < 1e-4:
                continue
            t = pcbnew.PCB_TRACK(b)
            t.SetStart(V(p)); t.SetEnd(V(q)); t.SetWidth(MM(W)); t.SetLayer(b.GetLayerID(ln)); t.SetNet(ni)
            b.Add(t); made.append(t)
        if k < len(runs) - 1:
            v = pcbnew.PCB_VIA(b)
            v.SetPosition(V(pts[-1])); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H))
            v.SetViaType(pcbnew.VIATYPE_THROUGH); v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(ni)
            b.Add(v); made.append(v)
    KEEP.extend(made)
    return made


def describe(net, runs):
    total = collections.Counter()
    for ln, pts in runs:
        total[ln] += sum(math.dist(p, q) for p, q in zip(pts, pts[1:]))
    angles = set()
    for ln, pts in runs:
        for p, q in zip(pts, pts[1:]):
            if math.dist(p, q) > 1e-6:
                a = math.degrees(math.atan2(q[1] - p[1], q[0] - p[0])) % 45
                angles.add(round(min(a, 45 - a), 3))
    print("%s new route: %s mm, %d vias, worst off-angle %.3f deg" % (
        net, {k: round(v, 2) for k, v in total.items()}, len(runs) - 1, max(angles)))
    for ln, pts in runs:
        print("   %s %s" % (ln, " ".join("(%.3f,%.3f)" % p for p in pts)))


REGION = (-31.0, 44.0, 18.0, 67.0)
# Order.  Pads 43/44 sit in a pocket: on F.Cu INHC2 runs in front of pads 40-43 and C143's 3V3 via sits 1.9 mm out;
# on B.Cu C143's via, R163 / R164 (the INHA2 / INHB2 gate pull-downs, on B.Cu) and INHB2's via (-23.65, 58.4) with
# its run north-east close it, and the only way out is south-east past INHB2's via.  Pad 44 (BoardCOM2) leaves west
# to a via under the chip, pad 43 (BoardCOM1) east to a via in the pocket at (-24.575, 57.55).  If BoardCOM2 takes
# the inside line past INHB2's via, BoardCOM1 is shut in and can only loop round BoardCOM2's via under the chip.  So
# BoardCOM2 goes first with BoardCOM1's way out held as real copper (pad stub, via, B.Cu run to (-23.125, 58.95)),
# then the hold comes off and BoardCOM1 is routed from its pad.
HOLD = {"BoardCOM1": [("F.Cu", [P(pad["43"].GetPosition()), (-24.575, 57.55)]),
                      ("B.Cu", [(-24.575, 57.55), (-24.575, 58.3), (-23.925, 58.95), (-23.125, 58.95)])]}
held = add("BoardCOM1", HOLD["BoardCOM1"])
routed = {}
for net in ("BoardCOM2", "BoardCOM1"):
    if net == "BoardCOM1":
        for t in held:
            b.Remove(t)
    A = P(pad["44" if net == "BoardCOM2" else "43"].GetPosition())
    J, jl, jd = JUNCTION[net]
    runs = route45(net, A, ((1, 0), (-1, 0)), J, jl, jd, REGION)
    assert runs, (net, "no route")
    describe(net, runs)
    add(net, runs)
    routed[net] = runs

# ------------------------------------------------------------------ 4. C44 / C49 back
# Zones refilled first, so the plane checks below see the new routes.  C44 first, then C49: each goes to the free spot
# nearest its old place (0.1 mm grid, rotations 90 / 270 / 0 / 180, within 8 mm) that, refilled, leaves no GND island
# cut off (tools/gndislands.py; C49 placed first took the gap south of the link tracks, and its 3V3 pad, track and
# via cut the GND round U20 pad 47, C143 and R163-R165 off on both outer layers), on F.Cu as before:
#   its pads clear of other nets by the Default rule + 0.05 mm (0.2 mm) and 0.1 mm clear of every via (no via in a
#   pad), its courtyard clear of other F.Cu courtyards (C44's of C49's too);
#   each pad tied to a via of its net by a 0.3 mm track, straight (along the capacitor, 45 degrees off it or square to
#   it; never back over the other pad): a GND via already there if one is in reach (v1.1's GND vias beside the old
#   spots, (-21.7, 59.6) and (-18.3, 59.4), were the capacitors' own), else a new 0.6/0.3 via, its edge 0.15 mm or
#   more off the pad, clear on every layer, 0.1 mm or more from other vias' edges, 1 mm from the sense nets, and in
#   its plane: a 3V3 via 0.35 mm inside In2's 3V3 fill, a GND via 0.35 mm inside B.Cu's GND fill.  Existing vias
#   first, then the shortest track.  The GND pads also join the F.Cu pour (zone connection solid, as on v1.1).
CAP_W = 0.3
CLR = 0.15 + MARGIN          # 3V3 and GND are Default class


def cap_masks(R):
    g = R.grid
    padblk = {n: R.blocked("F.Cu", n, CLR) for n in ("3V3", "GND")}
    trkblk = {n: R.blocked("F.Cu", n, CLR + CAP_W / 2.0) for n in ("3V3", "GND")}
    viablk = {}
    for n in ("3V3", "GND"):
        m = np.zeros((g.ny, g.nx), dtype=bool)
        for ln in ("F.Cu", "In1.Cu", "In2.Cu", "B.Cu"):
            m |= R.blocked(ln, n, CLR + VIA_D / 2.0, for_via=True)
        m |= near_mask(R, IS, ("F.Cu", "In2.Cu", "B.Cu"), KEEP_IS + VIA_D / 2.0)
        for z in R._zones():
            if z.GetIsRuleArea() and z.GetDoNotAllowVias() and R._near(z):
                ps = pcbnew.SHAPE_POLY_SET(z.Outline())
                ps.Inflate(MM(VIA_D / 2.0), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
                for pts in kr.poly_outlines(ps):
                    g.fill(m, pts)
        viablk[n] = m
    inplane = {}
    for n, ln in (("3V3", "In2.Cu"), ("GND", "B.Cu")):
        m = np.zeros((g.ny, g.nx), dtype=bool)
        L = b.GetLayerID(ln)
        for z in b.Zones():
            if z.GetIsRuleArea() or z.GetNetname() != n or not z.IsOnLayer(L) or not R._near(z):
                continue
            ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(L))
            ps.Inflate(-MM(0.35), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
            for k in range(ps.OutlineCount()):
                ol = ps.Outline(k)
                g.fill(m, [(TO(ol.CPoint(i).x), TO(ol.CPoint(i).y)) for i in range(ol.PointCount())])
                for h in range(ps.HoleCount(k)):
                    hl = ps.Hole(k, h)
                    g.fill(m, [(TO(hl.CPoint(i).x), TO(hl.CPoint(i).y)) for i in range(hl.PointCount())], value=False)
        inplane[n] = m
    near_via = {0.1 + VIA_D / 2.0: np.zeros((g.ny, g.nx), dtype=bool), VIA_D + 0.1: np.zeros((g.ny, g.nx), dtype=bool)}
    for t in b.GetTracks():
        if t.GetClass() == "PCB_VIA" and R._near(t):
            c = P(t.GetPosition())
            for r, m in near_via.items():
                g.fill(m, [(c[0] + r * math.cos(k * math.pi / 16), c[1] + r * math.sin(k * math.pi / 16)) for k in range(32)])
    padblk = {n: m | near_via[0.1 + VIA_D / 2.0] for n, m in padblk.items()}
    viablk = {n: m | near_via[VIA_D + 0.1] for n, m in viablk.items()}
    return padblk, trkblk, viablk, inplane


def crt_boxes(R, skip):
    out = []
    for o in b.GetFootprints():
        if o.GetReference() in skip or o.GetLayer() != pcbnew.F_Cu or not R._near(o):
            continue
        o.BuildCourtyardCaches()
        cy = o.GetCourtyard(b.GetLayerID("F.CrtYd"))
        bb = cy.BBox() if cy.OutlineCount() else o.GetBoundingBox(False)
        out.append((TO(bb.GetLeft()), TO(bb.GetTop()), TO(bb.GetRight()), TO(bb.GetBottom())))
    return out


def cap_spots(ref, anchor, radius=8.0):
    """placements for ref, nearest its old place first: (x, y, rot, distance, pads, per-pad (track length, skew,
    track start, via, existing via?)); the footprint is left where the last one put it"""
    fp = b.FindFootprintByReference(ref)
    R = kr.Router(b, dru, (anchor[0] - radius - 3, anchor[1] - radius - 3, anchor[0] + radius + 3, anchor[1] + radius + 3), step=0.05)
    g = R.grid
    padblk, trkblk, viablk, inplane = cap_masks(R)
    crt = crt_boxes(R, {ref})

    def free(mask, x, y):
        i, j = g.ij(x, y)
        return 0 <= i < g.nx and 0 <= j < g.ny and not mask[j, i]

    def off_box(q, box):
        return math.hypot(max(box[0] - q[0], 0, q[0] - box[2]), max(box[1] - q[1], 0, q[1] - box[3]))

    def via_options(p, other, c):
        """(track length, skew, pad centre, via) for pad p, one per direction, shortest first"""
        n = p.GetNetname()
        pc = P(p.GetPosition())
        bb = p.GetBoundingBox()
        hx, hy = TO(bb.GetWidth()) / 2.0, TO(bb.GetHeight()) / 2.0
        ax, ay = pc[0] - c[0], pc[1] - c[1]
        la = math.hypot(ax, ay)
        ax, ay = ax / la, ay / la
        ob = other.GetBoundingBox()
        obox = (TO(ob.GetLeft()), TO(ob.GetTop()), TO(ob.GetRight()), TO(ob.GetBottom()))
        opts = []
        for dx, dy in DIRS:
            ux, uy = dx / math.hypot(dx, dy), dy / math.hypot(dx, dy)
            if ux * ax + uy * ay < -1e-6:
                continue                       # not back towards the other pad
            edge = min(hx / abs(ux) if ux else 1e9, hy / abs(uy) if uy else 1e9)
            for k in range(25):
                d = edge + 0.15 + VIA_D / 2.0 + 0.05 * k
                vp = (pc[0] + ux * d, pc[1] + uy * d)
                if not free(viablk[n], *vp):
                    continue
                vi, vj = g.ij(*vp)
                if not inplane[n][vj, vi] or off_box(vp, obox) < VIA_D / 2.0 + CLR:
                    continue
                ok = True
                s_ = edge
                while s_ < d:
                    q = (pc[0] + ux * s_, pc[1] + uy * s_)
                    if not free(trkblk[n], *q) or off_box(q, obox) < CAP_W / 2.0 + CLR:
                        ok = False
                        break
                    s_ += 0.025
                if ok:
                    opts.append((d - edge, abs(ux * ay - uy * ax), pc, vp))
                    break
        bx0, by0 = pc[0] - hx, pc[1] - hy
        bx1, by1 = pc[0] + hx, pc[1] + hy
        for t in b.GetTracks():
            if t.GetClass() != "PCB_VIA" or t.GetNetname() != n:
                continue
            vp = P(t.GetPosition())
            if off_box(vp, (bx0, by0, bx1, by1)) > 1.2:
                continue
            for start in ([(pc[0], vp[1])] if by0 + CAP_W / 2 <= vp[1] <= by1 - CAP_W / 2 else []) + \
                         ([(vp[0], pc[1])] if bx0 + CAP_W / 2 <= vp[0] <= bx1 - CAP_W / 2 else []):
                L_ = math.dist(start, vp)
                if L_ < 1e-6:
                    continue
                ux, uy = (vp[0] - start[0]) / L_, (vp[1] - start[1]) / L_
                ok = True
                s_ = 0.0
                while s_ < L_ - VIA_D / 2.0:
                    q = (start[0] + ux * s_, start[1] + uy * s_)
                    inside = bx0 <= q[0] <= bx1 and by0 <= q[1] <= by1
                    if not inside and (not free(trkblk[n], *q) or off_box(q, obox) < CAP_W / 2.0 + CLR):
                        ok = False
                        break
                    s_ += 0.025
                if ok:
                    opts.append((-1.0 + off_box(vp, (bx0, by0, bx1, by1)), 0.0, start, vp, True))
        opts = [o if len(o) == 5 else o + (False,) for o in opts]
        opts.sort(key=lambda o: (round(o[0], 3), o[1]))
        return opts

    n = int(radius / 0.1)
    spots = sorted((math.hypot(di * 0.1, dj * 0.1), di, dj) for di in range(-n, n + 1) for dj in range(-n, n + 1)
                   if math.hypot(di * 0.1, dj * 0.1) <= radius)
    for d, di, dj in spots:
        x, y = anchor[0] + di * 0.1, anchor[1] + dj * 0.1
        for rot in (90.0, 270.0, 0.0, 180.0):
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(V((x, y)))
            pads = list(fp.Pads())
            ok = True
            boxes = []
            for p in pads:
                bb = p.GetBoundingBox()
                box = (TO(bb.GetLeft()), TO(bb.GetTop()), TO(bb.GetRight()), TO(bb.GetBottom()))
                i0, j0 = g.ij(box[0], box[1])
                i1, j1 = g.ij(box[2], box[3])
                if i0 < 0 or j0 < 0 or i1 >= g.nx or j1 >= g.ny or padblk[p.GetNetname()][j0:j1 + 1, i0:i1 + 1].any():
                    ok = False
                    break
                boxes.append(box)
            if not ok:
                continue
            fp.BuildCourtyardCaches()
            own = fp.GetCourtyard(b.GetLayerID("F.CrtYd"))
            if own.OutlineCount():
                ob_ = own.BBox()
                cx0, cy0, cx1, cy1 = TO(ob_.GetLeft()), TO(ob_.GetTop()), TO(ob_.GetRight()), TO(ob_.GetBottom())
            else:
                cx0 = min(q[0] for q in boxes) - 0.25; cy0 = min(q[1] for q in boxes) - 0.25
                cx1 = max(q[2] for q in boxes) + 0.25; cy1 = max(q[3] for q in boxes) + 0.25
            if any(a < cx1 and c_ > cx0 and e < cy1 and f > cy0 for (a, e, c_, f) in crt):
                continue
            c = P(fp.GetPosition())
            o1 = via_options(pads[0], pads[1], c)
            o2 = via_options(pads[1], pads[0], c)
            picks = []
            for v1 in o1:
                for v2 in o2:
                    if seg_d(v1[3], v2[2], v2[3]) < VIA_D / 2.0 + CAP_W / 2.0 + CLR or \
                            seg_d(v2[3], v1[2], v1[3]) < VIA_D / 2.0 + CAP_W / 2.0 + CLR:
                        continue
                    if math.dist(v1[3], v2[3]) >= VIA_D + CLR:
                        picks.append((v1, v2))
            for pick in picks[:3]:
                yield x, y, rot, d, pads, pick


def seg_d(q, a_, c_):
    vx, vy = c_[0] - a_[0], c_[1] - a_[1]
    L2 = vx * vx + vy * vy
    tt = 0.0 if L2 == 0 else max(0.0, min(1.0, ((q[0] - a_[0]) * vx + (q[1] - a_[1]) * vy) / L2))
    return math.dist(q, (a_[0] + tt * vx, a_[1] + tt * vy))


def place_cap(ref, anchor):
    """the first candidate that leaves no GND island cut off (checked on a real refill, tools/gndislands.py)"""
    for x, y, rot, d, pads, pick in cap_spots(ref, anchor):
        made = []
        for p, (dl, _, pc, vp, existing) in zip(pads, pick):
            net = b.FindNet(p.GetNetname())
            t = pcbnew.PCB_TRACK(b)
            t.SetStart(V(pc)); t.SetEnd(V(vp)); t.SetWidth(MM(CAP_W)); t.SetLayer(pcbnew.F_Cu); t.SetNet(net)
            b.Add(t); KEEP.append(t); made.append(t)
            if not existing:
                v = pcbnew.PCB_VIA(b)
                v.SetPosition(V(vp)); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H)); v.SetViaType(pcbnew.VIATYPE_THROUGH)
                v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(net)
                b.Add(v); KEEP.append(v); made.append(v)
        pcbnew.ZONE_FILLER(b).Fill(b.Zones())
        cut = cut_off_islands(b)[0]
        where = "(%.2f, %.2f) rot %d, %.2f mm from (%.2f, %.2f)" % (x, y, rot, d, anchor[0], anchor[1])
        vias = ", ".join("%s %s via (%.3f, %.3f)" % (p.GetNetname(), "existing" if o[4] else "new", o[3][0], o[3][1])
                         for p, o in zip(pads, pick))
        if not cut:
            print("%s: at %s; %s" % (ref, where, vias))
            return (x, y, rot)
        print("  %s at %s (%s) would cut GND off at %s: next" % (ref, where, vias, "; ".join(
            "%s x %.1f..%.1f y %.1f..%.1f" % (b.GetLayerName(c["layer"]), c["bbox"][0], c["bbox"][2], c["bbox"][1], c["bbox"][3])
            for c in cut)))
        for t in made:
            b.Remove(t)
    raise AssertionError((ref, "no spot"))


pcbnew.ZONE_FILLER(b).Fill(b.Zones())
assert not cut_off_islands(b)[0], "the new routes cut GND off"
cap_at = {}
for ref in ("C44", "C49"):
    cap_at[ref] = place_cap(ref, cap_home[ref][0])

# ------------------------------------------------------------------ 4b. two GND stitching vias over the east runs
# East of SA2 the link runs on B.Cu along y 59.3 and 59.95 (x -16.6 to -1.7).  They cut the B.Cu pour that tied the
# GND south of them, U20's VSSA side, to the B.Cu round the shunt column.  tools/v1.2_gnddrop.py (WIN=-46,14,4,78),
# 1 A of supply return, shunt pad 2 minus VSSA: v1.1 11.2-13.0 mV, v1.2 without these vias 13.7-15.4.  A strip of F.Cu
# pour runs north-east over the runs at x -8..-6; it touched B.Cu only on the VSSA side.  One GND via from that strip
# to the B.Cu north of the runs brings it to 8.5-10.3 mV; these two to 8.2-9.9 (8.0-9.8 at a 0.1 mm step).
STITCH = [(-7.75, 58.0), (-6.25, 56.5)]
R = kr.Router(b, dru, (-10.0, 54.0, -4.0, 60.5), step=0.05)
vm = np.zeros((R.grid.ny, R.grid.nx), dtype=bool)
for ln in ("F.Cu", "In1.Cu", "In2.Cu", "B.Cu"):
    vm |= R.blocked(ln, "GND", 0.2 + VIA_D / 2.0, for_via=True)
vm |= near_mask(R, IS, ("F.Cu", "In2.Cu", "B.Cu"), KEEP_IS + VIA_D / 2.0)
holes = [P(t.GetPosition()) for t in b.GetTracks() if t.GetClass() == "PCB_VIA"]
holes += [P(p.GetPosition()) for fp in b.GetFootprints() for p in fp.Pads() if p.GetDrillSize().x > 0]
gnd_fill = {ln: [z.GetFilledPolysList(b.GetLayerID(ln)) for z in b.Zones()
                 if not z.GetIsRuleArea() and z.GetNetname() == "GND" and z.IsOnLayer(b.GetLayerID(ln))] for ln in ("F.Cu", "B.Cu")}
for x, y in STITCH:
    i, j = R.grid.ij(x, y)
    assert not vm[j, i], ((x, y), "stitch spot not clear")
    assert all(math.dist((x, y), h) >= 1.0 for h in holes), ((x, y), "stitch spot within 1 mm of a hole")
    for ln, fills in gnd_fill.items():
        for dx, dy in ((0, 0), (0.35, 0), (-0.35, 0), (0, 0.35), (0, -0.35)):
            assert any(f.Contains(V((x + dx, y + dy))) for f in fills), ((x, y), ln, "not inside the GND pour")
    v = pcbnew.PCB_VIA(b)
    v.SetPosition(V((x, y))); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H)); v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(b.FindNet("GND"))
    b.Add(v); KEEP.append(v)
    holes.append((x, y))
print("GND stitching vias over the east runs: %s" % ", ".join("(%.2f, %.2f)" % s for s in STITCH))

vias_after = vias_per_net(b)
print("vias after: BoardCOM1 %d, BoardCOM2 %d, all nets %d" % (vias_after["BoardCOM1"], vias_after["BoardCOM2"], sum(vias_after.values())))
changed = {n: (vias_before[n], vias_after[n]) for n in set(vias_before) | set(vias_after) if vias_before[n] != vias_after[n]}
print("nets whose via count changed:", changed)
if DRY:
    sys.exit(0)
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
pcbnew.SaveBoard(PCB, b)
print("saved")
