#!/usr/bin/env python3
# plan.py moves.json : trial placement on paper.  Checks the moved parts, measures pin distances, draws both sides.
# a move: ref: [x, y, side, axis]  axis = direction from pad 1 to pad 2 in degrees (board coordinates, y down)
import json, math, sys, subprocess, os, tempfile, shutil, hashlib
H=os.path.dirname(os.path.abspath(__file__))
o=json.load(open(H+'/../v12.json')); g=json.load(open(H+'/../v12.geo.json'))
F={f['ref']:f for f in o['fps']}
BODY={'C1':6.6,'C7':6.6,'C10':6.6,'C18':6.6,'C27':10.3,'C28':10.3,'C74':10.3,'C75':10.3}
TALL=set(BODY)|{'C39','C60'}
def rot(x,y,a): a=math.radians(a); return x*math.cos(a)-y*math.sin(a), x*math.sin(a)+y*math.cos(a)
def geom(f):
    """local frame of a part: pads relative to the centre with the axis pad1->pad2 turned to 0"""
    p=f['pads']; a=math.degrees(math.atan2(p[1]['y']-p[0]['y'],p[1]['x']-p[0]['x']))
    return a
def corners(b): return [(b[0],b[1]),(b[2],b[1]),(b[2],b[3]),(b[0],b[3])]
def pads(ref,M):
    f=F[ref]; out=[]
    if ref not in M:
        for p in f['pads']: out.append((p['n'],p['net'],p['x'],p['y'],p['w'],p['h'],p['rot'],f['side'],p['drill'][0]))
        return out
    x,y,s,ax=M[ref]; a0=geom(f); mir=s!=f['side']
    for p in f['pads']:
        dx,dy=rot(p['x']-f['x'],p['y']-f['y'],-a0)
        if mir: dy=-dy
        dx,dy=rot(dx,dy,ax); out.append((p['n'],p['net'],x+dx,y+dy,p['w'],p['h'],p['rot']+a0-ax if not mir else p['rot']+a0-ax,s,p['drill'][0]))
    return out
SIZE={}
def court(ref,M):
    """courtyard polygon"""
    f=F[ref]; pol=None
    for q in g['fps']:
        if q['ref']==ref: pol=[tuple(p) for p in q['cy'][0][0]] if q['cy'] else None
    if pol is None: return None
    if ref in BODY:
        h=BODY[ref]/2; ax=M[ref][3] if ref in M else geom(f); x,y=(M[ref][0],M[ref][1]) if ref in M else (f['x'],f['y'])
        k=h-.4*h       # the base's two corners on the plus side (pad 1) are cut off by a fifth of its width
        return [(x+rot(a,b,ax)[0],y+rot(a,b,ax)[1]) for a,b in ((-k,-h),(h,-h),(h,h),(-k,h),(-h,k),(-h,-k))]
    if ref not in M: return pol
    x,y,s,ax=M[ref]; a0=geom(f); mir=s!=f['side']; r=[]
    for px,py in pol:
        dx,dy=rot(px-f['x'],py-f['y'],-a0)
        if mir: dy=-dy
        dx,dy=rot(dx,dy,ax); r.append((x+dx,y+dy))
    return r
def inside(p,pol):
    c=False; n=len(pol); j=n-1
    for i in range(n):
        if (pol[i][1]>p[1])!=(pol[j][1]>p[1]) and p[0]<(pol[j][0]-pol[i][0])*(p[1]-pol[i][1])/(pol[j][1]-pol[i][1])+pol[i][0]: c=not c
        j=i
    return c
def segd(p,a,b):
    dx,dy=b[0]-a[0],b[1]-a[1]; L=dx*dx+dy*dy; t=0 if L==0 else max(0,min(1,((p[0]-a[0])*dx+(p[1]-a[1])*dy)/L)); return math.hypot(p[0]-a[0]-t*dx,p[1]-a[1]-t*dy)
