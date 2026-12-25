# gnddrop.py <board.kicad_pcb> [label] [--step MM] [--png out.png] [--ref X,Y,R] [--flow prefix]
# (window: env WIN=x0,y0,x1,y1, default
# -42,16,0,74; WIN=-52,-46,52,78 is the whole board): how the ground copper between the six current
# shunts and U20 turns phase current into sense error.  Run with KiCad 10's Python (it has numpy and scipy).
#
# Each phase's current is measured as the voltage from its shunt's top (S*, taken at the shunt's own pad 1 on this
# board) to U20's VSSA, through the bias divider and the G474's PGA.  The shunt's bottom (pad 2) is not where
# VSSA is, so the measurement also contains the drop in the GND copper between that pad and VSSA:
#     measured_x = i_x - (V(pad2_x) - V(VSSA)) / R_shunt
# In the sampled zero vector (all low sides on) the three phase currents of a motor go round between its three
# shunts through that copper, so the drop depends on all three currents.
#
# The model: the GND copper of F.Cu, In2 and B.Cu in a window round the shunts and U20, on a square grid (zone fills,
# GND tracks, GND pads), as a resistor mesh (1 oz outer: 0.49 mOhm/sq; 0.5 oz inner: 0.98 mOhm/sq), joined by the GND
# vias' barrels (25 um plating; F.Cu-In2 1.4 mm, In2-B.Cu 0.2 mm).  Phase current leaves the copper at its shunt's
# pad 2 (a positive phase current flows from GND up through the shunt).  For each motor the three phase currents of a
# balanced set at 24 angles give the readings; the pure-gain corrections c_x are then fitted the way #GCAL does
# (c . reading = 0 for a star motor, sum of c = 3).  Printed: the 3 x 3 error matrix (drop / R_shunt per amp of each
# phase), the fitted corrections, and the GND drop for 1 A of DC return from the bulk capacitors to the top edge.
# Also printed: the resistance from VSSA to the six pad 2s (1 A in at VSSA, out spread over the pads).
# --ref X,Y,R: measure against the B.Cu GND copper within R mm of (X, Y) instead of VSSA, as if VSSA were tied there
#   on a net of its own (a star point); the supply-return line then also gives U20 pad 27 (VSS) minus that point.
# --flow prefix: write prefix_<layer>.png, the current density of 1 A from VSSA into the pads, log scale
#   (blue 0.1 mA to red 100 mA per cell width; grey = GND copper carrying less).  It shows which copper joins them.
import sys, os, re, math, collections
import numpy as np
import pcbnew
import scipy.sparse as sp
import scipy.sparse.linalg as spla
from scipy.sparse.csgraph import connected_components

TO, MM = pcbnew.ToMM, pcbnew.FromMM
args = sys.argv[1:]
PCB = args[0]
LABEL = args[1] if len(args) > 1 and not args[1].startswith("--") else PCB.split("/")[-1]
STEP = float(args[args.index("--step") + 1]) if "--step" in args else 0.15
PNG = args[args.index("--png") + 1] if "--png" in args else None
REF = [float(q) for q in args[args.index("--ref") + 1].split(",")] if "--ref" in args else None
FLOW = args[args.index("--flow") + 1] if "--flow" in args else None
X0, Y0, X1, Y1 = [float(v) for v in os.environ.get("WIN", "-42,16,0,74").split(",")]
RHO = 1.72e-8
_n = pcbnew.LoadBoard(PCB).GetCopperLayerCount()
# depth of each layer that carries GND, mm (4 layers: JLC04161H-3313 as v1.2; 6 layers: JLC06161H-3313)
Z = {"F.Cu": 0.0, "In2.Cu": 1.4, "B.Cu": 1.6} if _n == 4 else {"F.Cu": 0.0, "In1.Cu": 0.10, "In2.Cu": 0.68, "In4.Cu": 1.38, "B.Cu": 1.50}
SIG = {l: (35e-6 if l in ("F.Cu", "B.Cu") else 17.5e-6) / RHO for l in Z}   # sheet conductance, S per square
LAYERS = list(Z)
BARREL = RHO / (math.pi * 0.3e-3 * 25e-6)       # ohm per metre of a 0.3 mm via barrel
MOTORS = {"M1": ("R113", "R114", "R115"), "M2": ("R143", "R144", "R145")}   # phases a, b, c

