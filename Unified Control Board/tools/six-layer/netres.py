# netres.py board.kicad_pcb STEP net:padA:padB ... : DC resistance of a net's copper between two pads (all layers, vias; KiCad Python)
import pcbnew,sys,math,numpy as np,scipy.sparse as sp,scipy.sparse.linalg as spla
from scipy.sparse.csgraph import connected_components
TO,MM=pcbnew.ToMM,pcbnew.FromMM; b=pcbnew.LoadBoard(sys.argv[1]); ST=float(sys.argv[2]); X0,Y0,X1,Y1=-52,-46,52,78; nx=int((X1-X0)/ST); ny=int((Y1-Y0)/ST); RHO=1.72e-8
n4=b.GetCopperLayerCount()==4; Z={'F.Cu':0,'In1.Cu':.2,'In2.Cu':1.4,'B.Cu':1.6} if n4 else {'F.Cu':0,'In1.Cu':.1,'In2.Cu':.68,'In3.Cu':.8,'In4.Cu':1.38,'B.Cu':1.5}; LY=list(Z)
def fill(m,ps):
    for k in range(ps.OutlineCount()):
        xa=[];ya=[];xb=[];yb=[]
        for r in [ps.Outline(k)]+[ps.Hole(k,h) for h in range(ps.HoleCount(k))]:
            p=np.array([(TO(q.x),TO(q.y)) for q in r.CPoints()]); q=np.roll(p,-1,axis=0); xa.append(p[:,0]);ya.append(p[:,1]);xb.append(q[:,0]);yb.append(q[:,1])
        xa,ya,xb,yb=map(np.concatenate,(xa,ya,xb,yb))
        for j in range(max(0,int(math.ceil((ya.min()-Y0)/ST-.5))),min(ny-1,int(math.floor((ya.max()-Y0)/ST-.5)))+1):
            y=Y0+(j+.5)*ST; s=((ya<=y)&(y<yb))|((yb<=y)&(y<ya))
            if not s.any(): continue
            xs=np.sort(xa[s]+(y-ya[s])*(xb[s]-xa[s])/(yb[s]-ya[s]))
            for u,v in zip(xs[0::2],xs[1::2]):
                i0=max(0,int(math.ceil((u-X0)/ST-.5)));i1=min(nx-1,int(math.floor((v-X0)/ST-.5)))
                if i0<=i1: m[j,i0:i1+1]=True
def shp(it,L): ps=pcbnew.SHAPE_POLY_SET(); it.TransformShapeToPolygon(ps,L,0,MM(.005),pcbnew.ERROR_OUTSIDE); return ps
cache={}
def net(nm):
    if nm in cache: return cache[nm]
    idx={};off=0
    for l in LY:
        L=b.GetLayerID(l); m=np.zeros((ny,nx),bool)
        for z in b.Zones():
            if not z.GetIsRuleArea() and z.GetNetname()==nm and z.IsOnLayer(L): fill(m,z.GetFilledPolysList(L))
        for t in b.GetTracks():
            if t.GetNetname()==nm and (t.GetClass()=='PCB_VIA' or t.GetLayer()==L): fill(m,shp(t,L))
        for f in b.GetFootprints():
            for p in f.Pads():
                if p.GetNetname()==nm and p.IsOnLayer(L): fill(m,shp(p,L))
        a=-np.ones((ny,nx),np.int64); c=int(m.sum()); a[m]=np.arange(off,off+c); idx[l]=a; off+=c
    R=[];C=[];V=[]
    def lk(u,v,g): R.extend([u,v,u,v]);C.extend([v,u,u,v]);V.extend([-g,-g,g,g])
    for l in LY:
        a=idx[l]; g=(35e-6 if l in('F.Cu','B.Cu') else 17.5e-6)/RHO
        for da,db in ((a[:,:-1],a[:,1:]),(a[:-1],a[1:])):
            ok=(da>=0)&(db>=0);u,v=da[ok],db[ok];o=np.full(len(u),g);R+=[*u,*v,*u,*v];C+=[*v,*u,*u,*v];V+=[*-o,*-o,*o,*o]
    def barrel(x,y,d):
        j,i=int((y-Y0)/ST),int((x-X0)/ST); h=[(Z[l],idx[l][j,i]) for l in LY if idx[l][j,i]>=0]
        for (za,na),(zb,nb) in zip(h,h[1:]): lk(na,nb,math.pi*d*1e-3*25e-6/(RHO*(zb-za)*1e-3))
    for t in b.GetTracks():
        if t.GetClass()=='PCB_VIA' and t.GetNetname()==nm: barrel(TO(t.GetX()),TO(t.GetY()),TO(t.GetDrillValue()))
    for f in b.GetFootprints():
        for p in f.Pads():
            if p.GetNetname()==nm and p.GetAttribute()==pcbnew.PAD_ATTRIB_PTH:
                r=TO(p.GetDrillSizeX())/2+.15
                for k in range(8): barrel(TO(p.GetX())+r*math.cos(k*math.pi/4),TO(p.GetY())+r*math.sin(k*math.pi/4),TO(p.GetDrillSizeX())/8)
    G=sp.csr_matrix((V,(R,C)),shape=(off,off)); cache[nm]=(idx,G,connected_components(G,directed=False)[1]); return cache[nm]
def nodes(idx,ref,num):
    o=[]
    for p in b.FindFootprintByReference(ref).Pads():
        if p.GetNumber()==num:
            for l in LY:
                if p.IsOnLayer(b.GetLayerID(l)): m=np.zeros((ny,nx),bool); fill(m,shp(p,b.GetLayerID(l))); q=idx[l][m]; o+=list(q[q>=0])
    return np.unique(o)
for a in sys.argv[3:]:
    nm,pa,pb=a.split(':'); idx,G,lab=net(nm); A=nodes(idx,*pa.split('.')); B=nodes(idx,*pb.split('.')); c=np.bincount(lab[A]).argmax(); keep=np.where(lab==c)[0]; pos=-np.ones(G.shape[0],np.int64); pos[keep]=np.arange(len(keep))
    A=pos[A];A=A[A>=0];B=pos[B];B=B[B>=0]
    if not len(B): print(a,'NOT CONNECTED'); continue
    n=len(keep); E=sp.coo_matrix((np.full(len(A)+len(B),1e4),(np.r_[A,B],np.r_[A,B])),shape=(n,n)).tocsr(); I=np.zeros(n); I[A]=1e4
    v=spla.spsolve((G[keep][:,keep]+E).tocsc(),I); cur=1e4*(1-v[A]).sum(); print(f'{a:34s} {1000/cur:7.2f} mOhm')
