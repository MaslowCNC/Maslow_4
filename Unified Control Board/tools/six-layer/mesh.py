# resistor mesh of one net's copper on all layers (KiCad Python); library
import pcbnew,sys,math,numpy as np,scipy.sparse as sp,scipy.sparse.linalg as spla
from scipy.sparse.csgraph import connected_components
TO,MM=pcbnew.ToMM,pcbnew.FromMM; RHO=1.72e-8
class Mesh:
    def __init__(s,path,ST,win,tin=15.2e-6,tout=35e-6,skip_layers=()):
        s.b=pcbnew.LoadBoard(path); s.ST=ST; s.X0,s.Y0,s.X1,s.Y1=win; s.nx=int(round((s.X1-s.X0)/ST)); s.ny=int(round((s.Y1-s.Y0)/ST))
        n4=s.b.GetCopperLayerCount()==4
        s.Z={'F.Cu':0,'In1.Cu':.2,'In2.Cu':1.4,'B.Cu':1.6} if n4 else {'F.Cu':0,'In1.Cu':.12,'In2.Cu':.69,'In3.Cu':.81,'In4.Cu':1.38,'B.Cu':1.5}
        s.LY=[l for l in s.Z if l not in skip_layers]; s.tin=tin; s.tout=tout
    def fill(s,m,ps):
        ST,X0,Y0,nx,ny=s.ST,s.X0,s.Y0,s.nx,s.ny
        for k in range(ps.OutlineCount()):
            xa=[];ya=[];xb=[];yb=[]
            for r in [ps.Outline(k)]+[ps.Hole(k,h) for h in range(ps.HoleCount(k))]:
                p=np.array([(TO(q.x),TO(q.y)) for q in r.CPoints()]); q=np.roll(p,-1,axis=0); xa.append(p[:,0]);ya.append(p[:,1]);xb.append(q[:,0]);yb.append(q[:,1])
            xa,ya,xb,yb=map(np.concatenate,(xa,ya,xb,yb))
            for j in range(max(0,int(math.ceil((ya.min()-Y0)/ST-.5))),min(ny-1,int(math.floor((ya.max()-Y0)/ST-.5)))+1):
                y=Y0+(j+.5)*ST; e=((ya<=y)&(y<yb))|((yb<=y)&(y<ya))
                if not e.any(): continue
                xs=np.sort(xa[e]+(y-ya[e])*(xb[e]-xa[e])/(yb[e]-ya[e]))
                for u,v in zip(xs[0::2],xs[1::2]):
                    i0=max(0,int(math.ceil((u-X0)/ST-.5)));i1=min(nx-1,int(math.floor((v-X0)/ST-.5)))
                    if i0<=i1: m[j,i0:i1+1]=True
    def shp(s,it,L): ps=pcbnew.SHAPE_POLY_SET(); it.TransformShapeToPolygon(ps,L,0,MM(.005),pcbnew.ERROR_OUTSIDE); return ps
    def build(s,nm):
        b=s.b; s.nm=nm; s.idx={}; off=0; s.mask={}
        for l in s.LY:
            L=b.GetLayerID(l); m=np.zeros((s.ny,s.nx),bool)
            for z in b.Zones():
                if not z.GetIsRuleArea() and z.GetNetname()==nm and z.IsOnLayer(L): s.fill(m,z.GetFilledPolysList(L))
            for t in b.GetTracks():
                if t.GetNetname()==nm and (t.GetClass()=='PCB_VIA' or t.GetLayer()==L): s.fill(m,s.shp(t,L))
            for f in b.GetFootprints():
                for p in f.Pads():
                    if p.GetNetname()==nm and p.IsOnLayer(L): s.fill(m,s.shp(p,L))
            a=-np.ones((s.ny,s.nx),np.int64); c=int(m.sum()); a[m]=np.arange(off,off+c); s.idx[l]=a; off+=c; s.mask[l]=m
        R=[];C=[];V=[]
        for l in s.LY:
            a=s.idx[l]; g=(s.tout if l in('F.Cu','B.Cu') else s.tin)/RHO
            for da,db in ((a[:,:-1],a[:,1:]),(a[:-1],a[1:])):
                ok=(da>=0)&(db>=0);u,v=da[ok],db[ok];o=np.full(len(u),g); R+=[u,v,u,v];C+=[v,u,u,v];V+=[-o,-o,o,o]
        s.vias=[]
        def barrel(x,y,d,tag):
            j,i=int((y-s.Y0)/s.ST),int((x-s.X0)/s.ST)
            if not(0<=j<s.ny and 0<=i<s.nx): return
            h=[(l,s.Z[l],s.idx[l][j,i]) for l in s.LY if s.idx[l][j,i]>=0]
            for (la,za,na),(lb,zb,nb) in zip(h,h[1:]):
                g=math.pi*d*1e-3*25e-6/(RHO*(zb-za)*1e-3); R.append(np.array([na,nb,na,nb]));C.append(np.array([nb,na,na,nb]));V.append(np.array([-g,-g,g,g])); s.vias.append((tag,round(x,2),round(y,2),la,lb,na,nb,g))
        for t in b.GetTracks():
            if t.GetClass()=='PCB_VIA' and t.GetNetname()==nm: barrel(TO(t.GetX()),TO(t.GetY()),TO(t.GetDrillValue()),'via')
        for f in b.GetFootprints():
            for p in f.Pads():
                if p.GetNetname()==nm and p.GetAttribute()==pcbnew.PAD_ATTRIB_PTH:
                    r=TO(p.GetDrillSizeX())/2+.15
                    for k in range(8): barrel(TO(p.GetX())+r*math.cos(k*math.pi/4),TO(p.GetY())+r*math.sin(k*math.pi/4),TO(p.GetDrillSizeX())/8,f.GetReference()+'.'+p.GetNumber())
        R,C,V=map(np.concatenate,(R,C,V)); s.n=off; s.G=sp.csr_matrix((V,(R,C)),shape=(off,off)); s.lab=connected_components(s.G,directed=False)[1]; return s
    def pad(s,ref,num,layers=None):
        o=[]
        for p in s.b.FindFootprintByReference(ref).Pads():
            if p.GetNumber()==num and p.GetNetname()==s.nm:
                for l in s.LY:
                    if layers and l not in layers: continue
                    if p.IsOnLayer(s.b.GetLayerID(l)):
                        m=np.zeros((s.ny,s.nx),bool); s.fill(m,s.shp(p,s.b.GetLayerID(l))); q=s.idx[l][m]; o+=list(q[q>=0])
        return np.unique(o)
    def solve(s,injs,ref):
        # injs: list of {name:(nodes,amps)}; ref nodes held at 0 through a strong tie; returns voltages (n x k)
        c=np.bincount(s.lab[ref]).argmax(); keep=np.where(s.lab==c)[0]; pos=-np.ones(s.n,np.int64); pos[keep]=np.arange(len(keep))
        r=pos[ref]; r=r[r>=0]; E=sp.coo_matrix((np.full(len(r),1e5),(r,r)),shape=(len(keep),)*2).tocsr()
        lu=spla.splu((s.G[keep][:,keep]+E).tocsc()); out=[]
        for inj in injs:
            I=np.zeros(len(keep))
            for nodes,amps in inj:
                q=pos[nodes]; q=q[q>=0]; np.add.at(I,q,amps/len(q))
            v=np.full(s.n,np.nan); v[keep]=lu.solve(I); out.append(v)
        return out