b = pcbnew.LoadBoard(PCB)
# ohm, from the board: "5m" up to v1.1, "10m" on v1.2 (this stops if the six are not all the same)
R_SHUNT, = {float(b.FindFootprintByReference(r).GetValue().rstrip("mΩ")) * 1e-3 for refs in MOTORS.values() for r in refs}
nx = int(round((X1 - X0) / STEP))
ny = int(round((Y1 - Y0) / STEP))


CLIP = pcbnew.SHAPE_POLY_SET()
CLIP.NewOutline()
for (cx, cy) in ((X0 - 1, Y0 - 1), (X1 + 1, Y0 - 1), (X1 + 1, Y1 + 1), (X0 - 1, Y1 + 1)):
    CLIP.Append(MM(cx), MM(cy))


def fill_polyset(mask, ps, clip=False):
    """scanline-fill a SHAPE_POLY_SET (outlines with holes) into mask[j, i], even-odd over all rings"""
    if clip:
        ps = pcbnew.SHAPE_POLY_SET(ps)
        ps.BooleanIntersection(CLIP)
    for k in range(ps.OutlineCount()):
        rings = [ps.Outline(k)] + [ps.Hole(k, h) for h in range(ps.HoleCount(k))]
        xa, ya, xb, yb = [], [], [], []
        for r in rings:
            n = r.PointCount()
            p = np.array([(TO(r.CPoint(i).x), TO(r.CPoint(i).y)) for i in range(n)])
            q = np.roll(p, -1, axis=0)
            xa.append(p[:, 0]); ya.append(p[:, 1]); xb.append(q[:, 0]); yb.append(q[:, 1])
        xa, ya, xb, yb = (np.concatenate(v) for v in (xa, ya, xb, yb))
        j0 = max(0, int(math.ceil((ya.min() - Y0) / STEP - 0.5)))
        j1 = min(ny - 1, int(math.floor((ya.max() - Y0) / STEP - 0.5)))
        for j in range(j0, j1 + 1):
            y = Y0 + (j + 0.5) * STEP
            sel = ((ya <= y) & (y < yb)) | ((yb <= y) & (y < ya))
            if not sel.any():
                continue
            xs = np.sort(xa[sel] + (y - ya[sel]) * (xb[sel] - xa[sel]) / (yb[sel] - ya[sel]))
            for x0_, x1_ in zip(xs[0::2], xs[1::2]):
                i0 = max(0, int(math.ceil((x0_ - X0) / STEP - 0.5)))
                i1 = min(nx - 1, int(math.floor((x1_ - X0) / STEP - 0.5)))
                if i0 <= i1:
                    mask[j, i0:i1 + 1] = True


def shape_of(item, L):
    ps = pcbnew.SHAPE_POLY_SET()
    item.TransformShapeToPolygon(ps, L, 0, MM(0.005), pcbnew.ERROR_OUTSIDE)
    return ps


win = pcbnew.BOX2I(pcbnew.VECTOR2I(MM(X0), MM(Y0)), pcbnew.VECTOR2I(MM(X1 - X0), MM(Y1 - Y0)))
mask = {}
for ln in LAYERS:
    L = b.GetLayerID(ln)
    m = np.zeros((ny, nx), dtype=bool)
    for z in b.Zones():
        if not z.GetIsRuleArea() and z.GetNetname() == "GND" and z.IsOnLayer(L):
            fill_polyset(m, z.GetFilledPolysList(L), clip=True)
    for t in b.GetTracks():
        if t.GetNetname() == "GND" and t.GetBoundingBox().Intersects(win) and (t.GetClass() == "PCB_VIA" or t.GetLayer() == L):
            fill_polyset(m, shape_of(t, L))
    for fp in b.GetFootprints():
        for p in fp.Pads():
            if p.GetNetname() == "GND" and p.IsOnLayer(L) and p.GetBoundingBox().Intersects(win):
                fill_polyset(m, shape_of(p, L))
    mask[ln] = m

