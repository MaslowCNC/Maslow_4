# captable.py old.json new.json plan.json : the capacitor review as a markdown table (distances: edge of the capacitor's pad to the edge of the pin it serves, seen from above)
import json,sys,math
sys.path.insert(0,'plan')
from serve import SERVE
o,n=[json.load(open(f)) for f in sys.argv[1:3]]; m={k for k in json.load(open(sys.argv[3])) if k[0]!='_'}
NEW={'C54':('U7','8',None,'SD card chip supply'),'C56':('U8','2','1','ESP32 supply, 22 uF')}
OLDJOB={'C54':'ESP32 supply (2nd)','C56':'3.3 V at the belt drivers, left'}
def ix(d): 
    q={}
    for p in d['pads']: q.setdefault((p['ref'],p['n']),[]).append(p)
    return q
P=ix(o),ix(n); FP=[{f['ref']:f for f in d['fps']} for d in (o,n)]
def ring(p): return [r[0] for q in p['poly'].values() for r in q][:1][0]
def psd(x,y,a,b):
    L=(b[0]-a[0])**2+(b[1]-a[1])**2; t=0 if L==0 else max(0,min(1,((x-a[0])*(b[0]-a[0])+(y-a[1])*(b[1]-a[1]))/L)); return math.hypot(x-a[0]-t*(b[0]-a[0]),y-a[1]-t*(b[1]-a[1]))
def inside(x,y,r):
    c=False
    for a,b in zip(r,r[1:]+r[:1]):
        if (a[1]>y)!=(b[1]>y) and x<(b[0]-a[0])*(y-a[1])/(b[1]-a[1])+a[0]: c=not c
    return c
def pd(a,b):
    if any(inside(*v,b) for v in a) or any(inside(*v,a) for v in b): return 0
    return min(min(psd(*v,p,q) for v in a for p,q in zip(b,b[1:]+b[:1])),min(psd(*v,p,q) for v in b for p,q in zip(a,a[1:]+a[:1])))
def gap(k,c,ref,pin):
    B=P[k][(ref,pin)]; net=B[0]['net']; A=[p for (r,_),l in P[k].items() if r==c for p in l if p['net']==net]
    best=min(((round(pd(ring(a),ring(b)),2),a,b) for a in A for b in B),key=lambda t:t[0]); a,b=best[1:]
    return best[0], not b['th'] and not a['th'] and not(set(a['poly'])&set(b['poly']))
WHY={'C5':'sits on the bulk capacitor it relieves','C10':'at the narrow neck, where the 36 V path is longest; the room nearer to the transistors is taken by a motor phase','C16':'right at the surge diode','C18':'right at the switch','C22':'right at the chip','C23':'right at the coil','C27':'at the input, behind the switch; the 36 V layer does the rest','C31':'right at the chip','C33':'right at the coil','C36':'right at the button','C39':'tall can beside the two drivers it feeds, reaches them over the 36 V layer','C60':'tall can, as C39','C72':'sets the slow start, place not critical','C73':'as C72','C74':'tall can; nearer to the transistors is inside the ring that must stay free','C75':'as C74','C140':'right at the pin','C150':'feeds a transistor base slowly, not critical','C151':'at the 12 V source; the drivers have their own (C104, C124)','C152':'as C151','C160':'right at the chip','C161':'right at the chip','C162':'right at the chip','C163':'right at the chip','C165':'right at the chip','C166':'right at the connector'}
for c in ('C109','C110','C111','C129','C130','C131'): WHY[c]='0.85 mm from the transistor, as close as the parts allow'
for c in ('C112','C113','C114','C132','C133','C134'): WHY[c]='between two half bridges, as close as the parts allow'
u=lambda s:s.replace('uF','µF')
rows=[]; key=lambda r:int(r[1:])
for c in sorted((r for r in FP[1] if r[0]=='C' and r[1:].isdigit()),key=key):
    ref,pin,_,job=SERVE[c]; rn=NEW.get(c,SERVE[c]); a=gap(0,c,ref,pin); b=gap(1,c,rn[0],rn[1]); mv=c in m
    A='%.1f'%a[0]+(' ↕' if a[1] else ''); Bt='%.1f'%b[0]+(' ↕' if b[1] else '')
    now='`%s.%s`'%(rn[0],rn[1]); jb=u(rn[3]) if c not in NEW else u(rn[3])+' (was: %s at `%s.%s`)'%(OLDJOB[c],ref,pin)
    rows.append((c,u(FP[1][c]['val']),jb,now,A,Bt if mv else 'same','moved' if mv else 'stays: '+WHY[c]))
print('| | Value | Job | Pin it serves | v1.2, mm | six layers, mm | |\n|---|---|---|---|---|---|---|')
for r in rows: print('| '+' | '.join(r)+' |')
print('\n%d capacitors, %d moved, %d stay.'%(len(rows),sum(r[-1]=='moved' for r in rows),sum(r[-1]!='moved' for r in rows)),file=sys.stderr)