def cross(a,b,c,d):
    q=lambda o,p,r:(p[0]-o[0])*(r[1]-o[1])-(p[1]-o[1])*(r[0]-o[0])
    return q(a,b,c)*q(a,b,d)<0 and q(c,d,a)*q(c,d,b)<0
def pdist(A,B):
    """distance between polygons, negative if they overlap"""
    n,m=len(A),len(B)
    x0=max(min(p[0] for p in A),min(p[0] for p in B)); x1=min(max(p[0] for p in A),max(p[0] for p in B))
    y0=max(min(p[1] for p in A),min(p[1] for p in B)); y1=min(max(p[1] for p in A),max(p[1] for p in B))
    if x1-x0>0.004 and y1-y0>0.004:           # the boxes overlap: look for a point inside both
        k=max(3,min(40,int((x1-x0)/0.05)+2)); l=max(3,min(40,int((y1-y0)/0.05)+2))
        for i in range(k):
            for j in range(l):
                q=(x0+(x1-x0)*(i+.5)/k,y0+(y1-y0)*(j+.5)/l)
                if inside(q,A) and inside(q,B): return -min(x1-x0,y1-y0)
    return min(min(segd(p,B[j],B[(j+1)%m]) for p in A for j in range(m)),min(segd(p,A[i],A[(i+1)%n]) for p in B for i in range(n)))
def prect(p,grow=0):
    a=-p[6]; w,h=p[4]/2+grow,p[5]/2+grow; return [(p[2]+rot(u,v,a)[0],p[3]+rot(u,v,a)[1]) for u,v in ((-w,-h),(w,-h),(w,h),(-w,h))]