# nodes
idx = {}
offs = 0
for ln in LAYERS:
    a = -np.ones((ny, nx), dtype=np.int64)
    n = int(mask[ln].sum())
    a[mask[ln]] = np.arange(offs, offs + n)
    idx[ln] = a
    offs += n
N = offs
rows, cols, vals = [], [], []


def link(u, v, g):
    rows.extend([u, v, u, v]); cols.extend([v, u, u, v]); vals.extend([-g, -g, g, g])


for ln in LAYERS:
    a = idx[ln]
    g = SIG[ln]
    for (da, db) in ((a[:, :-1], a[:, 1:]), (a[:-1, :], a[1:, :])):
        ok = (da >= 0) & (db >= 0)
        u, v = da[ok], db[ok]
        rows.extend(np.concatenate([u, v, u, v]).tolist())
        cols.extend(np.concatenate([v, u, u, v]).tolist())
        vals.extend(np.concatenate([np.full(len(u), -g), np.full(len(u), -g), np.full(len(u), g), np.full(len(u), g)]).tolist())


def cell(x, y):
    return int((y - Y0) / STEP), int((x - X0) / STEP)


nvia = 0
for t in b.GetTracks():
    if t.GetClass() != "PCB_VIA" or t.GetNetname() != "GND" or not t.GetBoundingBox().Intersects(win):
        continue
    j, i = cell(TO(t.GetPosition().x), TO(t.GetPosition().y))
    if not (0 <= j < ny and 0 <= i < nx):
        continue
    scale = 0.3 / max(TO(t.GetDrill()), 0.1)
    here = [(Z[l], idx[l][j, i]) for l in LAYERS if idx[l][j, i] >= 0]
    for (za, na), (zb, nb) in zip(here, here[1:]):
        link(na, nb, 1.0 / (BARREL * scale * (zb - za) * 1e-3))
    nvia += 1
for fp in b.GetFootprints():     # plated through-holes on GND
    for p in fp.Pads():
        if p.GetNetname() == "GND" and p.GetAttribute() == pcbnew.PAD_ATTRIB_PTH and p.GetBoundingBox().Intersects(win):
            j, i = cell(TO(p.GetPosition().x), TO(p.GetPosition().y))
            if not (0 <= j < ny and 0 <= i < nx):
                continue
            scale = 0.3 / max(TO(p.GetDrillSizeX()), 0.1)
            here = [(Z[l], idx[l][j, i]) for l in LAYERS if idx[l][j, i] >= 0]
            for (za, na), (zb, nb) in zip(here, here[1:]):
                link(na, nb, 1.0 / (BARREL * scale * (zb - za) * 1e-3))
G = sp.csr_matrix((np.array(vals), (np.array(rows), np.array(cols))), shape=(N, N))


def pad_nodes(ref, num, ln):
    fp = b.FindFootprintByReference(ref)
    p = [q for q in fp.Pads() if q.GetNumber() == num][0]
    m = np.zeros((ny, nx), dtype=bool)
    fill_polyset(m, shape_of(p, b.GetLayerID(ln)))
    n = idx[ln][m & mask[ln]]
    return n[n >= 0]


