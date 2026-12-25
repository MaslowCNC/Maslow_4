# octoroute.py: routes some nets of a board again inside a window with octoroute.cpp, the grid router next to this file.
#   import octoroute; octoroute.run(board, job) -> {"removed": [...], "added": [...]}          (changes nothing itself)
#   octoroute.put(board, result, keep)                                                      (puts a result on the board)
# job: window [x0, y0, x1, y1]; nets {name: width}; grid; cost {F, I2, B, via, t45, t90}; dear [[layer, factor, points]];
#      ban [[layers, points]] (no new tracks or vias); redo [names] (rip up from the start); rounds.
# Nets that are not listed, and the listed nets' copper outside the window, stay as they are.  Tracks run on F.Cu, In2.Cu
# and B.Cu at 45 or 90 degrees.  Planes give way (GND, VCC, 3V3); other pours and the ISL areas do not.
# Run with KiCad 10's Python.
import math
import os
import re
import subprocess
import sys
import tempfile

import pcbnew

TO, MM = pcbnew.ToMM, pcbnew.FromMM
F, B, IN1, IN2 = pcbnew.F_Cu, pcbnew.B_Cu, pcbnew.In1_Cu, pcbnew.In2_Cu
IDX = {F: 0, IN2: 1, B: 2}
LAY = [F, IN2, B]
BIT = {F: 1, IN2: 2, B: 4, IN1: 8}
NAME = {F: "F", IN1: "I1", IN2: "I2", B: "B"}
LAYER = {v: k for k, v in NAME.items()}
PLANES = ("GND", "VCC", "3V3")
KEPT = []                                            # removed items must stay referenced, or pcbnew crashes
HERE = os.path.dirname(os.path.abspath(__file__))


def P(v):
    return (TO(v.x), TO(v.y))


def V(p):
    return pcbnew.VECTOR2I(MM(round(p[0], 6)), MM(round(p[1], 6)))


def clip(a, c, w):
    """the part of a-c inside the window as (t0, t1), or None"""
    t0, t1 = 0.0, 1.0
    for i in (0, 1):
        d = c[i] - a[i]
        lo, hi = w[i], w[i + 2]
        if abs(d) < 1e-9:
            if not lo < a[i] < hi:
                return None
            continue
        u0, u1 = sorted(((lo - a[i]) / d, (hi - a[i]) / d))
        t0, t1 = max(t0, u0), min(t1, u1)
    return (t0, t1) if t1 - t0 > 1e-6 else None


def mix(a, c, t):
    return (a[0] + (c[0] - a[0]) * t, a[1] + (c[1] - a[1]) * t)


def rings(poly):
    for i in range(poly.OutlineCount()):
        o = poly.Outline(i)
        yield [P(o.CPoint(j)) for j in range(o.PointCount())]


def track(b, net, layer, w, a, c):
    t = pcbnew.PCB_TRACK(b)
    t.SetNet(b.FindNet(net))
    t.SetLayer(layer)
    t.SetWidth(MM(w))
    t.SetStart(V(a))
    t.SetEnd(V(c))
    return t


def via(b, net, at, d=0.6, h=0.3):
    v = pcbnew.PCB_VIA(b)
    v.SetNet(b.FindNet(net))
    v.SetPosition(V(at))
    v.SetWidth(MM(d))
    v.SetDrill(MM(h))
    v.SetLayerPair(F, B)
    return v


