# prob6.py x2.json regions.json problem.txt : nets, classes, targets and keep-outs for route6
import json,sys,math,re
o=json.load(open(sys.argv[1])); reg=json.load(open(sys.argv[2])); LAY={'F.Cu':0,'In2.Cu':1,'B.Cu':2}
out=[]; w=out.append
X0,Y0,NX,NY=-51.6,-45.6,1032,1240
w(f'GRID {X0} {Y0} {NX} {NY}')
CL=[('A',.15,.15),('G',.25,.15),('K',.25,.21),('C',.50,.21),('D',1.0,.21),('H',.50,.15),('T',.20,.15),('U',.20,.21),('N',.30,.21)]; CI={c[0]:i for i,c in enumerate(CL)}
for c in CL: w(f'CLASS {c[1]} {c[2]}')
# cost groups: base cost on F, L3, B, via cost, bend cost
CG={'sig':(1.05,1.0,1.05,22,1.0),'S':(2.4,99,1.5,60,1.5),'IS':(3.0,99,99,999,1.5),'gate':(2.2,2.0,2.2,18,1.6),'pwm':(1.3,1.0,1.3,20,1.0),'drop':(3.0,99,3.0,30,1.0),'pow':(1.0,1.0,1.0,18,1.5),'an':(1.1,1.0,1.1,24,1.0)}; GI={g:i for i,g in enumerate(CG)}
for g in CG.values(): w('COSTG '+' '.join(map(str,g)))
GALL=(1<<len(CG))-1
nets=['']+['GND']+sorted({p['net'] for p in o['pads'] if p['net'] and p['net']!='GND'}); NI={n:i for i,n in enumerate(nets)}
MOTOR=lambda n: n.startswith('PH') or 'OUT' in n
def nclr(n): return .2 if MOTOR(n) or n in('VCC','VSUP','USB5V') else .15
pt=lambda P:' '.join(f'{x:.4f} {y:.4f}' for x,y in P)
def obs(mask,net,r,clr,kind,P): w(f'OBS {mask} {net} {r} {clr} {kind} {len(P)} {pt(P)}')
for po in o['edge']:
    for ring in po: w(f'EDGE {len(ring)} {pt(ring)}')
items=[]   # connectable copper: net, layers mask, shape, r, kind, ref
def lm(ls): return sum(1<<LAY[l] for l in ls if l in LAY)
for p in o['pads']:
    dr=max(p['drill']); n=p['net']; k=NI.get(n,-1) if n else -1
    if n.startswith('unconnected'): k=NI[n]
    for l,ps in p['poly'].items():
        if l in LAY and not p['npth']:
            for q in ps: obs(1<<LAY[l],k if k>0 else -1,0,nclr(n),0,q[0])
    if dr>0:
        if p['npth']: obs(7,-1,dr/2,.5,1,[(p['x'],p['y'])]) if p['drill'][0]==p['drill'][1] or not p['poly'] else [obs(7,-1,.01,.5,1,q[0]) for q in list(p['poly'].values())[0][:1]]
        w(f"HOLE {p['x']} {p['y']} {dr/2}")
    if n and not p['npth']:
        for l in ('F.Cu','In2.Cu','B.Cu'):
            if l in p['poly']:
                for q in p['poly'][l]: items.append({'net':n,'m':1<<LAY[l],'P':q[0],'r':0,'k':'pad','ref':p['ref']+'.'+p['n'],'id':(p['ref'],p['k']),'th':dr>0,'c':(p['x'],p['y'])})
for n,l,wd,x0,y0,x1,y1 in o['tracks']:
    obs(1<<LAY[l],NI[n],wd/2,nclr(n),0,[(x0,y0),(x1,y1)]); items.append({'net':n,'m':1<<LAY[l],'P':[(x0,y0),(x1,y1)],'r':wd/2,'k':'track'})
for n,x,y,d,h in o['vias']:
    obs(7,NI[n],d/2,nclr(n),0,[(x,y)]); w(f'HOLE {x} {y} {h/2}'); items.append({'net':n,'m':7,'P':[(x,y)],'r':d/2,'k':'via','c':(x,y)})
for z in o['zones']:
    if z['rule']:
        m=lm(z['layers'])
        for q in z['poly']: obs(m,-1,0,0,(2 if z['notrack'] else 0)|(4 if z['novia'] else 0),q[0])
        continue
    m=lm(z['layers'])
    if z['net']=='GND' or not m or not z['prio'] or z['name'].endswith('L4'): continue
    for q in z['poly']: obs(m,NI[z['net']],0,.2,0,q[0]); items.append({'net':z['net'],'m':m,'P':q[0],'r':0,'k':'pour','run':z['name'].endswith(' run')})