# keep the component that holds the shunts
ncomp, lab = connected_components(G, directed=False)
shunt_nodes = {ref: pad_nodes(ref, "2", "B.Cu") for ms in MOTORS.values() for ref in ms}
main = collections.Counter(lab[n] for ns in shunt_nodes.values() for n in ns).most_common(1)[0][0]
keep = np.where(lab == main)[0]
pos = -np.ones(N, dtype=np.int64)
pos[keep] = np.arange(len(keep))
Gm = G[keep][:, keep].tocsc()
ref_nodes = pos[pad_nodes("U20", "27", "F.Cu")]       # VSSA
vssa_nodes = ref_nodes.copy()
if REF:
    jj_, ii_ = np.mgrid[0:ny, 0:nx]
    near_ = (np.hypot(X0 + (ii_ + 0.5) * STEP - REF[0], Y0 + (jj_ + 0.5) * STEP - REF[1]) <= REF[2]) & (idx["B.Cu"] >= 0)
    ref_nodes = pos[idx["B.Cu"][near_]]
    ref_nodes = ref_nodes[ref_nodes >= 0]
    assert len(ref_nodes), "no main GND copper on B.Cu at --ref"
assert (ref_nodes >= 0).all() and len(ref_nodes), "VSSA not on the shunts' GND copper"
for ref, ns in shunt_nodes.items():
    assert (pos[ns] >= 0).all() and len(ns), (ref, "pad 2 not on the main GND copper")
# gauge: tie one node far from everything to 0 V through a large conductance
gauge = len(keep) - 1
Gm = Gm + sp.csc_matrix(([1e6], ([gauge], [gauge])), shape=Gm.shape)
solve = spla.factorized(Gm)
print("== %s: %d cells (%s), %d GND vias in the window; main GND copper %d of %d nodes" % (
    LABEL, N, " ".join("%s %d" % (ln, int(mask[ln].sum())) for ln in LAYERS), nvia, len(keep), N))


def drops(currents):
    """currents: {ref: amps leaving the copper at its pad 2}; returns {ref: V(pad2) - V(VSSA)} and the solution"""
    rhs = np.zeros(len(keep))
    for ref, amps in currents.items():
        ns = pos[shunt_nodes[ref]]
        rhs[ns] -= amps / len(ns)
    v = solve(rhs)
    vref = v[ref_nodes].mean()
    return {ref: v[pos[shunt_nodes[ref]]].mean() - vref for ref in shunt_nodes}, v - vref


for mname, refs in MOTORS.items():
    # error matrix E[x][y]: reading error of phase x (A) per amp of phase y, with phase c taking the return
    E = np.zeros((3, 3))
    for y in range(2):
        cur = {refs[y]: 1.0, refs[2]: -1.0}
        d, _ = drops(cur)
        for x in range(3):
            E[x, y] = -d[refs[x]] / R_SHUNT
    # phase c column from the constraint i_c = -(i_a + i_b): reading error = E[:,0] i_a + E[:,1] i_b; express in a, b
    readings = []
    for k in range(24):
        th = 2 * math.pi * k / 24
        i = np.array([math.cos(th), math.cos(th - 2 * math.pi / 3), math.cos(th + 2 * math.pi / 3)])
        err = E[:, 0] * i[0] + E[:, 1] * i[1]
        readings.append(i + err)
    M = np.array(readings)
    # minimise |M c|^2 subject to sum(c) = 3
    A = np.block([[2 * M.T @ M, np.ones((3, 1))], [np.ones((1, 3)), np.zeros((1, 1))]])
    rhs = np.concatenate([np.zeros(3), [3.0]])
    c = np.linalg.solve(A, rhs)[:3]
    print("  %s  reading error per amp, rows = phase read (a b c), columns = current in a, b (c returns them):" % mname)
    for x, ph in enumerate("abc"):
        print("     %s: %+.3f %+.3f" % (ph, E[x, 0], E[x, 1]))
    print("  %s  fitted corrections (as #GCAL): a %.3f  b %.3f  c %.3f   (residual %.3f A rms per amp)" % (
        mname, c[0], c[1], c[2], math.sqrt(np.mean((M @ c) ** 2))))
