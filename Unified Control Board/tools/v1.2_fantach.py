# v1.2_fantach.py <board dir> [--dry]: layout half of the v1.2 vacuum-fan tach change, after tools/v1.2_fantach_sch.py.
# Run with KiCad 10's Python.  Kept as the record; it asserts on the copper it changes, so it does not run twice.
#  1. CN10 (JST B3B-XH-2 on the board tab cut for it, bottom side) becomes a Molex Nano-Fit 2x2 vertical header
#     (Connector_Molex:Molex_Nano-Fit_105310-xx04_2x02_P2.50mm_Vertical), centred on the same tab, same side and angle:
#     1 VAC_CONTROL, 2 VCC (In1 plane), 3 VAC_TACH, 4 GND (pours).  Its courtyard stays inside the old one's.
#  2. VAC_CONTROL's last segment, into the old pad 1, is routed again to the new pad 1.
#  3. R179 (10k, VAC_TACH pull-up to 3V3), C166 (1nF, VAC_TACH to GND) and R180 (1k, VAC_CONTROL to GND), 0402 on the
#     top side next to the tab, each at the nearest free spot to an anchor: pads clear of other nets, courtyards clear,
#     1.5 mm from CN10's through-hole pads (hand / selective soldering); R179's 3V3 pad gets its own via into In2's 3V3
#     plane, and C166's and R180's GND pads their own GND vias (the tach stubs can wall a pad off from the top pour).
#     Their fields are set out as on the board's other 0402s (reference on F.Fab, the rest hidden on F.Fab), and CN10's
#     as on the old CN10 (hidden, mirrored on the bottom): fields added from Python land visible on the silkscreen.
#  4. Short 45/90 stubs from R179 to CN10 pin 3 and C166 to R179.  R180 taps VAC_CONTROL's B.Cu run with a via at the
#     nearest 45/90 point (a stub to pin 1 on F.Cu ran between pins 2 and 4 and left pin 4 one thermal spoke on F.Cu).
#     VAC_TACH from U20 pin 6 (PF1, west side) to C166, so the tach runs CN10 -> R179 -> C166 -> U20: 45/90, F.Cu / In2
#     / B.Cu (never In1), straight out of U20's pad first, no B.Cu west of the shunt column (x -46..-17, y 17..66: the
#     ground path from VSSA to the shunts, tools/v1.2_senseground.py) and F.Cu there at 3x the cost, never through an In2
#     GND island, 1 mm from the IS* nets, within 6 mm of VAC_CONTROL's copper (the fan's PWM, routed already; C166 keeps
#     the PWM edges it couples in under 0.1 V).  The long run hugs VAC_CONTROL on its layer (3x the cost elsewhere), so
#     the two share one slot: on In2 beside it west of the shunt column, on B.Cu beside it for 12 mm north of there,
#     then on In2 on its own to the tab (VAC_CONTROL's B.Cu run has no room beside it at two pinch points; at 5x the
#     route dropped into In2 right under it there, 7 vias).  Run on its own all the way, it enclosed a 3 mm strip of
#     In2's 3V3 plane beside VAC_CONTROL, which the filler removed (170 mm2); on F.Cu beside VAC_CONTROL's B.Cu run it
#     cut the main GND in two.
#  5. C16's GND pad (VCC decoupling, bottom side) gets a straight track into the B.Cu pour and on to the nearest GND
#     via: R179's 3V3 via took one of its two thermal spokes.
#  6. Zones refilled, GND islands checked, board saved.  The project file gets VAC_TACH in the Fine net class.
import sys, os, re, math, json, heapq, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pcbnew
import kirouter as kr
from gndislands import cut_off_islands

TO, MM = pcbnew.ToMM, pcbnew.FromMM
args = sys.argv[1:]
D = args[0].rstrip("/") + "/"
PCB = D + "Unified Control Board.kicad_pcb"
PRO = D + "Unified Control Board.kicad_pro"
SCH = D + "Unified Control Board.kicad_sch"
DRY = "--dry" in args
KFP = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/"
b = pcbnew.LoadBoard(PCB)
dru = open(D + "Unified Control Board.kicad_dru").read()
KEEP = []

BOX = (-46.0, 17.0, -17.0, 66.0)   # B.Cu stays GND here: west of the shunt column, round U20
LAYERS = ("F.Cu", "In2.Cu", "B.Cu")
COST = {"F.Cu": 1.0, "In2.Cu": 1.2, "B.Cu": 1.2}
F_IN_BOX = 3.0
VIA_D, VIA_H = 0.6, 0.3
MARGIN = 0.05
STEP, BEND, VIA_COST = 0.05, 0.6, 5.0
KEEP_IS, SOFT_IS, SOFT_S = 1.0, 3.0, 1.0
CORRIDOR = 6.0
HUG_BAND, HUG_PEN = 0.30, 3.0     # the band beside VAC_CONTROL's clearance (mm) at 1x; elsewhere 3x
IS = re.compile(r"IS[ABC][12]")
SHUNT = re.compile(r"S[ABC][12]")
FINE = re.compile(r"IN[HL][ABC][12]|IS[ABC][12]|TEMP[12]|VBUS_SENSE|SPINDLE_.*|SWDIO|SWCLK|BoardCOM.*|BEAMBREAK|"
                  r"DETECTORLED|VAC_CONTROL|VAC_TACH|LED_A|SDA.*|SCL.*")
DIRS = [(1, 0), (1, 1), (0, 1), (-1, 1), (-1, 0), (-1, -1), (0, -1), (1, -1)]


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


def sch_uuid(ref):
    s = open(SCH, encoding="utf-8").read()
    m = re.search(r'\(uuid "([^"]+)"\)\s*\(property "Reference" "%s"' % ref, s)
    assert m, (ref, "not in the root schematic")
    return m.group(1)