# ---- keep-outs of this board
def rect(x0,y0,x1,y1): return [(x0,y0),(x1,y0),(x1,y1),(x0,y1)]
for s in (1,-1): 
    H=[(s*12.525*math.cos(math.radians(30+d)),-12.525*math.sin(math.radians(30+d))) for d in range(-16,17,4)]
    for a,b in zip(H,H[1:]): obs(1,-1,3.15,0,2,[a,b])                       # top: heads of the two M3 screws
def cost(mask,groups,fac,P,rad=0): w(f'COST {mask} {sum(1<<GI[g] for g in groups) if groups else GALL} {fac} {rad} {len(P)} {pt(P)}')
for R in (18,27):                                                             # bottom: the housing's contact circles
    for a in range(0,360,6):
        A=[(R*math.cos(math.radians(a+t)),R*math.sin(math.radians(a+t))) for t in (0,6)]; cost(4,None,1.6,A,.7)
exec(open('rules6.py').read())
# L3 under the power stage: ground, except lanes for the gate tracks in the gaps between the rows of transistors
cost(2,[g for g in CG if g!='gate'],99,rect(-25.5,25.6,-4.9,50.4))
for y in (27.7,31.9,36.1,40.0,44.2,48.4): cost(2,['gate'],99,rect(-25.5,y-1.1,-4.9,y+1.1))
# no signal via beside an input of the chip's amplifiers (its pads and the filter capacitors)
for p in o['pads']:
    if re.match(r'^IS[ABC][12]$',p['net']) and p['ref'] in ('U20','C126','C127','C128'):
        for l,ps in p['poly'].items():
            if l in LAY:
                for q in ps: obs(7,-1,.3,0,4,q[0])
# ---- connected pieces
def segd(p,a,b):
    dx,dy=b[0]-a[0],b[1]-a[1]; L=dx*dx+dy*dy; t=0 if L==0 else max(0,min(1,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/L)); return math.hypot(p[0]-a[0]-t*dx,p[1]-a[1]-t*dy)
def ins(p,pol):
    c=False; j=len(pol)-1
    for i in range(len(pol)):
        if (pol[i][1]>p[1])!=(pol[j][1]>p[1]) and p[0]<(pol[j][0]-pol[i][0])*(p[1]-pol[i][1])/(pol[j][1]-pol[i][1])+pol[i][0]: c=not c
        j=i
    return c
def has(it,p):
    P=it['P']
    if len(P)==1: return math.hypot(p[0]-P[0][0],p[1]-P[0][1])<=it['r']+1e-6
    if len(P)==2: return segd(p,P[0],P[1])<=it['r']+1e-6
    return ins(p,P)
def touch(a,b):
    if not a['m']&b['m']: return False
    pa=[a['c']] if 'c' in a else []; pb=[b['c']] if 'c' in b else []
    if len(a['P'])<=2: pa+=a['P']
    if len(b['P'])<=2: pb+=b['P']
    if a['k']=='pad' and b['k']=='pour': pa+=a['P']
    if b['k']=='pad' and a['k']=='pour': pb+=b['P']
    return any(has(b,p) for p in pa) or any(has(a,p) for p in pb)
comps={}
for n in nets[1:]:
    I=[i for i in items if i['net']==n]; par=list(range(len(I)))
    def fd(i):
        while par[i]!=i: par[i]=par[par[i]]; i=par[i]
        return i
    for a in range(len(I)):
        for b in range(a):
            if (I[a].get('id') and I[a].get('id')==I[b].get('id')) or touch(I[a],I[b]): par[fd(a)]=fd(b)
    g={}
    for i in range(len(I)): g.setdefault(fd(i),[]).append(I[i])
    comps[n]=list(g.values())
REGN={'GND':0,'VCC':1,'3V3':2,'3V3A':3}
def region(i,add,grow,P): w(f'REG {i} {add} {grow} {len(P)} {pt(P)}')
B=rect(-51,-45,51,78)
region(0,1,0,B); region(1,1,.4,reg['VCC'][0]); region(2,1,0,B); region(2,0,.7,reg['VCC'][0]); region(2,0,.6,reg['3V3A'][0]); region(3,1,.4,reg['3V3A'][0])
def inreg(n,p):
    if n=='GND': return True
    if n=='VCC': return ins(p,reg['VCC'][0]) and min(segd(p,a,b) for a,b in zip(reg['VCC'][0],reg['VCC'][0][1:]+reg['VCC'][0][:1]))>.35
    if n=='3V3A': return ins(p,reg['3V3A'][0]) and min(segd(p,a,b) for a,b in zip(reg['3V3A'][0],reg['3V3A'][0][1:]+reg['3V3A'][0][:1]))>.35
    return not ins(p,reg['VCC'][0]) and not ins(p,reg['3V3A'][0]) and min(segd(p,a,b) for q in ('VCC','3V3A') for a,b in zip(reg[q][0],reg[q][0][1:]+reg[q][0][:1]))>.6
