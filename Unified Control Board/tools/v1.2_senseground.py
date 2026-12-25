# v1.2_senseground.py <board dir> [--dry]: the v1.2 sense-ground fix, applied after tools/v1.2_link.py.  Run with KiCad
# 10's Python.  Kept as the record; it asserts on the copper it replaces, so it does not run twice.
#
# v1.1's route review put three slow signals on B.Cu between U20's west side and the shunt column: VAC_CONTROL (down
# x -33.6 from y 22 to 42), TEMP2 and DETECTORLED (from (-33.6, 43.1) north-east to the column).  That B.Cu was the
# path that tied U20's VSSA to the shunts on v1.0; with it cut, the PGAs' reference moved downstream of the shunts for
# the supply return (board 3's common offset) and towards motor 1's shunts (the motor-to-motor coupling).  REVISIONS.md,
# v1.2, "The sense ground: what v1.1 changed, and the options".
#
# Each net comes down from U20 to a via near (-33, 43) and only there drops to B.Cu.  Here:
#  1. Each net's B.Cu stretch inside the box below is removed (and VAC_CONTROL's diagonal on to (-27.82, 16.44)).
#  2. Each is routed again from that via to where its kept route goes on: VAC_CONTROL to (-27.82, 16.44) on B.Cu,
#     heading north; DETECTORLED to its via at (-21.94, 29.26); TEMP2 to RT2 pad 1.  45/90 only (the A* of
#     tools/v1.2_link.py), F.Cu, In2 or B.Cu, never In1; never B.Cu inside the box; never through an In2 GND island
#     (In2 elsewhere is the 3V3 plane, which these runs may slot); F.Cu inside the box at 3x the cost; each net class's
#     clearance + 0.05 mm; 1 mm from the IS* nets on every layer.  The nets keep their track widths.
#  3. Zones refilled, GND islands checked (tools/gndislands.py), board saved.  Then DRC with schematic parity, the In2
#     3V3 pieces, via counts and tools/v1.2_gnddrop.py.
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
b = pcbnew.LoadBoard(PCB)
dru = open(D + "Unified Control Board.kicad_dru").read()
KEEP = []

BOX = (-38.0, 17.0, -17.0, 46.0)     # B.Cu stays GND here (x0, y0, x1, y1)
REGION = (-41.0, 8.0, -13.0, 47.0)   # where the router works
LAYERS = ("F.Cu", "In2.Cu", "B.Cu")
COST = {"F.Cu": 1.0, "In2.Cu": 1.2, "B.Cu": 1.5}
F_IN_BOX = 3.0
VIA_D, VIA_H = 0.6, 0.3
MARGIN = 0.05
STEP, BEND, VIA_COST = 0.05, 0.6, 5.0
KEEP_IS, SOFT_IS, SOFT_S = 1.0, 3.0, 1.0
IS = re.compile(r"IS[ABC][12]")
SHUNT = re.compile(r"S[ABC][12]")
FINE = re.compile(r"IN[HL][ABC][12]|IS[ABC][12]|TEMP[12]|VBUS_SENSE|SPINDLE_.*|SWDIO|SWCLK|BoardCOM.*|BEAMBREAK|"
                  r"DETECTORLED|VAC_CONTROL|LED_A|SDA.*|SCL.*")
DIRS = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]


def P(v):
    return (TO(v.x), TO(v.y))


def V(p):
    return pcbnew.VECTOR2I(MM(p[0]), MM(p[1]))


def in_box(p):
    return BOX[0] <= p[0] <= BOX[2] and BOX[1] <= p[1] <= BOX[3]


def vias_per_net(board):
    c = collections.Counter()
    for t in board.GetTracks():
        if t.GetClass() == "PCB_VIA":
            c[t.GetNetname()] += 1
    return c