edge=[[tuple(p) for p in ring] for po in g['edge'] for ring in po]
# the heads of the two M3 screws: o6 anywhere along +-15 deg slots at r 12.525
HEAD=[[(s*12.525*math.cos(math.radians(30+d)),-12.525*math.sin(math.radians(30+d))) for d in range(-15,16,3)] for s in (1,-1)]
# the printed inner wall's ring round the middle of the board (CAD, 2026-12-25): r 16.46 from 0.5 mm above the board, with a flat
# notch beside C27 (cut for its v1.2 place; the ring's edge is a chord there)
RING=[(16.46*math.cos(math.radians(a)),16.46*math.sin(math.radians(a))) for a in range(0,360,3) if not (math.sin(math.radians(a))<0 and 2.75<16.46*math.cos(math.radians(a))<7.6)]
i=max(range(len(RING)),key=lambda i:(RING[i][1]<0,-abs(RING[i][0]-2.75) if RING[i][0]<=2.75 else -99)); RING[i+1:i+1]=[(2.75,-16.23),(2.75,-14.6),(7.6,-14.6)]
def checks(M,only=None):
    bad=[]
    refs=[r for r in F if r[0]!='H' and not r.startswith('FID')]+[r for r in F if r.startswith(('FID','H'))]
    C={r:court(r,M) for r in refs}; side={r:(M[r][2] if r in M else F[r]['side']) for r in refs}
    for r in (only or M):
        c=C[r]; s=side[r]
        for q in refs:
            if q==r or C[q] is None: continue
            th=any(p['drill'][0] for p in F[q]['pads'])
            if side[q]!=s and not th: continue
            if q in M and q<r and not only: continue
            if side[q]==s:
                xs=[p[0] for p in c]; ys=[p[1] for p in c]; xq=[p[0] for p in C[q]]; yq=[p[1] for p in C[q]]
                if min(xs)>max(xq)+1 or max(xs)<min(xq)-1 or min(ys)>max(yq)+1 or max(ys)<min(yq)-1: continue
                d=pdist(c,C[q])
                if d<-0.0005: bad.append(f'{r} overlaps {q} by {-d:.2f}')
                elif r in BODY and d<0.2: bad.append(f'{r} only {d:.2f} from {q}')
            for p in pads(q,M):            # pads and pins: 0.2 mm copper to copper
                if p[7]!=s and not p[8]: continue
                for t in pads(r,M):
                    if t[1]==p[1] and t[1]: continue
                    if abs(t[2]-p[2])>7 or abs(t[3]-p[3])>7: continue
                    d=pdist(prect(t),prect(p))
                    if d<0.2: bad.append(f'{r}.{t[0]} {t[1]} {d:.2f} from {q}.{p[0]} {p[1]}')
                if p[8] and side[q]!=s and pdist(c,prect(p))<0.15: bad.append(f'{r} body on pin {q}.{p[0]}')
        # outline
        d=min(segd(p,e[i],e[(i+1)%len(e)]) for t in pads(r,M) for p in prect(t) for e in edge for i in range(len(e)))
        if d<0.5: bad.append(f'{r} pad {d:.2f} from the edge')
        d=min(segd(p,e[i],e[(i+1)%len(e)]) for p in c for e in edge for i in range(len(e)))
        if d<0.3: bad.append(f'{r} body {d:.2f} from the edge')
        xs=[p[0] for p in c]; ys=[p[1] for p in c]
        if s=='F':
            if max(ys)>25.5 and max(xs)>-19.5 and min(xs)<19.5: bad.append(f'{r} in the dust channel (x {min(xs):.2f}..{max(xs):.2f})')
            if max(ys)>64.5 and (max(xs)<-19 and min(xs)>-38.5): bad.append(f'   note: {r} under the chute foot (y {max(ys):.2f})')
            for h in HEAD:
                d=min(segd(p,h[i],h[i+1]) for p in c for i in range(len(h)-1)); d=min(d,min(segd(q,c[i],c[(i+1)%len(c)]) for q in h for i in range(len(c))))-3
                if d<1: bad.append(f'{r} {d:.2f} from a screw head')
            if r in BODY:          # the dust collector's bolt post: o10 from 3 mm above the board, on the mounting hole at (0, -23.5)
                x,y=(M[r][0],M[r][1]) if r in M else (F[r]['x'],F[r]['y']); d=math.hypot(x,y+23.5)-5.0-(BODY[r]-.3)/2
                if d<0.9: bad.append(f'{r} can {d:.2f} from the dust collector\'s bolt post')
                d=pdist(c,RING)
                if d<0.9: bad.append(f'{r} {d:.2f} from the ring of the printed inner wall')
        else:
            rr=[math.hypot(*p) for p in c]
            near=min(segd((0,0),c[i],c[(i+1)%len(c)]) for i in range(len(c)))
            for R in (18,27):
                if near<R<max(rr): bad.append(f'{r} crosses the r{R} circle')
            if r in TALL and near<64.1 and max(rr)>35: bad.append(f'{r} tall inside the motor ring (r {near:.1f}..{max(rr):.1f})')
        if r in TALL and max(math.hypot(*p) for p in c)>77: bad.append(f'{r} beyond the collector wall r77 ({max(math.hypot(*p) for p in c):.1f})')
        if max(xs)>22.5 and min(xs)<41.5 and max(ys)>57.3: bad.append(f'{r} under the antenna')
    return bad
def checks_one(ref,M):
    o=dict(M); return checks(o,[ref])
def dist(M,a,b):
    """nearest gap between a pad and a chip's pin, copper edge to copper edge"""
    A=[p for p in pads(a[0],M) if p[0]==a[1]]; B=[p for p in pads(b[0],M) if p[0]==b[1]]
    d=min((pdist(prect(x),prect(y)) if x[7]==y[7] else math.hypot(x[2]-y[2],x[3]-y[3])) for x in A for y in B); return max(d,0)
