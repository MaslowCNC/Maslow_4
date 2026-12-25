# gndislands.py: the GND island check shared by tools/repair.py and tools/v1.2_link.py.  KiCad 10's Python.
import math
import pcbnew

TO, MM = pcbnew.ToMM, pcbnew.FromMM


def cut_off_islands(board, net="GND", names=("GND top", "GND bottom")):
    """top / bottom GND fill islands cut off from the main GND: union-find over the GND fills (all layers), vias,
    tracks and pads, joined only where copper meets (a pad and the fill its edge touches, thermal spokes included; a
    track and the fill along it; track ends landing on pads, vias and other tracks).  The main GND is the part with the
    most pads.  Returns (cut-off top / bottom islands, every island, keys of the islands in the main GND).
    net: another net than GND; names: the zones to report on, None = every zone of the net (boards with more layers)."""
    parent = {}

    def find(a):
        while parent.setdefault(a, a) != a:
            parent[a] = parent[parent[a]]
            a = parent[a]
        return a

    def union(a, c):
        parent[find(a)] = find(c)
    isl = []
    for z in board.Zones():
        if z.GetIsRuleArea() or z.GetNetname() != net:
            continue
        for L in z.GetLayerSet().Seq():
            fp_ = z.GetFilledPolysList(L)
            for k in range(fp_.OutlineCount()):
                one = pcbnew.SHAPE_POLY_SET(); one.AddOutline(fp_.Outline(k))
                for h in range(fp_.HoleCount(k)):
                    one.AddHole(fp_.Hole(k, h))
                key = ("Z", z.GetZoneName() or z.m_Uuid.AsString()[:8], L, k); find(key)
                bb = fp_.Outline(k).BBox()
                isl.append((key, L, one, bb))

    def hits(L, pos, r=0):
        return [k for k, l, poly, bb in isl if l == L and poly.Collide(pos, r)]
    pads = []   # (key, layer, polygon)
    for fp in board.GetFootprints():
        for p in fp.Pads():
            if p.GetNetname() != net:
                continue
            key = ("P", fp.GetReference(), p.GetNumber()); find(key)
            for L in p.GetLayerSet().CuStack():
                ps = pcbnew.SHAPE_POLY_SET()
                p.TransformShapeToPolygon(ps, L, 0, MM(0.005), pcbnew.ERROR_INSIDE)
                pads.append((key, L, ps))
                o = ps.Outline(0)
                edge = []
                for i in range(o.PointCount()):
                    a_, c_ = o.CPoint(i), o.CPoint((i + 1) % o.PointCount())
                    n_ = max(1, int(math.hypot(c_.x - a_.x, c_.y - a_.y) / MM(0.05)))
                    edge += [pcbnew.VECTOR2I(int(a_.x + (c_.x - a_.x) * t / n_), int(a_.y + (c_.y - a_.y) * t / n_)) for t in range(n_)]
                pbb = p.GetBoundingBox()
                for k, l, poly, bb in isl:
                    if l == L and bb.Intersects(pbb) and (poly.Collide(p.GetPosition()) or any(poly.Collide(e, MM(0.01)) for e in edge)):
                        union(key, k)
    vias = []
    for t in board.GetTracks():
        if t.GetNetname() != net or t.GetClass() != "PCB_VIA":
            continue
        key = ("T", t.m_Uuid.AsString()); find(key)
        r = t.GetWidth(pcbnew.F_Cu) // 2
        vias.append((key, t.GetPosition(), r))
        for L in board.GetEnabledLayers().CuStack():
            for h in hits(L, t.GetPosition(), r):
                union(key, h)
            for pk, pl, ps in pads:
                if pl == L and ps.Collide(t.GetPosition(), r):
                    union(key, pk)
    segs = []
    for t in board.GetTracks():
        if t.GetNetname() != net or t.GetClass() == "PCB_VIA":
            continue
        key = ("T", t.m_Uuid.AsString()); find(key)
        L, hw, s0, s1 = t.GetLayer(), t.GetWidth() // 2, t.GetStart(), t.GetEnd()
        segs.append((key, L, hw, s0, s1))
        n_ = max(1, int(math.hypot(s1.x - s0.x, s1.y - s0.y) / MM(0.25)))
        for i in range(n_ + 1):
            for h in hits(L, pcbnew.VECTOR2I(int(s0.x + (s1.x - s0.x) * i / n_), int(s0.y + (s1.y - s0.y) * i / n_)), hw):
                union(key, h)
        for pos in (s0, s1):
            for pk, pl, ps in pads:
                if pl == L and ps.Collide(pos, hw):
                    union(key, pk)
            for vk, vp, vr in vias:
                if math.hypot(pos.x - vp.x, pos.y - vp.y) <= vr + hw:
                    union(key, vk)

    def seg_dist(p, a_, c_):
        vx, vy = c_.x - a_.x, c_.y - a_.y
        L2 = vx * vx + vy * vy
        t_ = 0.0 if L2 == 0 else max(0.0, min(1.0, ((p.x - a_.x) * vx + (p.y - a_.y) * vy) / L2))
        return math.hypot(p.x - (a_.x + t_ * vx), p.y - (a_.y + t_ * vy))
    for key, L, hw, s0, s1 in segs:
        for k2, L2, hw2, q0, q1 in segs:
            if k2 != key and L2 == L and (seg_dist(s0, q0, q1) <= hw + hw2 or seg_dist(s1, q0, q1) <= hw + hw2):
                union(key, k2)
    npads = {}
    for pk, pl, ps in pads:
        npads.setdefault(find(pk), set()).add(pk)
    main = max(npads, key=lambda r: len(npads[r])) if npads else None
    anchored = {k for k, l, poly, bb in isl if find(k) == main}
    out = []
    for k, l, poly, bb in isl:
        if k not in anchored and (names is None or k[1] in names):
            out.append({"key": [k[1], int(l), k[3]], "layer": int(l), "area": round(poly.Area() / 1e12, 2),
                        "bbox": [round(TO(bb.GetLeft()), 2), round(TO(bb.GetTop()), 2), round(TO(bb.GetRight()), 2), round(TO(bb.GetBottom()), 2)],
                        "pads": sorted("%s.%s" % (pk[1], pk[2]) for pk in npads.get(find(k), ()))})
    return out, isl, anchored