# Cross-coupling, as board 3 measured it with one motor driven alone (BRINGUP.md "Board 3 at 36 V"): each motor
# driven alone with a balanced set; the error on every channel is fitted as k * i_a + l * i_beta of the driven motor
# (k = in phase with the driven motor's phase A).  Printed: k for the other motor's three channels, and the driven
# motor's own three channels as amplitudes relative to the true current (1.00 = no error).
ALL = [r for refs in MOTORS.values() for r in refs]
cross = {}
for mname, refs in MOTORS.items():
    cols_ = []
    for y in range(2):
        d, _ = drops({refs[y]: 1.0, refs[2]: -1.0})
        cols_.append(np.array([-d[r] / R_SHUNT for r in ALL]))
    cross[mname] = cols_
for mname, refs in MOTORS.items():
    other = [m for m in MOTORS if m != mname][0]
    th = np.linspace(0, 2 * math.pi, 48, endpoint=False)
    ia, ib = np.cos(th), np.cos(th - 2 * math.pi / 3)
    ic = -ia - ib
    ibeta = (ib - ic) / math.sqrt(3)
    err = np.outer(cross[mname][0], ia) + np.outer(cross[mname][1], ib)      # 6 x 48
    X = np.vstack([ia, ibeta]).T
    kl = np.linalg.lstsq(X, err.T, rcond=None)[0]                          # 2 x 6
    own = [ALL.index(r) for r in refs]
    oth = [ALL.index(r) for r in MOTORS[other]]
    true = np.vstack([ia, ib, ic])
    amp = [np.sqrt(np.mean((true[x] + err[own[x]]) ** 2)) / np.sqrt(np.mean(true[x] ** 2)) for x in range(3)]
    print("  %s driven alone: %s a / b / c in phase with its phase A current %+.3f %+.3f %+.3f (quadrature %+.3f %+.3f %+.3f); "
          "its own a / b / c read %.3f %.3f %.3f" % (mname, other, kl[0, oth[0]], kl[0, oth[1]], kl[0, oth[2]],
                                                      kl[1, oth[0]], kl[1, oth[1]], kl[1, oth[2]], amp[0], amp[1], amp[2]))
# DC return: 1 A from the bulk capacitors' GND pads (C74, C75, C60, C10) to the window's top edge (towards the XT60)
src = []
for ref in ("C74", "C75", "C60", "C10"):
    fp = b.FindFootprintByReference(ref)
    if fp is None:
        continue
    for p in fp.Pads():
        if p.GetNetname() == "GND":
            for ln in LAYERS:
                if p.IsOnLayer(b.GetLayerID(ln)):
                    ns = pad_nodes(ref, p.GetNumber(), ln)
                    ns = pos[ns]
                    src.extend(ns[ns >= 0].tolist())
# the supply return: the XT60's GND pin (U1 pad 2) if it is in the window, else the window's top edge
sink_name = "the top edge"
top = pos[np.concatenate([idx[ln][0, :][idx[ln][0, :] >= 0] for ln in LAYERS])]
xt = b.FindFootprintByReference("U1")
if xt is not None:
    p2 = [p for p in xt.Pads() if p.GetNetname() == "GND"]
    if p2 and X0 < TO(p2[0].GetPosition().x) < X1 and Y0 < TO(p2[0].GetPosition().y) < Y1:
        ns = np.concatenate([pad_nodes("U1", p2[0].GetNumber(), ln) for ln in LAYERS if p2[0].IsOnLayer(b.GetLayerID(ln))])
        top = pos[ns]
        sink_name = "the XT60's GND pin"
top = top[top >= 0]
if src and len(top):
    rhs = np.zeros(len(keep))
    rhs[src] += 1.0 / len(src)
    rhs[top] -= 1.0 / len(top)
    v = solve(rhs)
    vref = v[ref_nodes].mean()
    out = ["%s %+.2f" % (ref, (v[pos[shunt_nodes[ref]]].mean() - vref) * 1e3) for refs in MOTORS.values() for ref in refs]
    print("  1 A from the bulk capacitors to %s: pad 2 minus %s, mV: %s" % (sink_name, "the reference" if REF else "VSSA", ", ".join(out)))
    if REF:
        print("  same, U20 pad 27 (VSS) minus the reference: %+.2f mV" % ((v[vssa_nodes].mean() - vref) * 1e3))