names=[]
def emit(name,net,cls,grp,qn,plane,comp):
    names.append((name,net)); w(f"RT {name.replace(' ','_')} {NI[net]} {CI[cls]} {GI[grp]} {qn} {int(plane)} {REGN.get(net,-1)}")
    if cls in NECK: w(f"NECK {CI[NECK[cls][0]]} {NECK[cls][1]}")
    for c in comp:
        w('COMP')
        for it in c: w(f"SHAPE {it['m']} {it['r']} {len(it['P'])} {pt(it['P'])}")
nr=0
for n in nets[1:]:
    if n.startswith('unconnected'): continue
    cs=comps[n]
    if n in REGN:
        done=lambda c: any((i['k']=='via' and inreg(n,i['c'])) or (i.get('th') and inreg(n,i['c'])) for i in c)
        rest=[c for c in cs if not done(c)]; used=set()
        lab=lambda c: sorted({i['ref'] for i in c if 'ref' in i})
        def take(refs):
            r=[]
            for q in refs:
                for k,c in enumerate(cs):
                    if q in lab(c) and k not in used: used.add(k); r.append(c); break
            return r
        for L in LINKS.get(n,[]):
            c=take(L['pads'])
            if len(c)==1 and done(c[0]): continue
            if c: emit(n+':'+'+'.join(L['pads']),n,L.get('cls','G'),L.get('grp','drop'),0 if n!='3V3A' else 1,L.get('drop',True),c)
        for k,c in enumerate(cs):
            if k in used or done(c): continue
            if not any('ref' in i for i in c): continue
            if n=='GND' and set(lab(c))&{'C74.2','C75.2','C10.2','C112.2','C113.2','C114.2','C132.2','C133.2','C134.2'}: continue
            emit(n+':'+','.join(lab(c)[:2]),n,'K' if n=='VCC' else 'G','drop',0,True,[c])
        continue
    if len(cs)<2: continue
    cls,grp,qn=RULE(n)
    if n in SENSE:                       # Kelvin: start at the inner end of the shunt's pad, not somewhere on the pour
        r,flt=SENSE[n]; sh=[i for c in cs for i in c if i.get('ref')==r+'.1'][0]; xs=[p[0] for p in sh['P']]; ys=[p[1] for p in sh['P']]
        a={'m':sh['m'],'r':0,'P':rect(min(xs)+.02,min(ys)+.3,min(xs)+.22,max(ys)-.3)}; b=[c for c in cs if any(i.get('ref')==flt+'.1' for i in c)][0]
        emit(n,n,cls,grp,qn,False,[[a],b]); continue
    if n in KELVIN:                      # phase return of the gate driver: ends at the high-side transistor, not somewhere on the phase run
        q=KELVIN[n]; c0=[c for c in cs if any(i.get('ref','').startswith(q+'.') for i in c)][0]; cs=[c for c in cs if c is not c0]
        a=[i for i in c0 if i.get('ref') in (q+'.1',q+'.2',q+'.3')]+[i for i in c0 if i['k']=='pour' and not i['run']]; cs=[c for c in cs if any('ref' in i for i in c)]+[a]
    cs.sort(key=lambda c:(not any(i.get('ref','').startswith('U') for i in c),-len(c)))
    emit(n,n,cls,grp,qn,False,cs)
NOISYCU=re.compile(r'^(PH[ABC][12]|SW_NODE|BST.*|.* OUT[12]|GH.*|GL.*)$')
for i in items:                          # fixed copper that switches: sensitive tracks keep away from it
    if NOISYCU.match(i['net']) and i['k'] in ('pour','track','via'):
        for l in range(3):
            if i['m']>>l&1: HALOS.append((l,2,round(i['r']+.8,3),i['P']))
for l,qn,r,P in HALOS: w(f'HALO {l} {qn} {r} {len(P)} {pt(P)}')
open(sys.argv[3],'w').write('\n'.join(out)+'\n'); json.dump({'nets':nets,'names':names,'cls':CL},open(sys.argv[3]+'.json','w')); print(len(names),'routables',len(out),'lines')