def net_named(name):
    ni = b.FindNet(name)
    if ni is None:
        ni = pcbnew.NETINFO_ITEM(b, name)
        b.Add(ni)
        KEEP.append(ni)
    return ni


# ------------------------------------------------------------------ 0. the state this applies to
old = b.FindFootprintByReference("CN10")
assert old.GetFPIDAsString() == "ProPrj_Dri-easyedapro:CONN-TH_B3B-XH-2-LF-SN" and old.IsFlipped(), "CN10 is not v1.2's XH-3"
op = {p.GetNumber(): (P(p.GetPosition()), p.GetNetname()) for p in old.Pads()}
assert [op[k][1] for k in "123"] == ["VAC_CONTROL", "VCC", "GND"]
u20 = b.FindFootprintByReference("U20")
pad6 = [p for p in u20.Pads() if p.GetNumber() == "6"][0]
assert pad6.GetNetname() == "unconnected-(U20-PF1-Pad6)"
vias_before = vias_per_net(b)

# the tab's frame: origin at the old pad 2, u along the old pin row (pin 1 -> pin 3), v inwards
o = op["2"][0]
ux, uy = op["3"][0][0] - op["1"][0][0], op["3"][0][1] - op["1"][0][1]
L = math.hypot(ux, uy)
ux, uy = ux / L, uy / L
vx, vy = -uy, ux
if (o[0] + vx) ** 2 + (o[1] + vy) ** 2 > o[0] ** 2 + o[1] ** 2:
    vx, vy = -vx, -vy


def at(du, dv):
    return (o[0] + du * ux + dv * vx, o[1] + du * uy + dv * vy)


# ------------------------------------------------------------------ 1. CN10
NAME = "Molex_Nano-Fit_105310-xx04_2x02_P2.50mm_Vertical"
new = pcbnew.FootprintLoad(KFP + "Connector_Molex.pretty", NAME)
new.SetParent(b)
new.SetFPID(pcbnew.LIB_ID("Connector_Molex", NAME))
new.Flip(new.GetPosition(), pcbnew.FLIP_DIRECTION_TOP_BOTTOM)
new.SetOrientationDegrees(old.GetOrientationDegrees())
four = [p for p in new.Pads() if p.GetNumber() in ("1", "2", "3", "4")]
cx = sum(TO(p.GetPosition().x) for p in four) / 4
cy = sum(TO(p.GetPosition().y) for p in four) / 4
tx, ty = at(1.43, 0.0)                    # the pad square's centre: courtyard centred on the tab (u -4.9..4.9)
new.Move(V((tx - cx, ty - cy)))
new.SetReference("CN10")
new.SetValue("105310-1104")
new.SetPath(old.GetPath())
new.SetSheetname(old.GetSheetname())
new.SetSheetfile(old.GetSheetfile())
for k, v in (("Datasheet", "https://www.molex.com/pdm_docs/sd/1053101104_sd.pdf"),
             ("Description", "Vacuum fan: 1 PWM (VAC_CONTROL), 2 VCC 36 V, 3 tach (VAC_TACH), 4 GND. Plug: housing 105308-1204, terminals 105300"),
             ("MPN", "105310-1104"), ("Manufacturer", "Molex"), ("Supplier Part", "C5271185"), ("Supplier", "LCSC")):
    new.SetField(k, v)
ref_old = old.Reference()
new.Reference().SetPosition(ref_old.GetPosition())
new.Reference().SetTextAngle(ref_old.GetTextAngle())


def tidy_fields(fp, ref_on_fab):
    """the board's style: fields other than the reference hidden on the Fab layer; the reference on Fab (the 0402s)
    or hidden (CN10, as the old one); mirrored on the bottom side.  KiCad adds fields from Python visible, on the
    silkscreen, unmirrored."""
    back = fp.IsFlipped()
    fab = pcbnew.B_Fab if back else pcbnew.F_Fab
    for f in fp.GetFields():
        n = f.GetName()
        if n == "KiLib_Generator":
            continue
        f.SetMirrored(back)
        if n == "Reference":
            f.SetVisible(ref_on_fab)
            if ref_on_fab:
                f.SetLayer(fab)
        else:
            f.SetVisible(False)
            f.SetLayer(fab)
            if n not in ("Value",):
                f.SetPosition(fp.GetPosition())


tidy_fields(new, False)
NETS = {"1": "VAC_CONTROL", "2": "VCC", "3": "VAC_TACH", "4": "GND"}
for p in new.Pads():
    if p.GetNumber() in NETS:
        p.SetNet(net_named(NETS[p.GetNumber()]))
b.Remove(old)
KEEP.append(old)
b.Add(new)
KEEP.append(new)
npad = {p.GetNumber(): p for p in new.Pads() if p.GetNumber()}
print("CN10: B3B-XH-2 -> Nano-Fit 105310-1104 at (%.2f, %.2f); pads %s" % (
    tx, ty, ", ".join("%s %s (%.2f, %.2f)" % (k, NETS[k], *P(npad[k].GetPosition())) for k in "1234")))

# ------------------------------------------------------------------ 2. VAC_CONTROL's last segment
ends_in_old = []
for t in list(b.GetTracks()):
    if t.GetClass() == "PCB_TRACK":
        for e in (P(t.GetStart()), P(t.GetEnd())):
            for k, (pp, n) in op.items():
                if math.dist(e, pp) < 0.05 and t.GetNetname() == n:
                    ends_in_old.append((t, k))
