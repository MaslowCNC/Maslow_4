# chk6.py old new : same parts, values, footprints, pads and nets; outline; angles; parts in forbidden places (KiCad Python)
import pcbnew,sys,math,collections
TO=pcbnew.ToMM; A,B=[pcbnew.LoadBoard(f) for f in sys.argv[1:3]]
def parts(b): return {f.GetReference():(f.GetValue(),f.GetFPIDAsString(),f.GetPath().AsString(),tuple(sorted((p.GetNumber(),p.GetNetname(),round(TO(p.GetSize().x),3),round(TO(p.GetSize().y),3),round(TO(p.GetDrillSize().x),3)) for p in f.Pads()))) for f in b.GetFootprints()}
a,c=parts(A),parts(B); print('parts',len(a),len(c),'changed:',[r for r in sorted(set(a)|set(c)) if a.get(r)!=c.get(r)] or 'none')
pos=lambda b:{f.GetReference():(round(TO(f.GetX()),3),round(TO(f.GetY()),3),f.GetOrientationDegrees()%360,b.GetLayerName(f.GetLayer())) for f in b.GetFootprints()}
p,q=pos(A),pos(B); mv=[r for r in p if p[r]!=q[r]]; k=collections.Counter(''.join(x for x in r if x.isalpha()) for r in mv); print('moved',len(mv),dict(k),'side changed',[r for r in mv if p[r][3]!=q[r][3]])
def edge(b): s=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(s,False); return s
ea,eb=edge(A),edge(B); d=pcbnew.SHAPE_POLY_SET(ea); d.BooleanXor(eb); print('outline difference mm2',round(d.Area()/1e12,6))
hole=lambda b:sorted((round(TO(p.GetX()),3),round(TO(p.GetY()),3),round(TO(p.GetDrillSize().x),3)) for f in b.GetFootprints() for p in f.Pads() if p.GetDrillSize().x and f.GetReference() not in mv); print('drilled pads same place',hole(A)==hole(B),len(hole(B)))
odd=[]; L=collections.Counter(); W=collections.Counter()
for t in B.GetTracks():
    if t.GetClass()=='PCB_VIA': continue
    dx,dy=abs(t.GetEnd().x-t.GetStart().x),abs(t.GetEnd().y-t.GetStart().y); L[B.GetLayerName(t.GetLayer())]+=math.hypot(dx,dy)/1e6; W[round(TO(t.GetWidth()),2)]+=math.hypot(dx,dy)/1e6
    if min(dx,dy)>2 and abs(dx-dy)>1500: odd.append((t.GetNetname(),B.GetLayerName(t.GetLayer()),round(TO(t.GetStart().x),2),round(TO(t.GetStart().y),2),round(TO(dx),3),round(TO(dy),3)))
print('not 45/90:',len(odd),odd[:5]); print('track mm per layer',{k:round(v) for k,v in L.items()}); print('widths mm',{k:round(v) for k,v in sorted(W.items())})
# parts under/over mechanical limits
bad=[]
for f in B.GetFootprints():
    r=f.GetReference(); bb=f.GetCourtyard(f.GetLayer()).BBox() if f.GetCourtyard(f.GetLayer()).OutlineCount() else f.GetBoundingBox(False)
    x0,y0,x1,y1=TO(bb.GetLeft()),TO(bb.GetTop()),TO(bb.GetRight()),TO(bb.GetBottom()); far=max(math.hypot(x,y) for x in(x0,x1) for y in(y0,y1)); near=math.hypot(max(x0,min(0,x1)),max(y0,min(0,y1)))
    if r in mv and f.GetLayer()==pcbnew.B_Cu:
        for R in (18,27):
            if near<R<far: bad.append((r,'crosses r%d'%R))
    if r in mv and f.GetLayer()==pcbnew.F_Cu and y1>25.5 and not(x0>=19.4 or x1<=-19.4): bad.append((r,'in the dust channel'))
print('mechanical:',bad or 'fine')
ps=eb