def put(b, res, keep):
    """takes the removed copper off the board and puts the added copper on it"""
    have = {}
    for t in b.GetTracks():
        have.setdefault((t.GetNetname(), "via" if t.GetClass() == "PCB_VIA" else NAME[t.GetLayer()]), []).append(t)
    same = lambda p, q: math.dist(p, q) < 0.002
    for r in res["removed"]:
        if r[1] == "via":
            hit = [t for t in have.get((r[0], "via"), []) if same(P(t.GetPosition()), r[2])]
        else:
            hit = [t for t in have.get((r[0], r[1]), []) if (same(P(t.GetStart()), r[3]) and same(P(t.GetEnd()), r[4])) or (same(P(t.GetStart()), r[4]) and same(P(t.GetEnd()), r[3]))]
        assert hit, "not on the board: %s" % (r,)
        have[(r[0], r[1])].remove(hit[0])
        b.Remove(hit[0])
        keep.append(hit[0])
    for r in res["added"]:
        t = via(b, r[0], r[2]) if r[1] == "via" else track(b, r[0], LAYER[r[1]], r[2], r[3], r[4])
        b.Add(t)
        keep.append(t)


def clusters(b, n, everything=False):
    """a net's copper and, for each item, the number of the joined-up piece it belongs to; pads only, or everything"""
    con = b.GetConnectivity()
    code = b.FindNet(n).GetNetCode()
    pads = [p for p in b.GetPads() if p.GetNetCode() == code]
    items = pads + [t for t in b.GetTracks() if t.GetNetCode() == code]
    items += [z for z in b.Zones() if z.GetNetCode() == code and not z.GetIsRuleArea()]
    uid = {i.m_Uuid.AsString(): j for j, i in enumerate(items)}
    par = list(range(len(items)))

    def root(i):
        while par[i] != i:
            i = par[i]
        return i
    for j, i in enumerate(items):
        for o in con.GetConnectedItems(i):
            m = uid.get(o.m_Uuid.AsString())
            if m is not None:
                par[root(m)] = root(j)
    return (items, [root(j) for j in range(len(items))]) if everything else (pads, [root(j) for j in range(len(pads))])