assert [k for t, k in ends_in_old] == ["1"], ("copper into the old CN10 pads", [(t.GetNetname(), k) for t, k in ends_in_old])
last = ends_in_old[0][0]
a, c = P(last.GetStart()), P(last.GetEnd())
vac_end = a if math.dist(c, op["1"][0]) < 0.05 else c
vac_layer = b.GetLayerName(last.GetLayer())
b.Remove(last)
KEEP.append(last)
prev = [t for t in b.GetTracks() if t.GetClass() == "PCB_TRACK" and t.GetNetname() == "VAC_CONTROL" and b.GetLayerName(t.GetLayer()) == vac_layer
        and (math.dist(P(t.GetStart()), vac_end) < 0.01 or math.dist(P(t.GetEnd()), vac_end) < 0.01)]
assert len(prev) == 1
s0 = P(prev[0].GetStart()) if math.dist(P(prev[0].GetEnd()), vac_end) < 0.01 else P(prev[0].GetEnd())
d = (vac_end[0] - s0[0], vac_end[1] - s0[1])
vac_dir = (int(round(d[0] / math.hypot(*d) * 1.5)) and int(math.copysign(1, d[0])), int(round(d[1] / math.hypot(*d) * 1.5)) and int(math.copysign(1, d[1])))
print("VAC_CONTROL: last segment into the old pad 1 removed; it now ends at (%.2f, %.2f) on %s, heading %s" % (vac_end[0], vac_end[1], vac_layer, vac_dir))


# ------------------------------------------------------------------ 3. router helpers (as tools/v1.2_senseground.py)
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
        Ly = R.L[ln]
        for fp in b.GetFootprints():
            if not R._near(fp):
                continue
            for p in fp.Pads():
                if p.IsOnLayer(Ly) and rx.fullmatch(p.GetNetname() or ""):
                    for pts in R._grow(p, Ly, amount):
                        g.fill(m, pts)
        for t in b.GetTracks():
            if R._near(t) and rx.fullmatch(t.GetNetname() or "") and (t.GetClass() == "PCB_VIA" or t.GetLayer() == Ly):
                for pts in R._grow(t, Ly, amount):
                    g.fill(m, pts)
    return m


