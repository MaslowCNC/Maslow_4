# stitch6.py in.kicad_pcb out.kicad_pcb [reach mm] [vias.txt] : extra ground vias where the ground fill of a layer is far from one.
# With vias.txt (x y per line) it places exactly those and does not search.
import pcbnew,sys,math,numpy as np
MM=1e6; b=pcbnew.LoadBoard(sys.argv[1]); REACH=float(sys.argv[3]) if len(sys.argv)>3 else 6.0; ST=.2; X0,Y0,X1,Y1=-52,-46,52,78; NX,NY=int((X1-X0)/ST),int((Y1-Y0)/ST)
F,I2,B=pcbnew.F_Cu,pcbnew.In2_Cu,pcbnew.B_Cu; ERR=int(.01*MM); OUT=pcbnew.ERROR_OUTSIDE; RND=pcbnew.CORNER_STRATEGY_ROUND_ALL_CORNERS
def fill(ps):
    m=np.zeros((NY,NX),bool)
    for k in range(ps.OutlineCount()):
        e=[]
        for r in [ps.Outline(k)]+[ps.Hole(k,h) for h in range(ps.HoleCount(k))]:
            p=np.array([(q.x/MM,q.y/MM) for q in r.CPoints()]); e.append(np.hstack([p,np.roll(p,-1,0)]))
        e=np.vstack(e); o=np.zeros((NY,NX),bool)
        for j in range(max(0,int((e[:,1].min()-Y0)/ST-1)),min(NY-1,int((e[:,1].max()-Y0)/ST+1))+1):
            y=Y0+(j+.5)*ST; a=((e[:,1]<=y)&(y<e[:,3]))|((e[:,3]<=y)&(y<e[:,1]))
            if not a.any(): continue
            q=e[a]; xs=np.sort(q[:,0]+(y-q[:,1])*(q[:,2]-q[:,0])/(q[:,3]-q[:,1]))
            for u,v in zip(xs[::2],xs[1::2]): o[j,max(0,int(math.ceil((u-X0)/ST-.5))):max(0,int(math.floor((v-X0)/ST-.5))+1)]=True
        m|=o
    return m
R,CL=.25,.2; grow=int((R+CL)*MM); X=pcbnew.SHAPE_POLY_SET()
for f in b.GetFootprints():
    for p in f.Pads():
        g=p.GetNetname()=='GND'
        for l in (F,I2,B):
            if p.IsOnLayer(l): p.TransformShapeToPolygon(X,l,grow if not g else int(.35*MM),ERR,OUT)
        if p.GetDrillSize().x: p.TransformHoleToPolygon(X,int(.45*MM),ERR,OUT)
gv=[]
for t in b.GetTracks():
    v=t.GetClass()=='PCB_VIA'
    if v and t.GetNetname()=='GND': gv.append((t.GetX()/MM,t.GetY()/MM))
    if t.GetNetname()!='GND':
        for l in ((F,) if v else (t.GetLayer(),)): t.TransformShapeToPolygon(X,l,grow,ERR,OUT)
for z in b.Zones():
    if z.GetIsRuleArea():
        if z.GetDoNotAllowVias(): q=pcbnew.SHAPE_POLY_SET(z.Outline()); q.Inflate(int(R*MM),RND,ERR); X.BooleanAdd(q)
        continue
    if z.GetNetname()=='GND': continue
    for l in (F,I2,B):
        if z.IsOnLayer(l): q=pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(l)); q.Inflate(grow,RND,ERR); X.BooleanAdd(q)
X.Simplify(); block=fill(X); ed=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(ed,False); ed.Deflate(int((.5+R)*MM),RND,ERR); block|=~fill(ed)
yy,xx=np.mgrid[0:NY,0:NX]; cx=X0+(xx+.5)*ST; cy=Y0+(yy+.5)*ST; rr=np.hypot(cx,cy); block|=(abs(rr-18)<.6)|(abs(rr-27)<.6)
for s in (1,-1): block|=np.hypot(cx-s*10.85,cy+6.26)<3.45
for f in b.GetFootprints():
    for p in f.Pads():
        if p.GetNetname()=='GND' and p.GetAttribute()==pcbnew.PAD_ATTRIB_PTH: gv.append((p.GetX()/MM,p.GetY()/MM))
