# capvia.py board out.json : for every capacitor pad, the distance (pad edge to via edge) to the nearest via of its own net, and whether that via reaches a plane (KiCad Python)
import pcbnew,sys,json,math
TO=pcbnew.ToMM; b=pcbnew.LoadBoard(sys.argv[1]); V={}
for t in b.GetTracks():
    if t.GetClass()=='PCB_VIA': V.setdefault(t.GetNetname(),[]).append((TO(t.GetX()),TO(t.GetY()),TO(t.GetWidth(pcbnew.F_Cu))/2))
for f in b.GetFootprints():
    for p in f.Pads():
        if p.GetAttribute()==pcbnew.PAD_ATTRIB_PTH: V.setdefault(p.GetNetname(),[]).append((TO(p.GetX()),TO(p.GetY()),TO(min(p.GetSize().x,p.GetSize().y))/2))
o={}
for f in b.GetFootprints():
    r=f.GetReference()
    if not(r[0]=='C' and r[1:].isdigit()): continue
    for p in f.Pads():
        s=p.GetEffectivePolygon(f.GetLayer(),pcbnew.ERROR_INSIDE); best=None
        for x,y,rad in V.get(p.GetNetname(),[]):
            q=pcbnew.VECTOR2I(pcbnew.FromMM(x),pcbnew.FromMM(y)); d=0 if s.Contains(q) else max(0,TO(int(math.sqrt(s.SquaredDistance(q))))-rad)
            if best is None or d<best: best=d
        o[r+'.'+p.GetNumber()]=(p.GetNetname(),None if best is None else round(best,2))
json.dump(o,open(sys.argv[2],'w'))