def class_mask(R, ln, own, add):
    g = R.grid
    m = np.zeros((g.ny, g.nx), dtype=bool)
    Ly = R.L[ln]
    for fp in b.GetFootprints():
        if not R._near(fp):
            continue
        for p in fp.Pads():
            n = p.GetNetname()
            if p.IsOnLayer(Ly) and n != own and cls_clr(n) > 0.10 and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH:
                for pts in R._grow(p, Ly, cls_clr(n) + MARGIN + add):
                    g.fill(m, pts)
    for t in b.GetTracks():
        n = t.GetNetname()
        if R._near(t) and n != own and cls_clr(n) > 0.10 and (t.GetClass() == "PCB_VIA" or t.GetLayer() == Ly):
            for pts in R._grow(t, Ly, cls_clr(n) + MARGIN + add):
                g.fill(m, pts)
    bg = R.BACKGROUND[ln]
    for z in b.Zones():
        n = z.GetNetname()
        if z.GetIsRuleArea() or not z.IsOnLayer(Ly) or not R._near(z) or n == own or cls_clr(n) <= 0.10:
            continue
        if bg is None or n in bg:
            continue
        ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(Ly))
        ps.Inflate(MM(cls_clr(n) + MARGIN + add), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
        for pts in kr.poly_outlines(ps):
            g.fill(m, pts)
    return m


def in2_gnd_mask(R, add):
    g = R.grid
    m = np.zeros((g.ny, g.nx), dtype=bool)
    Ly = R.L["In2.Cu"]
    for z in b.Zones():
        if z.GetIsRuleArea() or z.GetNetname() != "GND" or not z.IsOnLayer(Ly) or not R._near(z):
            continue
        ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(Ly))
        ps.Inflate(MM(0.2 + MARGIN + add), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
        for pts in kr.poly_outlines(ps):
            g.fill(m, pts)
    return m


def route(net, A, A_layers, A_dir, straight, Z, Z_layers, Z_dir, w, region, corridor=None, layer_cost=None, hug=None):
    """45/90 A* from A (on A_layers; leaving in A_dir for `straight` mm when given) to Z (on Z_layers; arriving no
    sharper than 90 degrees to Z_dir when given).  corridor: copper items to stay within CORRIDOR mm of.  hug: copper
    items to run beside: on each layer, cells more than HUG_BAND mm outside their clearance cost HUG_PEN times as
    much.  Returns [(layer, [points])], a via between consecutive runs."""
    x0 = A[0] - math.ceil((A[0] - region[0]) / STEP) * STEP
    y0 = A[1] - math.ceil((A[1] - region[1]) / STEP) * STEP
    R = kr.Router(b, dru, (x0, y0, region[2], region[3]), step=STEP)
    g = R.grid
    jj, ii = np.mgrid[0:g.ny, 0:g.nx]
    xs, ys = g.x0 + ii * g.step, g.y0 + jj * g.step
    box = (xs >= BOX[0]) & (xs <= BOX[2]) & (ys >= BOX[1]) & (ys <= BOX[3])
    allowed = None
    if corridor:
        allowed = np.zeros((g.ny, g.nx), dtype=bool)
        for it in corridor:
            for ln in LAYERS:
                if it.GetClass() == "PCB_VIA" or it.IsOnLayer(R.L[ln]):
                    for pts in R._grow(it, R.L[ln], CORRIDOR):
                        g.fill(allowed, pts)
                    break
        allowed |= (np.hypot(xs - A[0], ys - A[1]) <= 4.0) | (np.hypot(xs - Z[0], ys - Z[1]) <= 4.0)
    blk, cost = [], []
    for ln in LAYERS:
        m = R.blocked(ln, net, 0.10 + MARGIN + w / 2.0) | class_mask(R, ln, net, w / 2.0) | near_mask(R, IS, (ln,), KEEP_IS + w / 2.0)
        c = np.full((g.ny, g.nx), (layer_cost or COST)[ln])
        if ln == "B.Cu":
            m |= box
        if ln == "F.Cu":
            c[box] *= F_IN_BOX
        if ln == "In2.Cu":
            m |= in2_gnd_mask(R, w / 2.0)
        if allowed is not None:
            m |= ~allowed
        c[near_mask(R, IS, (ln,), SOFT_IS + w / 2.0)] *= 2.5
        c[near_mask(R, SHUNT, (ln,), SOFT_S + w / 2.0)] *= 1.5
        if hug:
            band = np.zeros((g.ny, g.nx), dtype=bool)
            for it in hug:
                if it.GetClass() == "PCB_VIA" or it.IsOnLayer(R.L[ln]):
                    for pts in R._grow(it, R.L[ln], 0.10 + MARGIN + w / 2.0 + HUG_BAND):
                        g.fill(band, pts)
            c[~band] *= HUG_PEN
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
    for fp in b.GetFootprints():          # no via in or beside any pad, the net's own included
        if not R._near(fp):
            continue
        for p in fp.Pads():
            for ln_ in ("F.Cu", "B.Cu"):
                if p.IsOnLayer(R.L[ln_]):
                    for pts in R._grow(p, R.L[ln_], 0.15 + VIA_D / 2.0):
                        g.fill(vb, pts)
    if allowed is not None:
        vb |= ~allowed
    vcost = np.where(box, 2.0 * VIA_COST, VIA_COST)
    si, sj = g.ij(*A)
    gi, gj = g.ij(*Z)
    al = [LAYERS.index(x) for x in A_layers]
    zl = [LAYERS.index(x) for x in Z_layers]
    for k in range(len(LAYERS)):
        if k in al:
            blk[k][max(0, sj - 1):sj + 2, max(0, si - 1):si + 2] = False
        if k in zl:
            blk[k][max(0, gj - 1):gj + 2, max(0, gi - 1):gi + 2] = False
    st = g.step
    ad = DIRS.index(A_dir) if A_dir else None
    zd = DIRS.index(Z_dir) if Z_dir else None
    n_straight = int(round(straight / st)) if A_dir else 0

    def h(i, j):
        dx, dy = abs(i - gi), abs(j - gj)
        return (max(dx, dy) + 0.41421356 * min(dx, dy)) * st
    best, prev_, pq = {}, {}, []
    for k in al:
        s = (k, si, sj, ad if ad is not None else -1)
        best[s] = 0.0
        pq.append((h(si, sj), 0.0, s))
    heapq.heapify(pq)
    found = None
    while pq:
        f, c, s = heapq.heappop(pq)
        if c > best.get(s, 1e18) + 1e-9:
            continue
        l, i, j, dd = s
        if i == gi and j == gj and dd >= 0 and l in zl and (zd is None or min((zd - dd) % 8, (dd - zd) % 8) <= 2):
            found = s
            break
        in_straight = ad is not None and l == al[0] and max(abs(i - si), abs(j - sj)) < n_straight and \
            (i - si) * DIRS[ad][1] == (j - sj) * DIRS[ad][0]
        for nd in range(8):
            if in_straight and nd != ad:
                continue
            if dd >= 0:
                turn = min((nd - dd) % 8, (dd - nd) % 8)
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
                prev_[t] = s
                heapq.heappush(pq, (nc + h(ni, nj), nc, t))
        if dd >= 0 and not vb[j, i] and not in_straight:
            for l2 in range(len(LAYERS)):
                if l2 != l and not blk[l2][j, i]:
                    t = (l2, i, j, -1)
                    nc = c + vcost[j, i]
                    if nc < best.get(t, 1e18) - 1e-12:
                        best[t] = nc
                        prev_[t] = s
                        heapq.heappush(pq, (nc + h(i, j), nc, t))
        if len(best) > 12_000_000:
            return None
    if not found:
        return None
    cells = [found]
    while cells[-1] in prev_:
        cells.append(prev_[cells[-1]])
    cells.reverse()
    runs = []
    for l, i, j, dd in cells:
        if not runs or runs[-1][0] != l:
            runs.append([l, []])
        runs[-1][1].append((i, j, dd))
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
    lastrun = out[-1][1]
    dx, dy = Z[0] - lastrun[-1][0], Z[1] - lastrun[-1][1]
    if (abs(dx) > 1e-7 or abs(dy) > 1e-7) and len(lastrun) >= 3:
        segs = []
        for k in range(len(lastrun) - 1):
            wx, wy = lastrun[k + 1][0] - lastrun[k][0], lastrun[k + 1][1] - lastrun[k][1]
            ln_ = math.hypot(wx, wy)
            segs.append((wx / ln_, wy / ln_, ln_) if ln_ > 0 else (0, 0, 0))
        done = False
        for k2 in range(len(segs) - 1, -1, -1):
            for k1 in range(k2 - 1, -1, -1):
                u1x, u1y, l1 = segs[k1]
                u2x, u2y, l2 = segs[k2]
                det = u1x * u2y - u1y * u2x
                if abs(det) < 0.5:
                    continue
                aa = (dx * u2y - dy * u2x) / det
                bb = (u1x * dy - u1y * dx) / det
                if l1 + aa < 0.03 or l2 + bb < 0.03:
                    continue
                for q in range(k1 + 1, len(lastrun)):
                    lastrun[q][0] += aa * u1x; lastrun[q][1] += aa * u1y
                for q in range(k2 + 1, len(lastrun)):
                    lastrun[q][0] += bb * u2x; lastrun[q][1] += bb * u2y
                done = True
                break
            if done:
                break
        assert done, (net, "could not land on the goal")
    lastrun[-1] = [Z[0], Z[1]]
    # a two-point last run (a via, then straight to the goal) cannot be stretched: slide the via along the previous
    # run's last segment instead, so that the last segment is on 45/90 too
    if len(lastrun) == 2 and len(out) >= 2:
        V0, prv = lastrun[0], out[-2][1]
        ex, ey = Z[0] - V0[0], Z[1] - V0[1]
        if min(abs(abs(ex) - abs(ey)), abs(ex), abs(ey)) > 1e-6:
            dx_, dy_ = V0[0] - prv[-2][0], V0[1] - prv[-2][1]
            ln_ = math.hypot(dx_, dy_)
            dx_, dy_ = dx_ / ln_, dy_ / ln_
            ts = []
            for sgn in (1, -1):
                den = dx_ - sgn * dy_
                if abs(den) > 1e-9:
                    ts.append((ex - sgn * ey) / den)
            if abs(dy_) > 1e-9:
                ts.append(ey / dy_)
            if abs(dx_) > 1e-9:
                ts.append(ex / dx_)
            ts = [t for t in ts if ln_ + t > 0.05]
            t = min(ts, key=abs)
            assert abs(t) < 0.2, (net, "via slide too long", t)
            V1 = [V0[0] + t * dx_, V0[1] + t * dy_]
            lastrun[0] = V1
            prv[-1] = list(V1)
    return [(ln, [tuple(q) for q in pts]) for ln, pts in out]


def add(net, runs, w):
    ni = b.FindNet(net)
    made = []
    for k, (ln, pts) in enumerate(runs):
        for p_, q_ in zip(pts, pts[1:]):
            if math.dist(p_, q_) < 1e-4:
                continue
            t = pcbnew.PCB_TRACK(b)
            t.SetStart(V(p_)); t.SetEnd(V(q_)); t.SetWidth(MM(w)); t.SetLayer(b.GetLayerID(ln)); t.SetNet(ni)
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
    off = 0.0
    for ln, pts in runs:
        for p_, q_ in zip(pts, pts[1:]):
            total[ln] += math.dist(p_, q_)
            if math.dist(p_, q_) > 1e-6:
                a_ = math.degrees(math.atan2(q_[1] - p_[1], q_[0] - p_[0])) % 45
                off = max(off, min(a_, 45 - a_))
    print("%s route: %s mm, %d vias, worst off-angle %.3f deg" % (net, {k: round(v, 2) for k, v in total.items()}, len(runs) - 1, off))
    for ln, pts in runs:
        print("   %s %s" % (ln, " ".join("(%.3f,%.3f)" % q for q in pts)))


# ------------------------------------------------------------------ 4. R179, C166, R180
def place(ref, lib, name, value, fields, nets, anchor, via_pad=None, radius=6.0):
    """the free spot nearest anchor (0.1 mm grid, rotations 0/90/180/270) on F.Cu; via_pad = pad number that gets a
    new via of its net (3V3: inside In2's 3V3 fill; GND: inside B.Cu's GND fill), straight out of the pad"""
    fp = pcbnew.FootprintLoad(KFP + lib + ".pretty", name)
    fp.SetParent(b)
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    fp.SetReference(ref)
    fp.SetValue(value)
    fp.SetPath(pcbnew.KIID_PATH("/" + sch_uuid(ref)))
    fp.SetSheetname("/")
    fp.SetSheetfile("Unified Control Board.kicad_sch")
    for k, v in fields:
        fp.SetField(k, v)
    tidy_fields(fp, True)
    for p in fp.Pads():
        p.SetNet(net_named(nets[p.GetNumber()]))
    R = kr.Router(b, dru, (anchor[0] - radius - 3, anchor[1] - radius - 3, anchor[0] + radius + 3, anchor[1] + radius + 3), step=0.05)
    g = R.grid
    padblk = {n: R.blocked("F.Cu", n, 0.15 + MARGIN) for n in set(nets.values())}
    tht = [p for p in npad.values()]
    crt = []
    for o2 in b.GetFootprints():
        if o2.GetLayer() != pcbnew.F_Cu or not R._near(o2):
            continue
        o2.BuildCourtyardCaches()
        cyo = o2.GetCourtyard(pcbnew.F_CrtYd)
        bb = cyo.BBox() if cyo.OutlineCount() else o2.GetBoundingBox(False)
        crt.append((TO(bb.GetLeft()), TO(bb.GetTop()), TO(bb.GetRight()), TO(bb.GetBottom())))
    viablk = np.zeros((g.ny, g.nx), dtype=bool)
    inplane = np.zeros((g.ny, g.nx), dtype=bool)
    if via_pad:
        vn = nets[via_pad]
        tr = R.blocked("F.Cu", vn, 0.15 + MARGIN + 0.15)      # the 0.3 mm track from the pad to its via
        for ln in ("F.Cu", "In1.Cu", "In2.Cu", "B.Cu"):
            viablk |= R.blocked(ln, vn, 0.15 + MARGIN + VIA_D / 2.0, for_via=True)
        Ly = b.GetLayerID("In2.Cu" if vn == "3V3" else "B.Cu")
        for z in b.Zones():
            if not z.GetIsRuleArea() and z.GetNetname() == vn and z.IsOnLayer(Ly) and R._near(z):
                ps = pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(Ly))
                ps.Inflate(-MM(0.35), pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS, kr.ERR)
                for k in range(ps.OutlineCount()):
                    olp = ps.Outline(k)
                    g.fill(inplane, [(TO(olp.CPoint(i).x), TO(olp.CPoint(i).y)) for i in range(olp.PointCount())])
                    for hh in range(ps.HoleCount(k)):
                        hl = ps.Hole(k, hh)
                        g.fill(inplane, [(TO(hl.CPoint(i).x), TO(hl.CPoint(i).y)) for i in range(hl.PointCount())], value=False)
        for t in b.GetTracks():            # 0.1 mm from every via's edge, own net included
            if t.GetClass() == "PCB_VIA" and R._near(t):
                cc = P(t.GetPosition())
                g.fill(viablk, [(cc[0] + (VIA_D + 0.1) * math.cos(k * math.pi / 16), cc[1] + (VIA_D + 0.1) * math.sin(k * math.pi / 16)) for k in range(32)])
    n = int(radius / 0.1)
    spots = sorted((math.hypot(di * 0.1, dj * 0.1), di, dj) for di in range(-n, n + 1) for dj in range(-n, n + 1)
                   if math.hypot(di * 0.1, dj * 0.1) <= radius)
    for dist, di, dj in spots:
        x, y = anchor[0] + di * 0.1, anchor[1] + dj * 0.1
        for rot in (0.0, 90.0, 180.0, 270.0):
            fp.SetOrientationDegrees(rot)
            fp.SetPosition(V((x, y)))
            ok = True
            boxes = []
            for p in fp.Pads():
                bb = p.GetBoundingBox()
                bx = (TO(bb.GetLeft()), TO(bb.GetTop()), TO(bb.GetRight()), TO(bb.GetBottom()))
                i0, j0 = g.ij(bx[0], bx[1])
                i1, j1 = g.ij(bx[2], bx[3])
                if i0 < 0 or j0 < 0 or i1 >= g.nx or j1 >= g.ny or padblk[p.GetNetname()][j0:j1 + 1, i0:i1 + 1].any():
                    ok = False
                    break
                for tp in tht:                 # 1.5 mm from CN10's through-hole pads
                    tb = tp.GetBoundingBox()
                    ddx = max(TO(tb.GetLeft()) - bx[2], 0, bx[0] - TO(tb.GetRight()))
                    ddy = max(TO(tb.GetTop()) - bx[3], 0, bx[1] - TO(tb.GetBottom()))
                    if math.hypot(ddx, ddy) < 1.5:
                        ok = False
                        break
                if not ok:
                    break
                boxes.append(bx)
            if not ok:
                continue
            c0 = min(q[0] for q in boxes) - 0.25, min(q[1] for q in boxes) - 0.25
            c1 = max(q[2] for q in boxes) + 0.25, max(q[3] for q in boxes) + 0.25
            if any(a_ < c1[0] and c_ > c0[0] and e_ < c1[1] and f_ > c0[1] for (a_, e_, c_, f_) in crt):
                continue
            via = None
            if via_pad:
                vp_ = [p for p in fp.Pads() if p.GetNumber() == via_pad][0]
                other = [p for p in fp.Pads() if p.GetNumber() != via_pad][0]
                pc = P(vp_.GetPosition())
                oc = P(other.GetPosition())
                axx, axy = pc[0] - oc[0], pc[1] - oc[1]
                la = math.hypot(axx, axy)
                axx, axy = axx / la, axy / la
                bb = vp_.GetBoundingBox()
                hx, hy = TO(bb.GetWidth()) / 2, TO(bb.GetHeight()) / 2
                for ddx, ddy in DIRS:
                    uxx, uyy = ddx / math.hypot(ddx, ddy), ddy / math.hypot(ddx, ddy)
                    if uxx * axx + uyy * axy < -1e-6:
                        continue
                    edge = min(hx / abs(uxx) if uxx else 1e9, hy / abs(uyy) if uyy else 1e9)
                    for kk in range(20):
                        dd = edge + 0.15 + VIA_D / 2 + 0.05 * kk
                        q = (pc[0] + uxx * dd, pc[1] + uyy * dd)
                        qi, qj = g.ij(*q)
                        if not (0 <= qi < g.nx and 0 <= qj < g.ny) or viablk[qj, qi] or not inplane[qj, qi]:
                            continue
                        clear = True
                        s_ = edge
                        while s_ < dd:
                            w_ = (pc[0] + uxx * s_, pc[1] + uyy * s_)
                            wi, wj = g.ij(*w_)
                            if tr[wj, wi]:
                                clear = False
                                break
                            s_ += 0.05
                        if clear:
                            via = (pc, q)
                            break
                    if via:
                        break
                if not via:
                    continue
            if via:
                ni = b.FindNet(nets[via_pad])
                t = pcbnew.PCB_TRACK(b)
                t.SetStart(V(via[0])); t.SetEnd(V(via[1])); t.SetWidth(MM(0.3)); t.SetLayer(pcbnew.F_Cu); t.SetNet(ni)
                b.Add(t); KEEP.append(t)
                v = pcbnew.PCB_VIA(b)
                v.SetPosition(V(via[1])); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H)); v.SetViaType(pcbnew.VIATYPE_THROUGH)
                v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(ni)
                b.Add(v); KEEP.append(v)
            b.Add(fp)
            KEEP.append(fp)
            print("%s: at (%.2f, %.2f) rot %d, %.2f mm from its anchor%s" % (ref, x, y, rot, dist,
                  "; %s via at (%.2f, %.2f)" % (nets[via_pad], via[1][0], via[1][1]) if via else ""))
            return fp
    raise AssertionError((ref, "no spot"))