def run(b, job, dru=None, log=True):
    w = job["window"]
    S = job.get("grid", 0.05)
    names = list(job["nets"])
    num = {n: i for i, n in enumerate(names)}
    removed, added0, present, anchors = [], [], [], {n: [] for n in names}
    redo = set(job.get("redo", []))
    gone, extra = [], []                             # put back at the end: the board itself is not changed
    r3 = lambda p: [round(p[0], 4), round(p[1], 4)]
    inside = lambda p: w[0] < p[0] < w[2] and w[1] < p[1] < w[3]
    clr = {}
    for t in b.GetTracks():
        clr.setdefault(t.GetNetname(), TO(t.GetOwnClearance(t.GetLayer())))
    b.BuildConnectivity()
    for n in names:                                  # a part has moved: the old route no longer joins every pad
        if len({q for q in clusters(b, n)[1]}) > 1:
            redo.add(n)
    # 1. cut the listed nets' tracks at the window's edge
    for t in list(b.GetTracks()):
        n = t.GetNetname()
        if n not in num:
            continue
        if t.GetClass() == "PCB_VIA":
            if inside(P(t.GetPosition())):
                present.append((n, "V", P(t.GetPosition())))
                removed.append([n, "via", r3(P(t.GetPosition()))])
                b.Remove(t)
                gone.append(t)
            continue
        a, c, l, wd = P(t.GetStart()), P(t.GetEnd()), t.GetLayer(), TO(t.GetWidth())
        k = clip(a, c, w)
        if k is None:
            continue
        if l == IN1:                                 # not a layer for signals: the net finds a way without it
            assert inside(a) and inside(c), "%s: In1 track across the window's edge" % n
            removed.append([n, NAME[l], round(wd, 4), r3(a), r3(c)])
            b.Remove(t)
            gone.append(t)
            redo.add(n)
            continue
        removed.append([n, NAME[l], round(wd, 4), r3(a), r3(c)])
        b.Remove(t)
        gone.append(t)
        p, q = mix(a, c, k[0]), mix(a, c, k[1])
        present.append((n, IDX[l], p, q))
        for t0, end, cutp in ((k[0], a, p), (1 - k[1], c, q)):
            if t0 > 1e-6 and math.dist(end, cutp) > 0.001:
                s = track(b, n, l, wd, end, cutp)
                b.Add(s)
                extra.append(s)
                added0.append([n, NAME[l], round(wd, 4), r3(end), r3(cutp)])
                anchors[n].append((1 << IDX[l], cutp))
    b.BuildConnectivity()
    # 2. what is still joined outside the window is one end
    out = ["GRID %.4f %.4f %d %d %.4f" % (w[0], w[1], round((w[2] - w[0]) / S) + 1, round((w[3] - w[1]) / S) + 1, S)]
    k = job.get("cost", {})
    out.append("COST %g %g %g %g %g %g" % tuple(k.get(q, d) for q, d in (("F", 1), ("I2", 1.25), ("B", 1.1), ("via", 2.5), ("t45", .15), ("t90", .7))))
    for n in names:
        out.append("NET %d %.4f %.4f 0.3 0.3 %s" % (num[n], job["nets"][n] / 2, clr[n], n))
    for n in names:
        items, root = clusters(b, n, True)
        group = {}
        for j, i in enumerate(items):
            acc = []
            if i.GetClass() == "PAD" and inside(P(i.GetPosition())):
                c = P(i.GetPosition())
                lm = sum(BIT[l] for l in LAY if i.IsOnLayer(l))
                if i.GetAttribute() == pcbnew.PAD_ATTRIB_PTH:
                    acc.append("%d 0 0.5 %.4f %.4f 0.35" % (lm, c[0], c[1]))
                else:
                    poly = pcbnew.SHAPE_POLY_SET()
                    i.TransformShapeToPolygon(poly, i.GetLayer(), 0, MM(0.005), pcbnew.ERROR_INSIDE)
                    ring = next(rings(poly))
                    acc.append("%d 1 0.8 %.4f %.4f 0 %d %s" % (lm, c[0], c[1], len(ring), " ".join("%.4f %.4f" % q for q in ring)))
            elif i.GetClass() == "PCB_TRACK":
                for lm, q in anchors[n]:
                    if i.IsOnLayer(LAY[lm.bit_length() - 1]) and min(math.dist(q, P(e)) for e in (i.GetStart(), i.GetEnd())) < 0.002:
                        acc.append("%d 0 0 %.4f %.4f 0" % (lm, q[0], q[1]))
            if acc:
                group.setdefault(root[j], set()).update(acc)
        for g, acc in enumerate(group.values()):
            for a in sorted(acc):
                out.append("A %d %d %s" % (num[n], g, a))
    off_grid = []
    for q in anchors.values():
        for _, v in q:
            d = math.dist(v, [w[i] + round((v[i] - w[i]) / S) * S for i in (0, 1)])
            if d > 0.001:
                off_grid.append((v, d + 0.002))
    # 3. everything else is in the way
    M = 2.0
    big = (w[0] - M, w[1] - M, w[2] + M, w[3] + M)

    def seen(x0, y0, x1, y1):
        return x1 > big[0] and x0 < big[2] and y1 > big[1] and y0 < big[3]

    def cap(cls, net, mask, c, a, e, r):
        if seen(min(a[0], e[0]) - r, min(a[1], e[1]) - r, max(a[0], e[0]) + r, max(a[1], e[1]) + r):
            out.append("S %d %d %d %.4f %.4f %.4f %.4f %.4f %.4f" % (cls, net, mask, c, a[0], a[1], e[0], e[1], r))

    def pol(cls, net, mask, c, pts):
        xs, ys = [q[0] for q in pts], [q[1] for q in pts]
        if seen(min(xs), min(ys), max(xs), max(ys)):
            out.append("P %d %d %d %.4f %d %s" % (cls, net, mask, c, len(pts), " ".join("%.4f %.4f" % q for q in pts)))
    for t in b.GetTracks():
        n, me = t.GetNetname(), num.get(t.GetNetname(), -1)
        c = TO(t.GetOwnClearance(t.GetLayer()))
        if t.GetClass() == "PCB_VIA":
            at = P(t.GetPosition())
            cap(0, me, 15, c, at, at, TO(t.GetWidth(F)) / 2)
            cap(4, -1, 15, 0, at, at, TO(t.GetDrill()) / 2)
        elif t.GetLayer() in BIT:
            r = TO(t.GetWidth()) / 2
            a, e = P(t.GetStart()), P(t.GetEnd())
            if me >= 0 and t.GetLayer() != IN1:      # where its neighbours start a little beside their old place
                r = max(0.01, r - max([o for q, o in off_grid if min(math.dist(q, a), math.dist(q, e)) < 1.0] or [0]))
            cap(0, me, BIT[t.GetLayer()], c, a, e, r)
    for p in b.GetPads():
        me = num.get(p.GetNetname(), -1)
        at, d = P(p.GetPosition()), p.GetDrillSize()
        if d.x:
            r = min(TO(d.x), TO(d.y)) / 2
            h = (max(TO(d.x), TO(d.y)) / 2 - r)
            ang = p.GetOrientation().AsRadians()
            ux, uy = (math.cos(ang), -math.sin(ang)) if d.x > d.y else (math.sin(ang), math.cos(ang))
            a, e = (at[0] - ux * h, at[1] - uy * h), (at[0] + ux * h, at[1] + uy * h)
            cap(4, -1, 15, 0, a, e, r)
            if p.GetAttribute() == pcbnew.PAD_ATTRIB_NPTH:
                cap(1, -1, 15, 0, a, e, r)
                continue
        for l in LAY + [IN1]:
            if not p.IsOnLayer(l) or not p.FlashLayer(l):
                continue
            c = TO(p.GetOwnClearance(l))
            if p.GetShape() == pcbnew.PAD_SHAPE_CIRCLE:
                cap(0, me, BIT[l], c, at, at, TO(p.GetSize().x) / 2)
            else:
                poly = pcbnew.SHAPE_POLY_SET()
                p.TransformShapeToPolygon(poly, l, 0, MM(0.005), pcbnew.ERROR_OUTSIDE)
                for ring in rings(poly):
                    pol(0, me, BIT[l], c, ring)
                    if not d.x:
                        pol(5, -1, BIT[l], 0, ring)
    open_to = {}                                     # the ISL areas: nets that may enter
    if dru:
        for r in re.findall(r'\(condition "([^"]*ISL_[^"]*)"\)', open(dru).read()):
            open_to[re.search(r"ISL_\d+", r).group(0)] = re.findall(r"NetName != '([^']*)'", r)
    zones = list(b.Zones())
    for f in b.GetFootprints():
        zones += list(f.Zones())
    for z in zones:
        m = sum(BIT[l] for l in LAY if z.IsOnLayer(l))
        if not m:
            continue
        poly = [q for q in rings(z.Outline())]
        if z.GetIsRuleArea():
            isl = z.GetZoneName().startswith("ISL_")
            if isl or z.GetDoNotAllowTracks():
                who = [num[n] for n in open_to.get(z.GetZoneName(), []) if n in num]
                for q in poly:
                    pol(3 if isl or z.GetDoNotAllowVias() else 6, who[0] if who else -1, m, 0, q)
        elif z.GetNetname() not in PLANES or z.GetZoneName().startswith("VCC C74"):
            for q in poly:
                pol(0, num.get(z.GetNetname(), -1), m, max(0.15, TO(z.GetLocalClearance() or 0)), q)
    for ls, q in job.get("ban", []):
        pol(3, -1, sum(BIT[LAYER[l]] for l in ls), 0, [tuple(v) for v in q])
    for d in b.GetDrawings():
        if d.GetLayer() != pcbnew.Edge_Cuts:
            continue
        if d.GetShape() == pcbnew.SHAPE_T_CIRCLE:
            cap(1, -1, 15, 0, P(d.GetCenter()), P(d.GetCenter()), TO(d.GetRadius()))
            continue
        poly = pcbnew.SHAPE_POLY_SET()
        if d.GetShape() == pcbnew.SHAPE_T_POLY:
            poly = d.GetPolyShape()
        else:
            d.TransformShapeToPolygon(poly, pcbnew.Edge_Cuts, 0, MM(0.005), pcbnew.ERROR_INSIDE)
        for q in rings(poly):
            for a, e in zip(q, q[1:] + q[:1]):
                cap(1, -1, 15, 0, a, e, 0)
    edge = pcbnew.SHAPE_POLY_SET()
    b.GetBoardPolygonOutlines(edge, False)
    out.append("REG 1 %d %s" % (edge.Outline(0).PointCount(), " ".join("%.4f %.4f" % q for q in next(rings(edge)))))
    for l, c, q in job.get("dear", []):
        out.append("ZC %d %g %d %s" % (IDX[LAYER[l]], c, len(q), " ".join("%.4f %.4f" % tuple(v) for v in q)))
    for p in present:
        out.append("V %d %.4f %.4f" % (num[p[0]], *p[2]) if p[1] == "V" else "I %d %d %.4f %.4f %.4f %.4f" % (num[p[0]], p[1], *p[2], *p[3]))
    for n in sorted(redo):
        out.append("DIRTY %d" % num[n])
    for t in extra:
        b.Remove(t)
    for t in gone:
        b.Add(t)
    KEPT.extend(extra + gone)
    # 4. the router
    tmp = tempfile.mkdtemp(prefix="octoroute")
    exe = job.get("router") or os.path.join(tmp, "octoroute")
    if not os.path.exists(exe):
        subprocess.run(["c++", "-O3", "-march=native", "-std=c++17", "-w", "-o", exe, os.path.join(HERE, "octoroute.cpp")], check=True)
    fi, fo = os.path.join(tmp, "in.txt"), os.path.join(tmp, "out.txt")
    open(fi, "w").write("\n".join(out) + "\n")
    if log:
        print("  %s: %d lines for the router in %s" % (job.get("name", ""), len(out), fi))
    p = subprocess.run([exe, fi, fo, str(job.get("rounds", 60))], capture_output=True, text=True)
    if log:
        print("\n".join("    " + l for l in p.stderr.strip().split("\n")))
    ok = p.returncode == 0
    # 5. back to board coordinates: changed nets take the new copper, the others get their old pieces back
    new, cur = {}, None
    for line in open(fo):
        q = line.rstrip("\n").split(" ")
        if q[0] == "NET":
            cur = " ".join(q[1:])
            new[cur] = {"s": [], "v": []}
        elif q[0] == "T":
            new[cur]["s"].append([int(q[1]), (float(q[2]), float(q[3])), (float(q[4]), float(q[5]))])
        elif q[0] == "V":
            new[cur]["v"].append((float(q[1]), float(q[2])))
    res = {"removed": [r for r in removed if r[0] in new], "added": [r for r in added0 if r[0] in new]}
    for n, r in new.items():
        segs = snap(r["s"], r["v"], [q for lm, q in anchors[n]], S)
        for l, a, c in segs:
            res["added"].append([n, NAME[LAY[l]], job["nets"][n], r3(a), r3(c)])
        for v in r["v"]:
            res["added"].append([n, "via", r3(v)])
    return ok, res


