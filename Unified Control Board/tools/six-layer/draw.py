#!/usr/bin/env python3
# draw.py geo.json out.png layers x0,y0,x1,y1 [px/mm] [opts: refs,nets,nozone,only=NET;NET,courtyard,mirror]
import json,sys,subprocess,tempfile,os,hashlib,shutil
g=json.load(open(sys.argv[1])); out=sys.argv[2]; lays=sys.argv[3].split(','); x0,y0,x1,y1=map(float,sys.argv[4].split(',')); S=float(sys.argv[5]) if len(sys.argv)>5 else 10
opts=(sys.argv[6].split(',') if len(sys.argv)>6 else []); only=None
for q in opts:
    if q.startswith('only='): only=set(q[5:].split(';'))
FIX={'GND':'#3f8f5f','VCC':'#d9534f','3V3':'#e8a33d','3V3A':'#ffd24d','VSUP':'#c23b8a','12V_GD':'#9b6cff','VIN_RAW':'#a33a2a'}
def col(n):
    if n in FIX: return FIX[n]
    if not n: return '#8a8a8a'
    h=int(hashlib.md5(n.encode()).hexdigest()[:6],16); return f'hsl({h%360},{60+(h>>8)%30}%,{50+(h>>16)%20}%)'
W,H=(x1-x0)*S,(y1-y0)*S; s=[f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="{x0} {y0} {x1-x0} {y1-y0}" style="background:#16181d;display:block">']
if 'mirror' in opts: s.append(f'<g transform="translate({x0+x1},0) scale(-1,1)">')
def path(polys): return ' '.join('M'+' L'.join(f'{a:.3f},{c:.3f}' for a,c in ring)+'Z' for po in polys for ring in po)
s.append(f'<path d="{path(g["edge"])}" fill="#23262e" fill-rule="evenodd" stroke="#e8e8e8" stroke-width=".12"/>')
hid=lambda n: only is not None and n not in only
multi=len(lays)>1
for li,l in enumerate(lays):
    op=.75 if multi else 1
    if 'nozone' not in opts:
        for z in sorted((z for z in g['zones'] if not z.get('rule') and z.get('layer')==l),key=lambda z:z.get('prio',0)):
            if hid(z['net']): continue
            s.append(f'<path d="{path(z["poly"])}" fill="{col(z["net"])}" fill-opacity="{.38 if z["net"]=="GND" else .55}" fill-rule="evenodd"/>')
    for n,la,w,a,b,c,d in g['tracks']:
        if la==l and not hid(n): s.append(f'<line x1="{a}" y1="{b}" x2="{c}" y2="{d}" stroke="{col(n)}" stroke-width="{w}" stroke-linecap="round" stroke-opacity="{op}"/>')
    for p in g['pads']:
        if l in p['poly']:
            s.append(f'<path d="{path(p["poly"][l])}" fill="{col(p["net"]) if not hid(p["net"]) else "#444"}" stroke="#fff" stroke-width=".03" fill-rule="evenodd"/>')
for n,a,b,d,h in g['vias']:
    if x0-1<a<x1+1 and y0-1<b<y1+1: s.append(f'<circle cx="{a}" cy="{b}" r="{d/2}" fill="{col(n) if not hid(n) else "#333"}" stroke="#000" stroke-width=".04"/><circle cx="{a}" cy="{b}" r="{h/2}" fill="#111"/>')
for p in g['pads']:
    if p['th']: s.append(f'<circle cx="{p["x"]}" cy="{p["y"]}" r="{min(p["drill"])/2}" fill="#000"/>')
sides={'F':'F.Cu' in lays,'B':'B.Cu' in lays}
fl=lambda x,y: f'transform="translate({2*x},0) scale(-1,1)"' if 'mirror' in opts else ''
if 'courtyard' in opts or 'refs' in opts:
    for f in g['fps']:
        if not sides.get(f['side']): continue
        if f['cy']: s.append(f'<path d="{path(f["cy"])}" fill="none" stroke="{"#7fd4ff" if f["side"]=="F" else "#ff9ad5"}" stroke-width=".07"/>')
if 'refs' in opts:
    for f in g['fps']:
        if not sides.get(f['side']) or not (x0<f['x']<x1 and y0<f['y']<y1): continue
        s.append(f'<text x="{f["x"]}" y="{f["y"]}" {fl(f["x"],f["y"])} font-family="Helvetica" font-weight="bold" font-size="{max(1.0,11/S)}" fill="#fff" stroke="#000" stroke-width="{max(1.0,11/S)*.18}" paint-order="stroke" text-anchor="middle" dominant-baseline="middle">{f["ref"]}</text>')
if 'nets' in opts:
    for p in g['pads']:
        if not any(l in p['poly'] for l in lays) or not (x0<p['x']<x1 and y0<p['y']<y1): continue
        s.append(f'<text x="{p["x"]}" y="{p["y"]}" {fl(p["x"],p["y"])} font-family="Helvetica" font-size="{max(.32,8.5/S)}" fill="#fff" stroke="#000" stroke-width="{max(.32,8.5/S)*.2}" paint-order="stroke" text-anchor="middle" dominant-baseline="middle">{p["n"]}:{p["net"]}</text>')
for q in g['silk']:
    if not sides.get(q['side']): continue
    if q['k']=='c': s.append(f'<circle cx="{q["x"]}" cy="{q["y"]}" r="{q["r"]}" fill="none" stroke="#fff" stroke-width=".12" stroke-dasharray=".8 .5"/>')
    else: s.append(f'<line x1="{q["x1"]}" y1="{q["y1"]}" x2="{q["x2"]}" y2="{q["y2"]}" stroke="#fff" stroke-width=".12" stroke-dasharray=".8 .5"/>')
if 'mirror' in opts: s.append('</g>')
s.append('</svg>'); d=tempfile.mkdtemp(dir='.'); open(d+'/p.html','w').write('<!doctype html><meta charset=utf-8><style>body{margin:0}</style>'+'\n'.join(s))
subprocess.run(['/Applications/Google Chrome.app/Contents/MacOS/Google Chrome','--headless=new','--disable-gpu','--no-first-run',f'--user-data-dir={os.path.abspath(d)}/u','--hide-scrollbars',f'--window-size={int(W)},{int(H)}',f'--screenshot={os.path.abspath(out)}','file://'+os.path.abspath(d)+'/p.html'],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=90)
shutil.rmtree(d,ignore_errors=True); print(out,int(W),'x',int(H),os.path.getsize(out) if os.path.exists(out) else 'FAILED')