RES = ("Resistor_SMD", "R_0402_1005Metric")
CAP = ("Capacitor_SMD", "C_0402_1005Metric")
pull = place("R179", *RES, "10k", (("MPN", "0402WGF1002TCE"), ("Supplier Part", "C25744"), ("Supplier", "LCSC")),
             {"1": "3V3", "2": "VAC_TACH"}, at(2.7, 4.6), via_pad="1")
filt = place("C166", *CAP, "1nF", (("MPN", "0402B102K500NT"), ("Supplier Part", "C1523"), ("Supplier", "LCSC")),
             {"1": "VAC_TACH", "2": "GND"}, at(4.4, 4.6), via_pad="2")
down = place("R180", *RES, "1k", (("MPN", "0402WGF1001TCE"), ("Supplier Part", "C11702"), ("Supplier", "LCSC")),
             {"1": "VAC_CONTROL", "2": "GND"}, at(0.6, 4.6), via_pad="2")

# ------------------------------------------------------------------ 5. routes
def pad_of(fp, num):
    return [p for p in fp.Pads() if p.GetNumber() == num][0]


LOCAL = (min(o[0], tx) - 12, min(o[1], ty) - 12, max(o[0], tx) + 12, max(o[1], ty) + 12)
routed = {}
for net, A, A_layers, A_dir, Z, Z_layers, Z_dir in (
        ("VAC_CONTROL", vac_end, (vac_layer,), vac_dir, P(npad["1"].GetPosition()), LAYERS, None),
        ("VAC_TACH", P(pad_of(pull, "2").GetPosition()), ("F.Cu",), None, P(npad["3"].GetPosition()), LAYERS, None),
        ("VAC_TACH", P(pad_of(filt, "1").GetPosition()), ("F.Cu",), None, P(pad_of(pull, "2").GetPosition()), ("F.Cu",), None)):
    runs = route(net, A, A_layers, A_dir, 0.0, Z, Z_layers, Z_dir, 0.1, LOCAL)
    assert runs, (net, "no stub route from", A)
    describe(net, runs)
    add(net, runs, 0.1)
    routed.setdefault(net, []).append(runs)



