# heat.py board.kicad_pcb PHASE_RMS_A SUPPLY_A : how warm the copper gets (KiCad Python, needs mesh.py)
# Copper losses only (no transistors, no chips), still air: phases at PHASE_RMS_A, 36 V feed and return at SUPPLY_A.
# 8 A peak in both motors = 5.657 A rms, with 12 A from the supply.
import sys; sys.path.insert(0,'.')
from mesh import *
path,Irms,Idc=sys.argv[1],float(sys.argv[2]),float(sys.argv[3]); scale=float(sys.argv[4]) if len(sys.argv)>4 else 1.0
win=(-52,-46,52,78); ST=0.25; TS=0.5; K=2
m0=Mesh(path,ST,win)
lay=m0.LY; Pd={l:np.zeros((m0.ny,m0.nx)) for l in lay}
def loss(m,v,l):
    a=m.idx[l]; g=(m.tout if l in('F.Cu','B.Cu') else m.tin)/RHO; P=np.zeros(a.shape)
    ok=(a[:,:-1]>=0)&(a[:,1:]>=0); d=np.zeros(ok.shape); d[ok]=(v[a[:,:-1][ok]]-v[a[:,1:][ok]])**2*g; d=np.nan_to_num(d); P[:,:-1]+=d/2; P[:,1:]+=d/2
    ok=(a[:-1]>=0)&(a[1:]>=0); d=np.zeros(ok.shape); d[ok]=(v[a[:-1][ok]]-v[a[1:][ok]])**2*g; d=np.nan_to_num(d); P[:-1]+=d/2; P[1:]+=d/2
    return P
cu={l:np.zeros((m0.ny,m0.nx),bool) for l in lay}; tot={}
nets=set(z.GetNetname() for z in m0.b.Zones() if not z.GetIsRuleArea())|set(t.GetNetname() for t in m0.b.GetTracks())
# copper coverage of everything
for l in lay:
    L=m0.b.GetLayerID(l)
    for z in m0.b.Zones():
        if not z.GetIsRuleArea() and z.IsOnLayer(L): m0.fill(cu[l],z.GetFilledPolysList(L))
    for t in m0.b.GetTracks():
        if t.GetClass()=='PCB_VIA' or t.GetLayer()==L: m0.fill(cu[l],m0.shp(t,L))
    for f in m0.b.GetFootprints():
        for p in f.Pads():
            if p.IsOnLayer(L): m0.fill(cu[l],m0.shp(p,L))
vv=[]
for nm,con,fet,hs in (('PHA1','CN9.1','Q11','Q10'),('PHB1','CN9.2','Q13','Q12'),('PHC1','CN9.3','Q15','Q14'),('PHA2','CN11.1','Q21','Q20'),('PHB2','CN11.2','Q23','Q22'),('PHC2','CN11.3','Q25','Q24')):
    m=m0.build(nm); v=m.solve([[(m.pad(*con.split('.')),Irms)]],m.pad(fet,'5'))[0]; s=0
    for l in lay: q=loss(m,v,l); Pd[l]+=q; s+=q.sum()
    for tag,x,y,la,lb,na,nb,g in m.vias:
        if not np.isnan(v[na]): q=(v[na]-v[nb])**2*g; Pd[la][int((y-m.Y0)/ST),int((x-m.X0)/ST)]+=q; s+=q
    tot[nm]=s; vv+=[(t[1],t[2],t[3],t[4]) for t in m.vias]
m=m0.build('VCC'); v=m.solve([[(m.pad(q,'5'),-Idc/6) for q in ('Q10','Q12','Q14','Q20','Q22','Q24')]],m.pad('Q1','2'))[0]; s=0
for l in lay: q=loss(m,v,l); Pd[l]+=q; s+=q.sum()
tot['VCC']=s; vv+=[(t[1],t[2],t[3],t[4]) for t in m.vias]
m=m0.build('GND'); v=m.solve([[(m.pad(q,'2'),Idc/6) for q in ('R113','R114','R115','R143','R144','R145')]],m.pad('U1','2'))[0]; s=0
for l in lay: q=loss(m,v,l); Pd[l]+=q; s+=q.sum()
tot['GND']=s; vv+=[(t[1],t[2],t[3],t[4]) for t in m.vias]
print('copper loss W:',{k:round(float(x),2) for k,x in tot.items()},'sum %.2f'%sum(tot.values()))
ny,nx=m0.ny//K,m0.nx//K
dn=lambda a: a[:ny*K,:nx*K].reshape(ny,K,nx,K)
E=np.zeros((m0.ny,m0.nx),bool); ps=pcbnew.SHAPE_POLY_SET(); m0.b.GetBoardPolygonOutlines(ps,False); m0.fill(E,ps); board=dn(E).mean((1,3))>.5
kc=390.; kf=.35; kfr=.8; Z=m0.Z; N=ny*nx; nl=len(lay); idx=np.arange(N*nl).reshape(nl,ny,nx); R=[];C=[];V=[]; rhs=np.zeros(N*nl)
def lk(a,b,g):
    a=a.ravel();b=b.ravel();g=g.ravel();k=g>0;a=a[k];b=b[k];g=g[k]; R.extend([a,b,a,b]);C.extend([b,a,a,b]);V.extend([-g,-g,g,g])
A=(TS*1e-3)**2
for i,l in enumerate(lay):
    t=35e-6 if l in('F.Cu','B.Cu') else 15.2e-6; cov=dn(cu[l]).mean((1,3))
    # sheet conductance: links need copper on both cells (min coverage) plus FR4 share
    gx=np.minimum(cov[:,:-1],cov[:,1:])*kc*t+kfr*1.6e-3/nl; gx*=board[:,:-1]&board[:,1:]; lk(idx[i][:,:-1],idx[i][:,1:],gx)
    gy=np.minimum(cov[:-1],cov[1:])*kc*t+kfr*1.6e-3/nl; gy*=board[:-1]&board[1:]; lk(idx[i][:-1],idx[i][1:],gy)
    if i+1<nl: d=(Z[lay[i+1]]-Z[l])*1e-3; lk(idx[i],idx[i+1],np.where(board,kf*A/d,0))
    rhs[idx[i]]+=dn(Pd[l]).sum((1,3))
for x,y,la,lb in vv:
    j,i=int((y+46)/TS),int((x+52)/TS); 
    if 0<=j<ny and 0<=i<nx and board[j,i]: d=(Z[lb]-Z[la])*1e-3; g=np.array([kc*0.0236e-6/d]); lk(idx[lay.index(la)][j,i:i+1],idx[lay.index(lb)][j,i:i+1],g)
h=10.; diag=np.zeros(N*nl); diag[idx[0][board]]+=h*A; diag[idx[-1][board]]+=h*A; diag[np.concatenate([idx[i][~board] for i in range(nl)])]+=1
R,C,V=map(np.concatenate,(R,C,V)); G=sp.csr_matrix((V,(R,C)),shape=(N*nl,)*2)+sp.diags(diag); T=spla.spsolve(G.tocsc(),rhs).reshape(nl,ny,nx)
for i,l in enumerate(lay):
    j=T[i].argmax(); y,x=divmod(j,nx); print(f'  {l:7s} hottest +{T[i].max():.1f} K at ({-52+(x+.5)*TS:.1f},{-46+(y+.5)*TS:.1f})')
print('  board mean +%.1f K'%T[0][board].mean())
