# v1.2_audit.py <board.kicad_pcb> [label]: how close the six current-sense inputs' copper (IS[ABC][12], the 1k || 31.6k
# with 100 pF nodes between the RC block and U20) comes to copper of nets that switch.  Run with KiCad 10's Python.
# For each sense net and each aggressor net: the smallest edge-to-edge distance on the same layer, and across the two
# layer pairs with nothing between them (F.Cu / In1.Cu and In2.Cu / B.Cu, 0.2 mm apart on this stack-up), plus the length
# of sense copper that runs within 1 mm of the aggressor on the same layer.  Tracks, vias and pads; zones left out.
import sys, re, math, collections, pcbnew
TO = pcbnew.ToMM
b = pcbnew.LoadBoard(sys.argv[1])
label = sys.argv[2] if len(sys.argv) > 2 else sys.argv[1].split("/")[-1]
SENSE = re.compile(sys.argv[3] if len(sys.argv) > 3 else r"IS[ABC][12]")
AGG = re.compile(r"BoardCOM[12]|IN[HL][ABC][12]|SW_NODE|BST|VSUP|12V_GD|U9_SYNC|RT|BEAMBREAK|DETECTORLED|VAC_CONTROL|"
                 r"SPINDLE_.*|SWDIO|SWCLK|SCL.*|SDA.*")
LAYERS = ["F.Cu", "In1.Cu", "In2.Cu", "B.Cu"]
ADJ = {("F.Cu", "In1.Cu"), ("In1.Cu", "F.Cu"), ("In2.Cu", "B.Cu"), ("B.Cu", "In2.Cu")}


def segs_of(netrx):
    """(net, layer, (ax, ay), (bx, by), half-width) for tracks, vias (as points on every layer) and pad outlines"""
    out = []
    for t in b.GetTracks():
        n = t.GetNetname()
        if not netrx.fullmatch(n or ""):
            continue
        if t.GetClass() == "PCB_VIA":
            p = (TO(t.GetPosition().x), TO(t.GetPosition().y))
            for ln in LAYERS:
                out.append((n, ln, p, p, TO(t.GetWidth(pcbnew.F_Cu)) / 2))
        else:
            out.append((n, b.GetLayerName(t.GetLayer()), (TO(t.GetStart().x), TO(t.GetStart().y)),
                        (TO(t.GetEnd().x), TO(t.GetEnd().y)), TO(t.GetWidth()) / 2))
    for fp in b.GetFootprints():
        for p in fp.Pads():
            n = p.GetNetname()
            if not netrx.fullmatch(n or ""):
                continue
            for ln in LAYERS:
                L = b.GetLayerID(ln)
                if not p.IsOnLayer(L):
                    continue
                ps = pcbnew.SHAPE_POLY_SET()
                p.TransformShapeToPolygon(ps, L, 0, pcbnew.FromMM(0.005), pcbnew.ERROR_OUTSIDE)
                ol = ps.Outline(0)
                pts = [(TO(ol.CPoint(i).x), TO(ol.CPoint(i).y)) for i in range(ol.PointCount())]
                for i in range(len(pts)):
                    out.append((n, ln, pts[i], pts[(i + 1) % len(pts)], 0.0))
    return out


def pt_seg(p, a, c):
    vx, vy = c[0] - a[0], c[1] - a[1]
    L2 = vx * vx + vy * vy
    t = 0.0 if L2 == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * vx + (p[1] - a[1]) * vy) / L2))
    return math.hypot(p[0] - a[0] - t * vx, p[1] - a[1] - t * vy)


def seg_seg(a, c, d, e):
    def ccw(p, q, r):
        return (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
    if a != c and d != e and ccw(a, c, d) * ccw(a, c, e) < 0 and ccw(d, e, a) * ccw(d, e, c) < 0:
        return 0.0
    return min(pt_seg(a, d, e), pt_seg(c, d, e), pt_seg(d, a, c), pt_seg(e, a, c))


sense = segs_of(SENSE)
agg = segs_of(AGG)
by_layer = collections.defaultdict(list)
for s in agg:
    by_layer[s[1]].append(s)
same = {}
cross = {}
near_len = collections.Counter()
for (sn, sl, a, c, sw) in sense:
    for al in LAYERS:
        rel = "same" if al == sl else ("adj" if (sl, al) in ADJ else None)
        if not rel:
            continue
        for (an, _, d, e, aw) in by_layer[al]:
            dist = seg_seg(a, c, d, e) - sw - aw
            key = (sn, an)
            tab = same if rel == "same" else cross
            if dist < tab.get(key, (1e9,))[0]:
                tab[key] = (round(dist, 2), sl if rel == "same" else "%s/%s" % (sl, al), (round((a[0] + c[0]) / 2, 1), round((a[1] + c[1]) / 2, 1)))
            if rel == "same" and dist < 1.0 and sw > 0:
                # sense track length within 1 mm of this aggressor (sampled every 0.1 mm)
                pass
# length of sense track within 1 mm (same layer) of each aggressor
for (sn, sl, a, c, sw) in sense:
    if sw == 0:
        continue
    L = math.dist(a, c)
    n = max(1, int(L / 0.1))
    for k in range(n):
        p = (a[0] + (c[0] - a[0]) * (k + 0.5) / n, a[1] + (c[1] - a[1]) * (k + 0.5) / n)
        hit = set()
        for (an, _, d, e, aw) in by_layer[sl]:
            if an not in hit and pt_seg(p, d, e) - sw - aw < 1.0:
                hit.add(an)
        for an in hit:
            near_len[(sn, an)] += L / n
print("== %s: sense net <- aggressor: closest same layer (mm, layer, where) | closest across F/In1 or In2/B (mm) | "
      "sense track within 1 mm on the same layer (mm)" % label)
keys = sorted(set(same) | set(cross), key=lambda k: (k[0], min(same.get(k, (99,))[0], cross.get(k, (99,))[0] + 0.3)))
for k in keys:
    s = same.get(k)
    x = cross.get(k)
    best = min(s[0] if s else 99, x[0] if x else 99)
    if best > 3.0:
        continue
    print("  %-5s <- %-14s same %-24s cross %-30s near %.1f" % (k[0], k[1], "%.2f %s %s" % s if s else "-",
                                                                "%.2f %s %s" % x if x else "-", near_len.get(k, 0.0)))