def clear_path(net, layer, pts, half, R):
    """every 0.025 mm along the polyline clear of other nets' copper by their clearance"""
    m = R.blocked(layer, net, half) | class_mask(R, layer, net, half - 0.10 - MARGIN)
    for p_, q_ in zip(pts, pts[1:]):
        n_ = max(1, int(math.dist(p_, q_) / 0.025))
        for k in range(n_ + 1):
            x_, y_ = p_[0] + (q_[0] - p_[0]) * k / n_, p_[1] + (q_[1] - p_[1]) * k / n_
            i_, j_ = R.grid.ij(x_, y_)
            if m[j_, i_]:
                return False
    return True


def track(net, layer, pts, w):
    for p_, q_ in zip(pts, pts[1:]):
        t = pcbnew.PCB_TRACK(b)
        t.SetStart(V(p_)); t.SetEnd(V(q_)); t.SetWidth(MM(w)); t.SetLayer(b.GetLayerID(layer)); t.SetNet(b.FindNet(net))
        b.Add(t); KEEP.append(t)


def via(net, q):
    v = pcbnew.PCB_VIA(b)
    v.SetPosition(V(q)); v.SetWidth(MM(VIA_D)); v.SetDrill(MM(VIA_H)); v.SetViaType(pcbnew.VIATYPE_THROUGH)
    v.SetLayerPair(pcbnew.F_Cu, pcbnew.B_Cu); v.SetNet(b.FindNet(net))
    b.Add(v); KEEP.append(v)