def snap(segs, vias, anchors, S):
    """shifts end pieces sideways by less than a grid step so that they pass exactly through the old tracks' ends"""
    key = lambda p: (round(p[0], 4), round(p[1], 4))
    segs = [[l, key(a), key(c)] for l, a, c in segs]
    for q in anchors:
        hit = [(i, e) for i, s in enumerate(segs) for e in (1, 2) if math.dist(s[e], q) < S * 0.75 and math.dist(s[e], q) > 1e-4]
        if not hit:
            continue
        i, e = hit[0]
        l, g, far = segs[i][0], segs[i][e], segs[i][3 - e]
        dx, dy = (far[0] - g[0]), (far[1] - g[1])
        n = math.hypot(dx, dy)
        dx, dy = dx / n, dy / n
        nxt = [(j, f) for j, s in enumerate(segs) for f in (1, 2) if j != i and s[0] == l and s[f] == far]
        free = len(nxt) == 1 and far not in [key(v) for v in vias] and len(hit) == 1
        if free:
            j, f = nxt[0]
            h = segs[j][3 - f]
            ex, ey = h[0] - far[0], h[1] - far[1]
            m = math.hypot(ex, ey)
            ex, ey = ex / m, ey / m
            den = dx * ey - dy * ex
            t = ((far[0] - q[0]) * ey - (far[1] - q[1]) * ex) / den if abs(den) > 1e-6 else 0
            p = (q[0] + t * dx, q[1] + t * dy)
            if abs(den) > 1e-6 and t > 0 and math.dist(p, far) < 2 * S and (h[0] - p[0]) * ex + (h[1] - p[1]) * ey > 0:
                segs[i][e], segs[i][3 - e] = q, p
                segs[j][f] = p
                continue
        # one straight piece only: a short 45 degree step in its middle
        off = ((q[0] - g[0]) * -dy + (q[1] - g[1]) * dx)
        along = (q[0] - g[0]) * dx + (q[1] - g[1]) * dy
        if n > 6 * abs(off) + 0.2 and len(hit) == 1:
            a = (g[0] + dx * along - dy * off, g[1] + dy * along + dx * off)
            m1 = (a[0] + dx * n / 2, a[1] + dy * n / 2)
            m2 = (g[0] + dx * (along + n / 2 + abs(off)), g[1] + dy * (along + n / 2 + abs(off)))
            if abs(off) < 1e-4:
                segs[i][e] = q
            else:
                segs[i] = [l, a, m1]
                segs += [[l, m1, m2], [l, m2, far]]
        else:
            segs.append([l, q, g])
    return segs


