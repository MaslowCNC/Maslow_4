# silkfix.py in.kicad_pcb out.kicad_pcb moved.json : gives the reference texts of moved parts a free place next to the part (KiCad Python)
import pcbnew,sys,json,math
b=pcbnew.LoadBoard(sys.argv[1]); TO,MM=pcbnew.ToMM,pcbnew.FromMM; moved=set(json.load(open(sys.argv[3])))
def bx(r,g=0): return (TO(r.GetLeft())-g,TO(r.GetTop())-g,TO(r.GetRight())+g,TO(r.GetBottom())+g)
def ov(a,c): return max(0,min(a[2],c[2])-max(a[0],c[0]))*max(0,min(a[3],c[3])-max(a[1],c[1]))
E=b.GetBoardEdgesBoundingBox(); ps=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(ps,False)
def inside(a): return all(ps.Contains(pcbnew.VECTOR2I(MM(x),MM(y))) for x in(a[0]-.3,a[2]+.3) for y in(a[1]-.3,a[3]+.3))
S={pcbnew.F_SilkS:[],pcbnew.B_SilkS:[]}; CU={pcbnew.F_SilkS:pcbnew.F_Cu,pcbnew.B_SilkS:pcbnew.B_Cu}; T={}
for f in b.GetFootprints():
    for p in f.Pads():
        for s,c in CU.items():
            if p.IsOnLayer(c) or p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH: S[s].append((bx(p.GetBoundingBox(),.08),f.GetReference(),'pad'))
    for g in f.GraphicalItems():
        if g.GetLayer() in S and not hasattr(g,'GetText'): S[g.GetLayer()].append((bx(g.GetBoundingBox(),.08),f.GetReference(),'line'))
        elif g.GetLayer() in S and hasattr(g,'IsVisible') and g.IsVisible(): S[g.GetLayer()].append((bx(g.GetBoundingBox(),.05),f.GetReference(),'text'))
for d in b.GetDrawings():
    if d.GetLayer() in S: S[d.GetLayer()].append((bx(d.GetBoundingBox(),.05),'board','text'))
R={f.GetReference():f for f in b.GetFootprints()}
def tb(f): return bx(f.Reference().GetBoundingBox())
def hit(f,a):
    l=f.Reference().GetLayer(); s=sum(ov(a,o)+.05 for o,ref,k in S[l] if ov(a,o)>1e-4)
    for g in R.values():
        if g is not f and g.Reference().IsVisible() and g.Reference().GetLayer()==l and ov(a,tb(g))>1e-4: s+=ov(a,tb(g))+.05
    return s+(0 if inside(a) else 5)
# the connector label BL makes room for C21
for d in b.GetDrawings():
    if hasattr(d,'GetText') and d.GetText()=='BL' and '--bl' in sys.argv:
        best=min(((math.hypot(x,y),x,y) for x in [k*.25 for k in range(-12,13)] for y in [k*.25 for k in range(-12,13)] if all(ov((bx(d.GetBoundingBox())[0]+x,bx(d.GetBoundingBox())[1]+y,bx(d.GetBoundingBox())[2]+x,bx(d.GetBoundingBox())[3]+y),o)<1e-4 for o,ref,k in S[d.GetLayer()] if not(ref=='board' and ov(o,bx(d.GetBoundingBox()))>1))),default=None)
        if best: d.Move(pcbnew.VECTOR2I(MM(best[1]),MM(best[2]))); S[d.GetLayer()]=[o for o in S[d.GetLayer()] if not(o[1]=='board' and ov(o[0],bx(d.GetBoundingBox()))>1)]+[(bx(d.GetBoundingBox(),.05),'board','text')]; print('BL moved',best)
n=h=0
for ref,f in sorted(R.items()):
    r=f.Reference()
    if not r.IsVisible() or r.GetLayer() not in S: continue
    a=tb(f); s=hit(f,a)
    if s==0 or (ref not in moved and ref not in ('C164','R178','R18')): continue
    p0,a0=r.GetPosition(),r.GetTextAngleDegrees(); body=bx(f.GetBoundingBox(False,False) if f.GetBoundingBox.__doc__ and 'bool' in f.GetBoundingBox.__doc__ else f.GetBoundingBox(False)); cx,cy=(body[0]+body[2])/2,(body[1]+body[3])/2; best=None
    for ang in (0,90):
        r.SetTextAngleDegrees(ang); r.SetPosition(pcbnew.VECTOR2I(MM(cx),MM(cy))); q=tb(f); w,hh=q[2]-q[0],q[3]-q[1]; ox,oy=cx-(q[0]+q[2])/2,cy-(q[1]+q[3])/2
        for g in (.12,.3,.6,1.0):
            for sx,sy in ((0,-1),(0,1),(-1,0),(1,0),(-1,-1),(1,-1),(-1,1),(1,1)):
                for t in (0,-.4,.4,-.8,.8):
                    x=cx+sx*((body[2]-body[0]+w)/2+g)+(t if sx==0 else 0); y=cy+sy*((body[3]-body[1]+hh)/2+g)+(t if sy==0 else 0); a=(x-w/2,y-hh/2,x+w/2,y+hh/2); c=hit(f,a)*20+g+abs(t)*.3+(.2 if ang else 0)+(.3 if sx and sy else 0)
                    if best is None or c<best[0]: best=(c,x+ox,y+oy,ang,hit(f,a))
    if best[4]==0: r.SetTextAngleDegrees(best[3]); r.SetPosition(pcbnew.VECTOR2I(MM(best[1]),MM(best[2]))); n+=1
    else: r.SetPosition(p0); r.SetTextAngleDegrees(a0); r.SetVisible(False); h+=1; print('hidden',ref)
b.Save(sys.argv[2]); print('labels moved',n,'hidden',h)