gnd={l:np.zeros((NY,NX),bool) for l in (F,I2,B)}
for z in b.Zones():
    if not z.GetIsRuleArea() and z.GetNetname()=='GND':
        for l in gnd:
            if z.IsOnLayer(l): gnd[l]|=fill(z.GetFilledPolysList(l))
from scipy.ndimage import label
def dist(P): 
    d=np.full((NY,NX),1e9)
    for x,y in P: d=np.minimum(d,np.hypot(cx-x,cy-y))
    return d
D=dist(gv); ok=~block&(D>.9); new=[]
# weight: ground copper on L3 and the outer layers that is further than REACH from a ground via of the same piece
lab={l:label(gnd[l])[0] for l in gnd}
def need():
    w=np.zeros((NY,NX)); pd={}
    for l in gnd:
        dl=np.full((NY,NX),1e9)
        ids={}
        for x,y in gv+new:
            j,i=int((y-Y0)/ST),int((x-X0)/ST); k=0
            for dj,di in ((0,0),(3,0),(-3,0),(0,3),(0,-3)):
                if 0<=j+dj<NY and 0<=i+di<NX and lab[l][j+dj,i+di]: k=lab[l][j+dj,i+di]; break
            if k: ids.setdefault(k,[]).append((x,y))
        for k,P in ids.items():
            m=lab[l]==k; ys,xs=np.where(m); q=np.full(len(ys),1e9)
            for x,y in P: q=np.minimum(q,np.hypot(cx[ys,xs]-x,cy[ys,xs]-y))
            dl[ys,xs]=q
        w+=(gnd[l]&(dl>REACH)); pd[l]=dl
    return w,pd
FIXED=sys.argv[4] if len(sys.argv)>4 else None
if FIXED:
    new=[tuple(float(v) for v in l.split()[:2]) for l in open(FIXED) if l.strip() and not l.startswith('#')]
    bad=[p for p in new if block[int((p[1]-Y0)/ST),int((p[0]-X0)/ST)]]
    if bad: print('fixed ground vias that now stand on other copper:',bad)
for step in range(0 if FIXED else 60):
    w,pd=need()
    if w.sum()*ST*ST<1.5: break
    # candidate that serves the most far copper within 4 mm on layers where the candidate itself is ground
    best=(0,None); far={l:np.argwhere(gnd[l]&(pd[l]>REACH)) for l in gnd}; cand=np.argwhere(ok)[::7]
    sc=np.zeros(len(cand))
    for l in gnd:
        fa=far[l][::9]
        if len(fa)==0: continue
        cl=lab[l][cand[:,0],cand[:,1]]; fl=lab[l][fa[:,0],fa[:,1]]
        for k in np.unique(fl):
            ci=np.where(cl==k)[0]; fi=fa[fl==k]
            if len(ci)==0: continue
            for s in range(0,len(ci),2000):
                c=cand[ci[s:s+2000]]; d=np.hypot((c[:,None,0]-fi[None,:,0])*ST,(c[:,None,1]-fi[None,:,1])*ST); sc[ci[s:s+2000]]+=(np.clip(REACH-d,0,None)).sum(1)
    k=int(sc.argmax())
    if sc[k]<=3: break
    j,i=cand[k]; new.append((float(round(X0+(i+.5)*ST,2)),float(round(Y0+(j+.5)*ST,2)))); ok&=np.hypot(cx-new[-1][0],cy-new[-1][1])>1.2
n=b.FindNet('GND')
for x,y in new:
    v=pcbnew.PCB_VIA(b); v.SetPosition(pcbnew.VECTOR2I(int(x*MM),int(y*MM))); v.SetDrill(int(.3*MM)); v.SetWidth(int(.5*MM)); v.SetNet(n); v.SetLayerPair(F,B); b.Add(v)
pcbnew.ZONE_FILLER(b).Fill(b.Zones()); b.Save(sys.argv[2]); w,_=need(); print('ground vias added',len(new),new,'far copper left %.1f mm2'%(w.sum()*ST*ST))
