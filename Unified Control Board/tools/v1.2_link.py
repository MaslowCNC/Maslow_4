# v1.2_link.py <board dir> [--dry] [--only NET] [--keep-is MM]: the v1.2 layout change, applied to v1.1's board after
# tools/v1.2_schematic.py.  Run with KiCad 10's Python.  Kept as the record; it asserts on v1.1's copper, so it does
# not run twice.  So far it has been applied with --only BoardCOM2 (REVISIONS.md, v1.2: BoardCOM1 waits on a decision).
#
# The XY <-> G474 link moves from U20 pads 14/17 (PA2/PA3) to pads 43/44 (PA9/PA10), on U20's east side:
#  1. Each net's copper near U20 is removed; the part out to U8 stays as it was:
#       BoardCOM1 (G474 TX): kept from its via at (15.95, 47.1) (In2 / B.Cu on to U8).  Removed: the route from pad 14
#         west of U20, along In2 beside ISB1 and around the bottom edge through the bundle above the buck, and its
#         F.Cu run up to that via.
#       BoardCOM2 (G474 RX): kept from (-4.1, 56.52) on B.Cu.  Removed: the route from pad 17 under U20 (F.Cu within
#         0.15-0.18 mm of ISA1 for ~7 mm) and its B.Cu / In2 run past SA2 and SB1.
#  1b. INLA1's first stretch under U20 moves 1.85 mm further in (same layer), to free a via spot behind pad 44.
#  2. U20's pad nets follow the schematic: pad 43 BoardCOM1, pad 44 BoardCOM2, pads 14/17 unconnected.
#  3. The nets are routed again from their new pads to those junctions: 45/90 only (an A* over 45/90 moves on a grid
#     laid through the pad centre, a cost per 45 degrees of bend, no turn sharper than 90 degrees, also not where the
#     new route meets the kept one), 0.15 mm track, 0.6/0.3 vias, F.Cu and B.Cu (In2 only east of x -24.8 at 4x the
#     cost; never In1).  Clearance: each net class's rule + 0.05 mm (to Fine nets 0.15, Default 0.2, Power 0.25).  No
#     copper of the new routes, track or via, comes within --keep-is (default 1.0 mm, edge to edge) of the six sense
#     nets IS[ABC][12] on any layer; cells within 3 mm of them cost 2.5x (within 1 mm of the shunt-side S[ABC][12]
#     1.5x).  BoardCOM2 goes first, with BoardCOM1's via spot east of pad 43 held as real copper.
#  4. (BoardCOM1 only) a 3V3 via for C44 / C49: not enough yet, see REVISIONS.md.
#  5. Zones refilled, board saved.  Then DRC with schematic parity, and tools/repair.py --list for GND islands.
import sys, os, re, math, json, heapq, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pcbnew
import kirouter as kr

TO, MM = pcbnew.ToMM, pcbnew.FromMM
args = sys.argv[1:]
D = args[0].rstrip("/") + "/"
PCB = D + "Unified Control Board.kicad_pcb"
DRY = "--dry" in args
ONLY = args[args.index("--only") + 1] if "--only" in args else None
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
LAYERS = ("F.Cu", "B.Cu", "In2.Cu")
# In2 (the 3V3 plane) only east of x -24.8 (past the ends of U20's east pads), at 4x the cost of a track on
# F.Cu or B.Cu: east of U20 SA2 walls off B.Cu and the top layer has room for one track past C44 / C49 and U9_SYNC.
# v1.1's BoardCOM2 crossed SA2 on In2 at the same place.  In1 (the VCC plane) is never used.
LAYER_COST = {"F.Cu": 1.0, "B.Cu": 1.0, "In2.Cu": 4.0}
IN2_XMIN = -24.8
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
        if ln == "In2.Cu":
            m[:, :max(0, int(math.ceil((IN2_XMIN - g.x0) / g.step)))] = True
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
HOLD_NET = "BoardCOM1"
E1 = (-24.575, 57.6)    # pad 43's via: 1.25 mm straight east of the pad, 0.05 mm below its centre line
hold = []
for item in ("track", "via"):
    if item == "track":
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(V(P(pad["43"].GetPosition()))); t.SetEnd(V((E1[0], P(pad["43"].GetPosition())[1]))); t.SetWidth(MM(W))
        t.SetLayer(pcbnew.F_Cu)
    else:
        t = pcbnew.PCB_VIA(b)
        t.SetPosition(V(E1)); t.SetWidth(MM(VIA_D)); t.SetDrill(MM(VIA_H))
        t.SetViaType(pcbnew.VIATYPE_THROUGH); t.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu)
    t.SetNet(b.FindNet(HOLD_NET))
    b.Add(t); hold.append(t); KEEP.append(t)
plans = [("BoardCOM2", pad["44"]), ("BoardCOM1", pad["43"])]
for net, pd in plans:
    if net == HOLD_NET:
        for t in hold:
            b.Remove(t)
    if ONLY and net != ONLY:
        print("%s: not routed (--only %s)" % (net, ONLY))
        continue
    A = P(pd.GetPosition())
    J, jl, jd = JUNCTION[net]
    runs = route45(net, A, ((1, 0), (-1, 0)), J, jl, jd, REGION)
    assert runs, (net, "no route")
    describe(net, runs)
    add(net, runs)

# ------------------------------------------------------------------ 4. C44 / C49 keep their 3V3 plane
# BoardCOM1's In2 run closes the gap that joined a piece of the In2 3V3 plane to the rest (the piece between INHA2's
# In2 run, a GND In2 track, SA1, SB1 and the new run).  It holds the 3V3 vias of C44 (-21.03, 57.21) and C49
# (-18.3, 58.0) (1 uF + 100 nF on 3V3, east of U20), their only plane connections.  Their 3V3 pads are joined by a
# top-layer track at y 58.0, just south of the run: a new 3V3 via on that track, 0.4 mm below it, lands in the main
# plane and ties the piece (through the two old vias) back to the rest.
# (Not enough yet: the new via lands in a second piece cut off between the run and TEMP2's In2 run.)
if ONLY != "BoardCOM2":
    LINK = [(-20.7, 58.0), (-19.3, 58.0)]
    assert any(t.GetClass() == "PCB_TRACK" and t.GetNetname() == "3V3" and
               sorted([P(t.GetStart()), P(t.GetEnd())]) == sorted(LINK) for t in b.GetTracks()), "C44-C49 3V3 link moved?"
    STITCH = [(-20.0, 58.0), (-20.0, 58.4)]
    t = pcbnew.PCB_TRACK(b)
    t.SetStart(V(STITCH[0])); t.SetEnd(V(STITCH[1])); t.SetWidth(MM(0.3)); t.SetLayer(pcbnew.F_Cu); t.SetNet(b.FindNet("3V3"))
    b.Add(t); KEEP.append(t)
    v = pcbnew.PCB_VIA(b)
    v.SetPosition(V(STITCH[-1])); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H)); v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(b.FindNet("3V3"))
    b.Add(v); KEEP.append(v)
    print("C44/C49: new 3V3 via at (%.2f, %.2f)" % STITCH[-1])

vias_after = vias_per_net(b)
print("vias after: BoardCOM1 %d, BoardCOM2 %d, all nets %d" % (vias_after["BoardCOM1"], vias_after["BoardCOM2"], sum(vias_after.values())))
changed = {n: (vias_before[n], vias_after[n]) for n in set(vias_before) | set(vias_after) if vias_before[n] != vias_after[n]}
print("nets whose via count changed:", changed)
if DRY:
    sys.exit(0)
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
pcbnew.SaveBoard(PCB, b)
print("saved")