# R180 pad 1 -> a via on VAC_CONTROL's run on vac_layer, the nearest point a 45/90 ray from the pad meets one of its
# segments (away from the segment's ends), 0.8..3 mm out
rp = P(pad_of(down, "1").GetPosition())
taps = []
for t in b.GetTracks():
    if t.GetClass() != "PCB_TRACK" or t.GetNetname() != "VAC_CONTROL" or b.GetLayerName(t.GetLayer()) != vac_layer:
        continue
    s_, e_ = P(t.GetStart()), P(t.GetEnd())
    ex_, ey_ = e_[0] - s_[0], e_[1] - s_[1]
    for dx_, dy_ in DIRS:
        ux_, uy_ = dx_ / math.hypot(dx_, dy_), dy_ / math.hypot(dx_, dy_)
        den = ux_ * ey_ - uy_ * ex_
        if abs(den) < 1e-9:
            continue
        qx, qy = s_[0] - rp[0], s_[1] - rp[1]
        sr, tt = (qx * ey_ - qy * ex_) / den, (uy_ * qx - ux_ * qy) / den
        seg_len = math.hypot(ex_, ey_)
        if 0.8 <= sr <= 3.0 and 0.4 / seg_len < tt < 1 - 0.4 / seg_len:
            taps.append((sr, t, (rp[0] + sr * ux_, rp[1] + sr * uy_)))
taps.sort(key=lambda x: x[0])
Rt = kr.Router(b, dru, (rp[0] - 5, rp[1] - 5, rp[0] + 5, rp[1] + 5), step=0.025)
tap = None
for sr, t, X in taps:
    ok = clear_path("VAC_CONTROL", "F.Cu", [rp, X], 0.10 + MARGIN + 0.05, Rt) and all(
        clear_path("VAC_CONTROL", ln, [X, X], 0.10 + MARGIN + VIA_D / 2.0, Rt) for ln in ("F.Cu", "B.Cu"))
    if ok:
        tap = (t, X)
        break
assert tap, ("R180", "no tap onto VAC_CONTROL", taps)
t, X = tap
e_ = P(t.GetEnd())
t.SetEnd(V(X))
track("VAC_CONTROL", vac_layer, [X, e_], TO(t.GetWidth()))
via("VAC_CONTROL", X)
track("VAC_CONTROL", "F.Cu", [rp, X], 0.1)
print("R180: pad 1 (%.3f, %.3f) -> F.Cu %.2f mm -> via on VAC_CONTROL's %s run at (%.3f, %.3f)" % (rp[0], rp[1], math.dist(rp, X), vac_layer, X[0], X[1]))

