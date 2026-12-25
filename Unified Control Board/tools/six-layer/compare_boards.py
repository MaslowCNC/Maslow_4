# compare_boards.py a.kicad_pcb b.kicad_pcb [out.json] : the noise-related numbers of two boards, measured the same way (KiCad Python)
# Same-layer neighbours count on every layer. Neighbours on the next layer count only when no solid ground plane lies between.
import pcbnew,sys,re,math,json,collections
SENSE=re.compile(r'^S[ABC][12]$'); AMP=re.compile(r'^IS[ABC][12]$'); QUIET=re.compile(r'^(S[ABC][12]|IS[ABC][12])$')
NOISY=re.compile(r'^(G[HL][ABC][12](_G)?|PH[ABC][12]|BST[ABC]?[12]?|SW_NODE|IN[HL][ABC][12]|U9_SYNC|VAC_CONTROL|.* OUT[12]|USBD[+-]|CLKV|MOSIV|MISOV)$')
GATE=re.compile(r'^G[HL][ABC][12](_G)?$'); PWM=re.compile(r'^IN[HL][ABC][12]$')
TO=pcbnew.ToMM
def sdist(a,b,c,d):
    def pd(p,q,r):
        dx,dy=r[0]-q[0],r[1]-q[1]; L=dx*dx+dy*dy; t=0 if L==0 else max(0,min(1,((p[0]-q[0])*dx+(p[1]-q[1])*dy)/L)); return math.hypot(p[0]-q[0]-t*dx,p[1]-q[1]-t*dy)
    return min(pd(a,c,d),pd(b,c,d),pd(c,a,b),pd(d,a,b))
def load(fn):
    b=pcbnew.LoadBoard(fn); L=[b.GetLayerName(i) for i in b.GetEnabledLayers().CuStack()]; seg=[]; vias=[]
    for t in b.GetTracks():
        if t.GetClass()=='PCB_VIA': vias.append((t.GetNetname(),TO(t.GetX()),TO(t.GetY()),TO(t.GetWidth(pcbnew.F_Cu))/2))
        else: seg.append((t.GetNetname(),b.GetLayerName(t.GetLayer()),(TO(t.GetStart().x),TO(t.GetStart().y)),(TO(t.GetEnd().x),TO(t.GetEnd().y)),TO(t.GetWidth())/2))
    # a layer is a solid ground plane when GND fills it and no track runs on it
    tr=collections.Counter()
    for s in seg: tr[s[1]]+=math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1])
    ar=collections.Counter()
    for z in b.Zones():
        if z.GetIsRuleArea(): continue
        for i in z.GetLayerSet().CuStack(): ar[(b.GetLayerName(i),z.GetNetname())]+=z.GetFilledPolysList(i).Area()/1e12
    solid=[l for l in L if tr[l]==0 and ar[(l,'GND')]>0.5*max(ar.values())]
    return b,L,seg,vias,tr,ar,solid
def measure(fn):
    b,L,seg,vias,tr,ar,solid=load(fn); r=collections.OrderedDict()
    def ln(rx): return sum(math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1]) for s in seg if rx.match(s[0]))
    def nv(rx): return sum(1 for v in vias if rx.match(v[0]))
    r['layers']=len(L); r['solid ground planes']=len(solid)
    r['tracks through the power planes, mm']=round(sum(tr[l] for l in L[1:-1] if l not in solid and l!=('In2.Cu' if len(L)==6 else '')))
    r['all signal tracks, mm']=round(sum(math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1]) for s in seg if s[0] not in('GND','VCC','3V3','3V3A') ))
    for n,rx in (('shunt sense lines',SENSE),('amplifier inputs',AMP),('gate tracks',GATE),('PWM inputs',PWM)): r[n+', mm']=round(ln(rx),1); r[n+', vias']=nv(rx)
    each={n:round(sum(math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1]) for s in seg if s[0]==n),1) for n in sorted({s[0] for s in seg if QUIET.match(s[0]) or GATE.match(s[0])})}; r['each']=each
    # closeness of switching copper to the sensitive tracks
    near={}; run05=run10=0; worst=(9,'','')
    q=[s for s in seg if QUIET.match(s[0])]; nz=[s for s in seg if NOISY.match(s[0])]+[(v[0],l,(v[1],v[2]),(v[1],v[2]),v[3]) for v in vias if NOISY.match(v[0]) for l in L]
    def blocked(a,c):
        i,j=sorted((L.index(a),L.index(c))); return j-i>1 or a in solid or c in solid
    over=0
    for s in q:
        n=max(1,int(math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1])/.1)); 
        cand=[t for t in nz if t[1]==s[1] and sdist(s[2],s[3],t[2],t[3])<s[4]+t[4]+1.0]
        cadj=[t for t in nz if t[1]!=s[1] and not blocked(t[1],s[1]) and sdist(s[2],s[3],t[2],t[3])<s[4]+t[4]+.15]
        ll=math.hypot(s[2][0]-s[3][0],s[2][1]-s[3][1])/n
        for k in range(n):
            a=(s[2][0]+(s[3][0]-s[2][0])*k/n,s[2][1]+(s[3][1]-s[2][1])*k/n); c=(s[2][0]+(s[3][0]-s[2][0])*(k+1)/n,s[2][1]+(s[3][1]-s[2][1])*(k+1)/n)
            d=9
            for t in cand:
                e=sdist(a,c,t[2],t[3])-s[4]-t[4]
                if e<d: d=e; w=t[0]
            if d<worst[0]: worst=(round(d,3),s[0],w)
            run05+=ll*(d<.5); run10+=ll*(d<1.0)
            if cadj and min(sdist(a,c,t[2],t[3])-s[4]-t[4] for t in cadj)<.1: over+=ll
    r['sense tracks within 0.5 mm of a switching net, mm']=round(run05,1); r['sense tracks within 1 mm of a switching net, mm']=round(run10,1)
    r['closest pair']=worst; r['sense tracks straight over or under a switching net without a plane between, mm']=round(over,1)
    r['vias']=len(vias); r['ground vias']=sum(1 for v in vias if v[0]=='GND')
    r['ground copper on inner layers, cm2']=round(sum(a for (l,n),a in ar.items() if n=='GND' and l in L[1:-1])/100,1)
    return r
A,B=measure(sys.argv[1]),measure(sys.argv[2])
for k in A:
    if k!='each': print(f'{k:82s}{str(A[k]):>26s}{str(B[k]):>26s}')
print('per net, mm:',' '.join(f"{n} {A['each'].get(n,0)}>{B['each'].get(n,0)}" for n in B['each']))
if len(sys.argv)>3: json.dump([A,B],open(sys.argv[3],'w'),indent=1)