if __name__ == "__main__":
    # octoroute.py <board.kicad_pcb> <routes.json> [--from <job>] [--save <board.kicad_pcb>]: runs the file's jobs one after
    # the other, each on top of the one before, and writes their results into the same file; --from keeps the results of
    # the jobs before the named one.
    import json
    import shutil
    path, jf = sys.argv[1], sys.argv[2]
    board = pcbnew.LoadBoard(path)
    data = json.load(open(jf))
    first = [j["name"] for j in data["jobs"]].index(sys.argv[sys.argv.index("--from") + 1]) if "--from" in sys.argv else 0
    data["results"], held, good = data["results"][:first], [], True
    for res in data["results"]:
        put(board, res, held)
    for job in data["jobs"][first:]:
        ok, res = run(board, job, path.replace(".kicad_pcb", ".kicad_dru"))
        good &= ok
        data["results"].append(res)
        put(board, res, held)
        print("  %s: %s, %d pieces off, %d on" % (job.get("name", ""), "done" if ok else "NOT DONE", len(res["removed"]), len(res["added"])))
    lines = lambda q: "[\n" + ",\n".join("   " + json.dumps(v) for v in q) + "]"
    with open(jf, "w") as f:
        f.write('{"jobs": ' + lines(data["jobs"]) + ',\n"results": [\n' + ",\n".join('  {"removed": %s,\n   "added": %s}' % (lines(r["removed"]), lines(r["added"])) for r in data["results"]) + "]}\n")
    if "--save" in sys.argv:
        to = sys.argv[sys.argv.index("--save") + 1]
        pro = to.replace(".kicad_pcb", ".kicad_pro")
        pcbnew.ZONE_FILLER(board).Fill(board.Zones())
        if os.path.exists(pro):
            shutil.copy2(pro, pro + ".keep")
        pcbnew.SaveBoard(to, board)
        if os.path.exists(pro + ".keep"):
            shutil.move(pro + ".keep", pro)
    sys.exit(0 if good else 1)