# VAC_TACH from U20 pad 6 (west side: straight out west for 0.8 mm) to C166 (then R179, then CN10 pin 3), beside
# VAC_CONTROL
pad6.SetNet(net_named("VAC_TACH"))      # before routing: the router must see the pad as its own copper
corr = [t for t in b.GetTracks() if t.GetNetname() == "VAC_CONTROL"]
A = P(pad6.GetPosition())
Z = P(pad_of(filt, "1").GetPosition())
REGION = (min(A[0], Z[0]) - 14, min(A[1], Z[1]) - 6, max(A[0], Z[0]) + 14, max(A[1], Z[1]) + 6)
runs = route("VAC_TACH", A, ("F.Cu",), (-1, 0), 0.8, Z, ("F.Cu",), None, 0.1, REGION, corridor=corr,
             layer_cost={"F.Cu": 2.5, "In2.Cu": 1.0, "B.Cu": 2.5}, hug=corr)
assert runs, ("VAC_TACH", "no route from U20 to C166")
describe("VAC_TACH", runs)
on_b_in_box = [q for ln, pts in runs if ln == "B.Cu" for q in pts if BOX[0] <= q[0] <= BOX[2] and BOX[1] <= q[1] <= BOX[3]]
assert not on_b_in_box, ("VAC_TACH on B.Cu west of the shunt column", on_b_in_box)
add("VAC_TACH", runs, 0.1)

# ------------------------------------------------------------------ 6. C16's GND pad
# straight from the pad's centre (away from its VCC pad) to 0.6 mm past the thermal gap, so the track ends in the
# B.Cu pour (KiCad counts it as a spoke), then 45/90 on to the nearest GND via within 1.5 mm of that point if one is
c16 = b.FindFootprintByReference("C16")
g1, g2 = pad_of(c16, "1"), pad_of(c16, "2")
assert (g1.GetNetname(), g2.GetNetname()) == ("GND", "VCC") and c16.IsFlipped()
c1, c2 = P(g1.GetPosition()), P(g2.GetPosition())
bb = g1.GetBoundingBox()
hw, hh = TO(bb.GetWidth()) / 2, TO(bb.GetHeight()) / 2
Rc = kr.Router(b, dru, (c1[0] - 5, c1[1] - 5, c1[0] + 5, c1[1] + 5), step=0.025)
gvias = [P(v.GetPosition()) for v in b.GetTracks() if v.GetClass() == "PCB_VIA" and v.GetNetname() == "GND" and math.dist(P(v.GetPosition()), c1) < 3.0]
spoke = None
for dx_, dy_ in ((0, 1), (0, -1), (-1, 0), (1, 0)):
    if dx_ * (c2[0] - c1[0]) + dy_ * (c2[1] - c1[1]) > 0:
        continue                                         # not towards the VCC pad
    reach = (hw if dx_ else hh) + 0.25 + 0.6
    E = (c1[0] + dx_ * reach, c1[1] + dy_ * reach)
    if not clear_path("GND", "B.Cu", [c1, E], 0.15 + MARGIN + 0.15, Rc):
        continue
    path = [c1, E]
    for gv in sorted(gvias, key=lambda q: math.dist(q, E)):
        if math.dist(gv, E) > 1.5:
            break
        ddx, ddy = gv[0] - E[0], gv[1] - E[1]
        # 45/90 from E: along the spoke's axis first, then the rest at 45 or 90 degrees
        if dx_ == 0 and abs(ddy) >= abs(ddx) and ddy * dy_ >= 0:
            K = (E[0], gv[1] - math.copysign(abs(ddx), ddy) if ddx else gv[1])
        elif dx_ == 0:
            K = (gv[0] - math.copysign(abs(ddy), ddx) if ddy else gv[0], E[1])
        elif abs(ddx) >= abs(ddy) and ddx * dx_ >= 0:
            K = (gv[0] - math.copysign(abs(ddy), ddx) if ddy else gv[0], E[1])
        else:
            K = (E[0], gv[1] - math.copysign(abs(ddx), ddy) if ddx else gv[1])
        cand = [c1, E, K, gv] if math.dist(K, E) > 1e-6 and math.dist(K, gv) > 1e-6 else [c1, E, gv]
        if clear_path("GND", "B.Cu", cand, 0.15 + MARGIN + 0.15, Rc):
            path = cand
            break
    spoke = path
    break
assert spoke, ("C16", "no straight way out of its GND pad")
spoke = [q for k, q in enumerate(spoke) if k == 0 or math.dist(q, spoke[k - 1]) > 1e-6]
track("GND", "B.Cu", spoke, 0.3)
print("C16: GND pad 1 track on B.Cu %s" % " ".join("(%.3f,%.3f)" % q for q in spoke))

# ------------------------------------------------------------------ 7. refill, checks, save
pcbnew.ZONE_FILLER(b).Fill(b.Zones())
cut = cut_off_islands(b)[0]
assert not cut, ("GND islands cut off", cut)
vias_after = vias_per_net(b)
changed = {n: (vias_before[n], vias_after[n]) for n in set(vias_before) | set(vias_after) if vias_before[n] != vias_after[n]}
print("vias: all nets %d -> %d; changed: %s" % (sum(vias_before.values()), sum(vias_after.values()), changed))
if DRY:
    sys.exit(0)
pcbnew.SaveBoard(PCB, b)
pro = json.load(open(PRO))
pats = pro["net_settings"]["netclass_patterns"]
if not any(x["pattern"] == "VAC_TACH" for x in pats):
    i = [k for k, x in enumerate(pats) if x["pattern"] == "VAC_CONTROL"][0]
    pats.insert(i + 1, {"netclass": "Fine", "pattern": "VAC_TACH"})
    open(PRO, "w").write(json.dumps(pro, indent=2) + "\n")
print("saved")