# ------------------------------------------------------------------ 1. the stretches to replace
# net: (via where the new route starts, [(layer, segment)] to remove (exact, as v1.2 has them), [vias to remove],
#       track width, goal, goal layer (None: any, the goal being a via), direction the kept run leaves the goal in)
# DETECTORLED also loses its F.Cu run from the column back north to its via at (-17.74, 10.46): it only went to the
# column to meet the B.Cu stretch.  Its new route ends at that via, where it goes on east on In2.
CUT = {
    "VAC_CONTROL": ((-34.65, 43.44),
                    [("B.Cu", (-34.65, 42.92), (-34.65, 43.44)), ("B.Cu", (-33.57, 41.84), (-34.65, 42.92)),
                     ("B.Cu", (-33.57, 22.19), (-33.57, 41.84)), ("B.Cu", (-27.82, 16.44), (-33.57, 22.19))],
                    [], 0.1, (-27.82, 16.44), "B.Cu", (0, -1)),
    "DETECTORLED": ((-33.59, 43.16),
                    [("B.Cu", (-33.59, 43.16), (-33.59, 42.41)), ("B.Cu", (-33.59, 42.41), (-31.79, 40.61)),
                     ("B.Cu", (-31.79, 40.61), (-30.99, 40.61)), ("B.Cu", (-30.99, 40.61), (-30.84, 40.46)),
                     ("B.Cu", (-30.84, 40.46), (-30.84, 37.86)), ("B.Cu", (-30.84, 37.86), (-23.39, 30.41)),
                     ("B.Cu", (-23.39, 30.41), (-22.24, 30.41)), ("B.Cu", (-22.24, 30.41), (-21.94, 30.11)),
                     ("B.Cu", (-21.94, 30.11), (-21.94, 29.26)),
                     ("F.Cu", (-20.84, 28.16), (-21.94, 29.26)), ("F.Cu", (-20.84, 13.56), (-20.84, 28.16)),
                     ("F.Cu", (-17.74, 10.46), (-20.84, 13.56))],
                    [(-21.94, 29.26)], 0.2, (-17.74, 10.46), None, None),
    "TEMP2": ((-32.70, 43.10),
              [("B.Cu", (-32.70, 43.10), (-24.10, 34.50)), ("B.Cu", (-24.10, 34.50), (-22.30, 34.50)),
               ("B.Cu", (-22.30, 34.50), (-21.40, 33.60)), ("B.Cu", (-21.40, 33.60), (-21.40, 27.25)),
               ("B.Cu", (-21.40, 27.25), (-23.65, 25.00)), ("B.Cu", (-23.65, 25.00), (-23.65, 24.50)),
               ("B.Cu", (-23.65, 24.50), (-23.40, 24.25)), ("B.Cu", (-23.40, 24.25), (-17.85, 24.25))],
              [], 0.1, None, "B.Cu", None),        # goal: RT2 pad 1, filled in below
}
rt2 = [p for p in b.FindFootprintByReference("RT2").Pads() if p.GetNumber() == "1"][0]
assert rt2.GetNetname() == "TEMP2"
CUT["TEMP2"] = CUT["TEMP2"][:4] + (P(rt2.GetPosition()),) + CUT["TEMP2"][5:]

vias_before = vias_per_net(b)
removed = {}
for net, (via, segs, cut_vias, w, goal, gl, gd) in CUT.items():
    gone = []
    for t in list(b.GetTracks()):
        if t.GetNetname() != net:
            continue
        if t.GetClass() == "PCB_VIA":
            if any(math.dist(P(t.GetPosition()), q) < 0.01 for q in cut_vias):
                gone.append(t)
            continue
        a, c = P(t.GetStart()), P(t.GetEnd())
        for ln, s0, s1 in segs:
            if b.GetLayerName(t.GetLayer()) == ln and ((math.dist(a, s0) < 0.01 and math.dist(c, s1) < 0.01) or
                                                       (math.dist(a, s1) < 0.01 and math.dist(c, s0) < 0.01)):
                gone.append(t)
    assert len(gone) == len(segs) + len(cut_vias), (net, "copper not as on v1.2", len(gone), len(segs) + len(cut_vias))
    assert any(t.GetClass() == "PCB_VIA" and t.GetNetname() == net and math.dist(P(t.GetPosition()), via) < 0.01
               for t in b.GetTracks()), (net, "no via at", via)
    removed[net] = collections.Counter()
    for t in gone:
        if t.GetClass() != "PCB_VIA":
            removed[net][b.GetLayerName(t.GetLayer())] += TO(t.GetLength())
        b.Remove(t)
        KEEP.append(t)
    print("%s: removed %d segments (%s mm) and %d vias, from its via at (%.2f, %.2f)" % (
        net, len(segs), {k: round(v, 2) for k, v in removed[net].items()}, len(cut_vias), via[0], via[1]))


# ------------------------------------------------------------------ 2. the 45/90 router (as tools/v1.2_link.py)
def cls_clr(net):
    if FINE.fullmatch(net or ""):
        return 0.10
    if kr.POWER_RE.fullmatch(net or ""):
        return 0.20
    return 0.15


def near_mask(R, rx, layer_names, amount):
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


def class_mask(R, ln, own, add):
    """cells within (rule + MARGIN + add) of copper of Default / Power / Motor nets (R.blocked covers the Fine rule)"""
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