# resistance from VSSA to the six pad 2s, and (--flow) where that current runs
allpads = np.concatenate([pos[shunt_nodes[r]] for r in shunt_nodes])
rhs = np.zeros(len(keep))
rhs[vssa_nodes] += 1.0 / len(vssa_nodes)
rhs[allpads] -= 1.0 / len(allpads)
vr = solve(rhs)
print("  VSSA to the shunt pads 2: %.2f mOhm (%s)" % ((vr[vssa_nodes].mean() - vr[allpads].mean()) * 1e3,
      " ".join("%s %.2f" % (r, (vr[vssa_nodes].mean() - vr[pos[shunt_nodes[r]]].mean()) * 1e3) for r in shunt_nodes)))
if FLOW:
    import zlib, struct
    for ln in LAYERS:
        lay = idx[ln]
        V = np.full((ny, nx), np.nan)
        pp = np.full(lay.shape, -1)
        pp[lay >= 0] = pos[lay[lay >= 0]]
        have = pp >= 0
        V[have] = vr[pp[have]]
        gx = np.zeros((ny, nx)); gy = np.zeros((ny, nx))
        dx = np.nan_to_num(V[:, 1:] - V[:, :-1]); dy = np.nan_to_num(V[1:, :] - V[:-1, :])
        gx[:, :-1] += dx / 2; gx[:, 1:] += dx / 2; gy[:-1, :] += dy / 2; gy[1:, :] += dy / 2
        I = SIG[ln] * np.hypot(gx, gy)
        img = np.full((ny, nx, 3), 255, np.uint8)
        img[mask[ln]] = (225, 225, 225)
        t = np.clip((np.log10(np.maximum(I, 1e-9)) + 4.0) / 3.0, 0, 1)
        col = np.stack([255 * t, 200 * (1 - t), 255 * (1 - t)], -1).astype(np.uint8)
        sel = have & (I > 1e-4)
        img[sel] = col[sel]
        raw = b"".join(b"\x00" + img[r_].tobytes() for r_ in range(ny))
        ch = lambda tg, dd: struct.pack(">I", len(dd)) + tg + dd + struct.pack(">I", zlib.crc32(tg + dd) & 0xffffffff)
        open("%s_%s.png" % (FLOW, ln), "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", nx, ny, 8, 2, 0, 0, 0))
                                                   + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))
    print("  current maps written: %s_<layer>.png" % FLOW)
if PNG:
    import zlib, struct
    # potential map on B.Cu for motor 1, current into a, out of c
    d, v = drops({MOTORS["M1"][0]: 1.0, MOTORS["M1"][2]: -1.0})
    img = np.full((ny, nx, 3), 255, np.uint8)
    lay = idx["B.Cu"]
    vv = np.full((ny, nx), np.nan)
    ok = lay >= 0
    pp = pos[lay[ok]]
    good = pp >= 0
    tmp = np.full(ok.sum(), np.nan)
    tmp[good] = v[pp[good]]
    vv[ok] = tmp
    lim = np.nanpercentile(np.abs(vv), 99) or 1
    t = np.clip(vv / lim, -1, 1)
    img[..., 0] = np.where(np.isnan(t), 255, (128 + 127 * t)).astype(np.uint8)
    img[..., 2] = np.where(np.isnan(t), 255, (128 - 127 * t)).astype(np.uint8)
    img[..., 1] = np.where(np.isnan(t), 255, 90).astype(np.uint8)
    raw = b"".join(b"\x00" + img[r].tobytes() for r in range(ny))
    ch = lambda tg, dd: struct.pack(">I", len(dd)) + tg + dd + struct.pack(">I", zlib.crc32(tg + dd) & 0xffffffff)
    open(PNG, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", nx, ny, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))