def draw(M,out,sides,box,S=14,names=True):
    x0,y0,x1,y1=box; W,Hh=(x1-x0)*S,(y1-y0)*S
    s=[f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{Hh}" viewBox="{x0} {y0} {x1-x0} {y1-y0}" style="background:#16181d;display:block">']
    pt=lambda P:' '.join(f'{a:.3f},{b:.3f}' for a,b in P)
    s.append('<path fill-rule="evenodd" fill="#23262e" stroke="#e8e8e8" stroke-width=".12" d="'+' '.join('M'+' L'.join(f'{a:.3f},{b:.3f}' for a,b in e)+'Z' for e in edge)+'"/>')
    if 'F' in sides:
        s.append('<rect x="-19.5" y="25.5" width="39" height="52" fill="#ff5050" opacity=".13"/>')
        for sg in (1,-1): s.append(f'<polygon points="{pt([(sg*37.3,64.5),(sg*19,64.5),(sg*19,75),(sg*24,73.2),(sg*28.8,71.3),(sg*33.8,69.1),(sg*38.5,66.6)])}" fill="#ffb050" opacity=".16"/>')
        for h in HEAD: s.append(f'<polyline points="{pt(h)}" fill="none" stroke="#ff5050" stroke-width="6" stroke-linecap="round" opacity=".18"/>')
    if 'B' in sides:
        for R in (18,27): s.append(f'<circle r="{R}" fill="none" stroke="#ff7070" stroke-width=".15" stroke-dasharray=".8 .5"/>')
        for R in (35,64): s.append(f'<circle r="{R}" fill="none" stroke="#ffb050" stroke-width=".12" stroke-dasharray="1.5 .8"/>')
    s.append('<rect x="22.5" y="57.3" width="19" height="19" fill="#5050ff" opacity=".12"/>')
    for r,f in F.items():
        sd=M[r][2] if r in M else f['side']; th=any(p['drill'][0] for p in f['pads'])
        if sd not in sides and not th: continue
        op=1 if sd in sides else .45
        for p in pads(r,M):
            if p[7] not in sides and not p[8]: continue
            n=p[1]; h=int(hashlib.md5(n.encode()).hexdigest()[:6],16); c={'GND':'#3f8f5f','VCC':'#d9534f','3V3':'#e8a33d','3V3A':'#ffd24d'}.get(n,f'hsl({h%360},60%,55%)') if n and not n.startswith('unconn') else '#666'
            s.append(f'<polygon points="{pt(prect(p))}" fill="{c}" opacity="{op}"/>')
        c=court(r,M)
        if c and sd in sides: s.append(f'<polygon points="{pt(c)}" fill="{"#ffffff" if r in M else "none"}" fill-opacity=".10" stroke="{"#fff" if r in M else ("#7fd4ff" if sd=="F" else "#ff9ad5")}" stroke-width="{.12 if r in M else .06}"/>')
    if names:
        for r,f in F.items():
            sd=M[r][2] if r in M else f['side']
            if sd not in sides: continue
            x,y=(M[r][0],M[r][1]) if r in M else (f['x'],f['y'])
            if x0<x<x1 and y0<y<y1: s.append(f'<text x="{x}" y="{y}" font-family="Helvetica" font-weight="bold" font-size="{max(.55,9/S)}" fill="{"#ffe27a" if r in M else "#fff"}" stroke="#000" stroke-width="{max(.55,9/S)*.2}" paint-order="stroke" text-anchor="middle" dominant-baseline="middle">{r}</text>')
    s.append('</svg>'); d=tempfile.mkdtemp(dir=H); open(d+'/p.html','w').write('<!doctype html><meta charset=utf-8><style>body{margin:0}</style>'+'\n'.join(s))
    subprocess.run(['/Applications/Google Chrome.app/Contents/MacOS/Google Chrome','--headless=new','--disable-gpu','--no-first-run',f'--user-data-dir={d}/u','--hide-scrollbars',f'--window-size={int(W)},{int(Hh)}',f'--screenshot={os.path.abspath(out)}','file://'+d+'/p.html'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=90); shutil.rmtree(d,ignore_errors=True)
def load(fn):
    M={}
    for k,v in json.load(open(fn)).items():
        if k[0]=='_': continue
        f=F[k]; M[k]=(v[0],v[1],v[2] if len(v)>2 else f['side'],v[3] if len(v)>3 else geom(f))
    return M
if __name__=='__main__':
    M=load(sys.argv[1]) if len(sys.argv)>1 else {}
    for b in checks(M): print(b)
    print(len(M),'moves')