def in2_gnd_mask(R, add):
    """In2 GND islands (grown by their 0.2 mm clearance + MARGIN + add): a run there would cut GND"""
    g = R.grid
    m = np.zeros((g.ny, g.nx), dtype=bool)
    L = R.L["In2.Cu"]
    for z in b.Zones():
        if z.GetIsRuleArea() or z.GetNetname() != "GND" or not z.IsOnLayer(L) or not R._near(z):
            continue
        ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(L))
        ps.Inflate(MM(0.2 + MARGIN + add), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
        for pts in kr.poly_outlines(ps):
            g.fill(m, pts)
    return m


def route(net, A, Z, z_layer, z_dir, w):
    """from a via at A (any layer, any direction) to Z: on z_layer (None = any layer, Z being a via), arriving no
    sharper than 90 degrees to z_dir when given.  Returns [(layer, [points])], a via between consecutive runs."""
    x0 = A[0] - math.ceil((A[0] - REGION[0]) / STEP) * STEP
    y0 = A[1] - math.ceil((A[1] - REGION[1]) / STEP) * STEP
    R = kr.Router(b, dru, (x0, y0, REGION[2], REGION[3]), step=STEP)
    g = R.grid
    jj, ii = np.mgrid[0:g.ny, 0:g.nx]
    xs, ys = g.x0 + ii * g.step, g.y0 + jj * g.step
    box = (xs >= BOX[0]) & (xs <= BOX[2]) & (ys >= BOX[1]) & (ys <= BOX[3])
    blk, cost = [], []
    for ln in LAYERS:
        m = R.blocked(ln, net, 0.10 + MARGIN + w / 2.0) | class_mask(R, ln, net, w / 2.0) | near_mask(R, IS, (ln,), KEEP_IS + w / 2.0)
        c = np.full((g.ny, g.nx), COST[ln])
        if ln == "B.Cu":                  # the box is banned, except within 1.5 mm of a goal on B.Cu (RT2's pad)
            m |= box & ~((z_layer == "B.Cu") & (np.hypot(xs - Z[0], ys - Z[1]) <= 1.5))
        if ln == "F.Cu":
            c[box] *= F_IN_BOX
        if ln == "In2.Cu":
            m |= in2_gnd_mask(R, w / 2.0)
        c[near_mask(R, IS, (ln,), SOFT_IS + w / 2.0)] *= 2.5
        c[near_mask(R, SHUNT, (ln,), SOFT_S + w / 2.0)] *= 1.5
        blk.append(m)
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
    for fp in b.GetFootprints():          # no via in or beside a pad, the net's own included
        for p in fp.Pads():
            if p.GetNetname() == net and R._near(fp):
                for ln_ in ("F.Cu", "B.Cu"):
                    if p.IsOnLayer(R.L[ln_]):
                        for pts in R._grow(p, R.L[ln_], 0.1 + VIA_D / 2.0):
                            g.fill(vb, pts)
    vcost = np.where(box, 2.0 * VIA_COST, VIA_COST)
    si, sj = g.ij(*A)
    gi, gj = g.ij(*Z)
    zl = LAYERS.index(z_layer) if z_layer else None
    zd = DIRS.index(z_dir) if z_dir else None
    for k in range(len(LAYERS)):
        blk[k][max(0, sj - 1):sj + 2, max(0, si - 1):si + 2] = False      # the start via is ours
        if zl is None or k == zl:
            blk[k][max(0, gj - 1):gj + 2, max(0, gi - 1):gi + 2] = False
    st = g.step

    def h(i, j):
        dx, dy = abs(i - gi), abs(j - gj)
        return (max(dx, dy) + 0.41421356 * min(dx, dy)) * st
    best, prev, pq = {}, {}, []
    for k in range(len(LAYERS)):
        s = (k, si, sj, -1)
        best[s] = 0.0
        pq.append((h(si, sj), 0.0, s))
    heapq.heapify(pq)
    found = None
    while pq:
        f, c, s = heapq.heappop(pq)
        if c > best.get(s, 1e18) + 1e-9:
            continue
        l, i, j, d = s
        if i == gi and j == gj and d >= 0 and (zl is None or l == zl) and (zd is None or min((zd - d) % 8, (d - zd) % 8) <= 2):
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
            t = (l, ni, nj, nd)
            nc = c + st * (1.41421356 if di and dj else 1.0) * cost[l][nj, ni] + pen
            if nc < best.get(t, 1e18) - 1e-12:
                best[t] = nc
                prev[t] = s
                heapq.heappush(pq, (nc + h(ni, nj), nc, t))
        if d >= 0 and not vb[j, i]:
            for l2 in range(len(LAYERS)):
                if l2 != l and not blk[l2][j, i]:
                    t = (l2, i, j, -1)
                    nc = c + vcost[j, i]
                    if nc < best.get(t, 1e18) - 1e-12:
                        best[t] = nc
                        prev[t] = s
                        heapq.heappush(pq, (nc + h(i, j), nc, t))
        if len(best) > 8_000_000:
            return None
    if not found:
        return None
    cells = [found]
    while cells[-1] in prev:
        cells.append(prev[cells[-1]])
    cells.reverse()
    runs = []
    for l, i, j, d in cells:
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
        out.append([LAYERS[l], [list(g.xy(i, j)) for i, j, _ in pts]])
    out[0][1][0] = [A[0], A[1]]
    # land exactly on Z: stretch the last run's last two non-parallel segments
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
        assert done, (net, "could not land on the goal")
    last[-1] = [Z[0], Z[1]]
    return [(ln, [tuple(p) for p in pts]) for ln, pts in out]


def add(net, runs, w):
    ni = b.FindNet(net)
    made = []
    for k, (ln, pts) in enumerate(runs):
        for p, q in zip(pts, pts[1:]):
            if math.dist(p, q) < 1e-4:
                continue
            t = pcbnew.PCB_TRACK(b)
            t.SetStart(V(p)); t.SetEnd(V(q)); t.SetWidth(MM(w)); t.SetLayer(b.GetLayerID(ln)); t.SetNet(ni)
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
    off = 0.0
    for ln, pts in runs:
        for p, q in zip(pts, pts[1:]):
            if math.dist(p, q) > 1e-6:
                a = math.degrees(math.atan2(q[1] - p[1], q[0] - p[0])) % 45
                off = max(off, min(a, 45 - a))
    print("%s new route: %s mm, %d vias, worst off-angle %.3f deg" % (net, {k: round(v, 2) for k, v in total.items()}, len(runs) - 1, off))
    for ln, pts in runs:
        print("   %s %s" % (ln, " ".join("(%.3f,%.3f)" % p for p in pts)))
    on_b_in_box = [p for ln, pts in runs if ln == "B.Cu" for p in pts if in_box(p) and math.dist(p, CUT[net][4]) > 1.5]
    assert not on_b_in_box, (net, "B.Cu inside the box", on_b_in_box)


ORDER = ("VAC_CONTROL", "DETECTORLED", "TEMP2")
for net in ORDER:
    via, segs, cut_vias, w, goal, gl, gd = CUT[net]
    runs = route(net, via, goal, gl, gd, w)
    assert runs, (net, "no route")
    describe(net, runs)
    add(net, runs, w)

# a via of these nets left with copper on one layer only (DETECTORLED's at (-33.59, 43.16): In2 in, In2 out) goes
for net in CUT:
    for v in [t for t in b.GetTracks() if t.GetClass() == "PCB_VIA" and t.GetNetname() == net]:
        c, rad = P(v.GetPosition()), TO(v.GetWidth(pcbnew.F_Cu)) / 2
        ends = [(t, k) for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and t.GetNetname() == net
                for k, e in enumerate((P(t.GetStart()), P(t.GetEnd()))) if math.dist(e, c) <= rad + 1e-3]
        on_pad = any(p.GetNetname() == net and p.HitTest(v.GetPosition()) for fp in b.GetFootprints() for p in fp.Pads())
        if len({t.GetLayer() for t, k in ends}) == 1 and not on_pad:
            for t, k in ends:
                (t.SetStart if k == 0 else t.SetEnd)(V(c))
            b.Remove(v)
            KEEP.append(v)
            print("%s: via at (%.2f, %.2f) has copper on %s only: removed" % (net, c[0], c[1], b.GetLayerName(ends[0][0].GetLayer())))

pcbnew.ZONE_FILLER(b).Fill(b.Zones())
cut = cut_off_islands(b)[0]
assert not cut, ("GND islands cut off", cut)
vias_after = vias_per_net(b)
print("vias: %s; all nets %d -> %d" % (", ".join("%s %d -> %d" % (n, vias_before[n], vias_after[n]) for n in CUT),
                                      sum(vias_before.values()), sum(vias_after.values())))
changed = {n: (vias_before[n], vias_after[n]) for n in set(vias_before) | set(vias_after) if vias_before[n] != vias_after[n]}
print("nets whose via count changed:", changed)
if DRY:
    sys.exit(0)
pcbnew.SaveBoard(PCB, b)
print("saved")
