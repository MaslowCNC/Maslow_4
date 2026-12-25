# pour6.py in.kicad_pcb out.kicad_pcb : after routing, every wide motor phase run (1.4 mm track) grows into a pour;
# neighbours share the free space evenly, signals keep 0.25 mm, sensitive lines 1 mm
import pcbnew,sys,math,re
MM=1e6; F,B=pcbnew.F_Cu,pcbnew.B_Cu; b=pcbnew.LoadBoard(sys.argv[1]); keep=[]
QUIET=re.compile(r'^(S[ABC][12]|IS[ABC][12]|TEMP\d|VBUS_SENSE|FB|COMP.*|RT|ADC.*|Net-\(U\d-IPROPI\))$')
GAP,HWMAX,STEP=.25,1.5,.02
def dpsimp(pts,tol):
    """Douglas-Peucker on a closed ring"""
    def rec(a,b):
        (x0,y0),(x1,y1)=pts[a],pts[b]; L=math.hypot(x1-x0,y1-y0); best=0; k=-1
        for i in range(a+1,b):
            x,y=pts[i]; d=math.hypot(x-x0,y-y0) if L==0 else abs((x1-x0)*(y0-y)-(x0-x)*(y1-y0))/L
            if d>best: best=d; k=i
        return rec(a,k)+rec(k,b) if best>tol else [a]
    n=len(pts); far=max(range(n),key=lambda i:(pts[i][0]-pts[0][0])**2+(pts[i][1]-pts[0][1])**2)
    return [pts[i] for i in rec(0,far)]+[pts[(far+i)%n] for i in [0]]+[pts[i] for i in recshift(pts,far,tol)]
def recshift(pts,far,tol):
    q=pts[far:]+[pts[0]]
    def rec(a,b):
        (x0,y0),(x1,y1)=q[a],q[b]; L=math.hypot(x1-x0,y1-y0); best=0; k=-1
        for i in range(a+1,b):
            x,y=q[i]; d=math.hypot(x-x0,y-y0) if L==0 else abs((x1-x0)*(y0-y)-(x0-x)*(y1-y0))/L
            if d>best: best=d; k=i
        return rec(a,k)+rec(k,b) if best>tol else [a]
    return [far+i for i in rec(0,len(q)-1)[1:]]
def phase_pours():
    out=[]; ERR=int(.005*MM); OUT_=pcbnew.ERROR_OUTSIDE; edge=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(edge,False)
    edge.Deflate(int(.55*MM),pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS,ERR)
    for l in (F,B):
        runs={}
        for t in b.GetTracks():
            if t.GetClass()=='PCB_TRACK' and t.GetLayer()==l and t.GetNetname().startswith('PH') and t.GetWidth()>=1.0*MM: runs.setdefault(t.GetNetname(),[]).append(t)
        cache={}
        def buf(n,w):
            k=(n,round(w,3))
            if k not in cache:
                ps=pcbnew.SHAPE_POLY_SET()
                for t in runs[n]: t.TransformShapeToPolygon(ps,l,int(w*MM)-t.GetWidth()//2,ERR,OUT_)
                ps.Simplify(); cache[k]=ps
            return cache[k]
        for n in sorted(runs):
            A=pcbnew.SHAPE_POLY_SET(buf(n,.7)); w=.7+STEP
            while w<=HWMAX+1e-9:
                q=pcbnew.SHAPE_POLY_SET(buf(n,w))
                for m in runs:
                    if m!=n: q.BooleanSubtract(buf(m,w+GAP))
                A.BooleanAdd(q); w+=STEP
            # other nets' copper, holes and keep-outs
            X=pcbnew.SHAPE_POLY_SET(); c=int(GAP*MM)
            for f in b.GetFootprints():
                for p in f.Pads():
                    if p.GetNetname()==n: continue
                    if p.IsOnLayer(l): p.TransformShapeToPolygon(X,l,int(.75*MM) if p.GetNetname()=='GND' and p.GetDrillSize().x else c,ERR,OUT_)      # room for the thermal spokes
                    if p.GetDrillSize().x: p.TransformHoleToPolygon(X,int(.3*MM),ERR,OUT_)
            for t in b.GetTracks():
                if t.GetNetname()!=n and (t.GetClass()=='PCB_VIA' or t.GetLayer()==l): t.TransformShapeToPolygon(X,l,int(1.0*MM) if QUIET.match(t.GetNetname()) and t.GetClass()!='PCB_VIA' else c,ERR,OUT_)
            for z in b.Zones():
                if not z.GetIsRuleArea() and z.IsOnLayer(l) and z.GetNetname()!=n and z.GetAssignedPriority()>=10:
                    q=pcbnew.SHAPE_POLY_SET(z.Outline()); q.Inflate(c,pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS,ERR); X.BooleanAdd(q)
            if l==F:
                for s in (1,-1):
                    q=pcbnew.SHAPE_POLY_SET(); q.NewOutline(); [q.Append(int((s*10.85+3.4*math.cos(a*math.pi/24))*MM),int((-6.26+3.4*math.sin(a*math.pi/24))*MM)) for a in range(48)]; X.BooleanAdd(q)
            X.Simplify(); A.BooleanSubtract(X); A.BooleanIntersection(edge)
            A.Deflate(int(.15*MM),pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS,ERR); A.Inflate(int(.15*MM),pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS,ERR); A.Simplify()
            for k in range(A.OutlineCount()):
                r=[(v.x/MM,v.y/MM) for v in A.Outline(k).CPoints()]
                area=abs(sum(r[i-1][0]*r[i][1]-r[i][0]*r[i-1][1] for i in range(len(r))))/2
                if area<4: continue
                s=dpsimp(r,.012); out.append((n,l,s,area))
    for n,l,s,area in out:
        z=pcbnew.ZONE(b); keep.append(z); z.SetZoneName(f'{n} run'); z.SetLayer(l); z.SetNet(b.FindNet(n)); o=z.Outline(); o.NewOutline(); [o.Append(int(round(x*MM)),int(round(y*MM))) for x,y in s]
        z.SetAssignedPriority(5); z.SetLocalClearance(int(GAP*MM)); z.SetMinThickness(int(.25*MM)); z.SetPadConnection(pcbnew.ZONE_CONNECTION_FULL); z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS); b.Add(z)
    print('phase pours',[(n,'F' if l==F else 'B',len(s),round(a,1)) for n,l,s,a in out])
phase_pours(); b.Save(sys.argv[2])
