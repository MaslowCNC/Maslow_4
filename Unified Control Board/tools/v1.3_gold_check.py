"""v1.3's gold decoration: do the openings in the black coating keep their distances?
usage: $KP tools/v1.3_gold_check.py ["Unified Control Board.kicad_pcb"]      (KiCad's Python, about half a minute)

The decoration is openings in the coating (polygons on F.Mask and B.Mask, one locked group per side) over ground copper that is
there anyway; the gold is the ENIG finish. KiCad's DRC reports an opening over two nets, not one that comes too close. Run
this after any change to tracks, areas, parts or texts on the outer layers. It ends with 1 if a rule is broken."""
import math, os, sys
import pcbnew

MM = pcbnew.FromMM
ROUND = pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS
SHAPES = pcbnew.SHAPE_POLY_SET
ERR = MM(0.005)
EPS = 1e-3          # mm2: rounding at the edges
RISER_R = 27.0      # mm: the dust riser and the spindle motor sit inside this circle on the bottom
BRIDGE = 0.13       # mm: narrowest strip of black that is sure to stay on the board
board = pcbnew.LoadBoard(sys.argv[1] if len(sys.argv) > 1 else 'Unified Control Board.kicad_pcb')
area = lambda s: s.Area() / 1e12
bad = 0


def report(side, text, ok):
    global bad
    bad += not ok
    print('%-10s %-4s %s' % (side, 'ok' if ok else 'BAD', text))


def high_current(net):
    return net in ('VCC', 'VIN_RAW', 'VSUP', 'VCAP') or net.startswith(('PH', 'VM', 'SW_')) or ' OUT' in net


def grown(s, mm):
    q = SHAPES(s)
    q.Inflate(MM(mm), ROUND, ERR)
    return q


def common(a, b):
    q = SHAPES(a)
    q.BooleanIntersection(b)
    return area(q)


for side, cu, mask, silk in (('top', pcbnew.F_Cu, pcbnew.F_Mask, pcbnew.F_SilkS), ('underside', pcbnew.B_Cu, pcbnew.B_Mask, pcbnew.B_SilkS)):
    gold, ground, live, pads, hot, soldered, keepout, white = (SHAPES() for _ in range(8))
    add = lambda item, to, layer=cu: item.TransformShapeToPolygon(to, layer, 0, ERR, pcbnew.ERROR_OUTSIDE)
    n = 0
    for d in board.GetDrawings():
        if d.GetLayer() == mask and d.GetClass() == 'PCB_SHAPE':
            add(d, gold, mask)
            n += 1
        elif d.GetLayer() == silk:
            add(d, white, silk)
    for f in board.GetFootprints():
        for d in list(f.GraphicalItems()) + [x for x in f.GetFields() if x.IsVisible()]:
            if d.GetLayer() == silk:
                add(d, white, silk)
    for z in board.Zones():
        if z.GetIsRuleArea():
            if z.IsOnLayer(cu):
                keepout.Append(SHAPES(z.Outline()))
        elif z.IsOnLayer(cu):
            (ground if z.GetNetname() == 'GND' else live).Append(z.GetFilledPolysList(cu))
    for t in board.GetTracks():
        if t.IsOnLayer(cu) and t.GetNetname() != 'GND':
            add(t, live)
    for p in board.GetPads():
        if not p.IsOnLayer(cu):
            continue
        if p.GetNetname() != 'GND':
            add(p, live)
            add(p, pads)
        if high_current(p.GetNetname()):
            add(p, hot)
        if p.GetDrillSizeX() > MM(0.45) and p.GetAttribute() != pcbnew.PAD_ATTRIB_NPTH:
            add(p, soldered)
    for s in (gold, ground, live, pads, hot, soldered, keepout, white):
        s.Simplify()
    print('%-10s      %d pieces, %.0f mm2 of gold' % (side, n, area(gold)))
    off = SHAPES(gold)
    off.BooleanSubtract(ground)
    report(side, 'all of it on ground copper (%.4f mm2 off)' % area(off), area(off) < EPS)
    for name, what, mm in (('other copper', live, 0.30), ('open pads', pads, 0.49), ('36 V and motor pads', hot, 0.98),
                           ('hand-soldered pads', soldered, 1.45), ('white print', white, 0.20)):
        over = common(grown(what, mm), gold)
        report(side, '%.2f mm from %s (%.4f mm2 closer)' % (mm, name, over), over < EPS)
    over = common(keepout, gold)
    report(side, 'none in a keep-out area, the antenna among them (%.4f mm2)' % over, over < EPS)
    if side == 'underside':
        c = pcbnew.SHAPE_LINE_CHAIN()
        for k in range(360):
            c.Append(MM(RISER_R * math.cos(math.radians(k))), MM(RISER_R * math.sin(math.radians(k))))
        c.SetClosed(True)
        ring = SHAPES()
        ring.AddOutline(c)
        over = common(ring, gold)
        report(side, 'none under the dust riser and the motor, r %.0f (%.4f mm2)' % (RISER_R, over), over < EPS)
    closed = grown(gold, BRIDGE / 2 - 0.002)
    closed.Inflate(-MM(BRIDGE / 2 - 0.002), ROUND, ERR)
    closed.BooleanSubtract(grown(gold, 0.012))
    print('%-10s      black strips narrower than %.2f mm: %.3f mm2 (%.2f %% of the gold)' % (side, BRIDGE, area(closed), 100 * area(closed) / max(area(gold), 1e-9)))
print('rules broken:', bad)
sys.stdout.flush()
os._exit(1 if bad else 0)     # KiCad's Python can crash while it cleans up
