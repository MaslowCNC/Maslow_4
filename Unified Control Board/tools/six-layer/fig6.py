# fig6.py old.json new.json outdir : the two comparison pictures (SVG inside HTML; geo.py makes the json files)
import json,sys,math,re
A,B=[json.load(open(f)) for f in sys.argv[1:3]]; OUT=sys.argv[3]
SEN=re.compile(r'^S[ABC][12]$'); IS=re.compile(r'^IS[ABC][12]$'); SW=re.compile(r'^(PH[ABC][12]|G[HL][ABC][12](_G)?|IN[HL][ABC][12]|SW_NODE|BST_?[ABC][12]|(TL|TR|BL|BR) (OUT|IN)\d|U9_SYNC|UART.*)$')
def dseg(p,q):
    (ax,ay,bx,by),(cx,cy,dx,dy)=p,q; best=9e9
    for k in range(11):
        t=k/10
        for (x0,y0,x1,y1),(u0,v0,u1,v1) in ((p,q),(q,p)):
            x,y=x0+(x1-x0)*t,y0+(y1-y0)*t; L=(u1-u0)**2+(v1-v0)**2; s=0 if L==0 else max(0,min(1,((x-u0)*(u1-u0)+(y-v0)*(v1-v0))/L)); best=min(best,math.hypot(x-u0-s*(u1-u0),y-v0-s*(v1-v0)))
    return best
def split(t,n=.5):
    net,l,w,x0,y0,x1,y1=t; L=math.hypot(x1-x0,y1-y0); k=max(1,int(L/n))
    return [(net,l,w,x0+(x1-x0)*i/k,y0+(y1-y0)*i/k,x0+(x1-x0)*(i+1)/k,y0+(y1-y0)*(i+1)/k) for i in range(k)]
def path(poly): return ' '.join('M'+'L'.join('%.2f %.2f'%(x,y) for x,y in r)+'Z' for p in poly for r in p)
def shield(d,a,b):
    """True when a solid plane lies between the two layers (six-layer board: In1.Cu and In4.Cu)"""
    L=d['layers']; i,j=sorted((L.index(a),L.index(b))); return len(L)==6 and any(L[k] in('In1.Cu','In4.Cu') for k in range(i+1,j)) 
def near(d,R=1.0):
    sen=[t for t in d['tracks'] if SEN.match(t[0]) or IS.match(t[0])]; o=[]; L=d['layers']
    for t in d['tracks']:
        if not SW.match(t[0]): continue
        for s in split(t):
            if any(abs(L.index(s[1])-L.index(q[1]))<=1 and not shield(d,s[1],q[1]) and dseg(s[3:],q[3:])-s[2]/2-q[2]/2<R for q in sen): o.append(s)
    return o
def view(d,box,fn,scale):
    x0,y0,x1,y1=box; return '<svg viewBox="%g %g %g %g" width="%d" height="%d"><rect x="%g" y="%g" width="%g" height="%g" fill="#fff"/>%s</svg>'%(x0,y0,x1-x0,y1-y0,(x1-x0)*scale,(y1-y0)*scale,x0,y0,x1-x0,y1-y0,fn(d,box))
line=lambda t,c,w=None,o=1:'<line x1="%.3f" y1="%.3f" x2="%.3f" y2="%.3f" stroke="%s" stroke-width="%.3f" stroke-linecap="round" opacity="%g"/>'%(t[3],t[4],t[5],t[6],c,w or t[2],o)
def text(x,y,s,sz=1.1,c='#1a1a1a',a='middle',b=600): return '<text x="%.2f" y="%.2f" font-size="%.2f" fill="%s" text-anchor="%s" font-weight="%d" font-family="Helvetica,Arial" stroke="#fff" stroke-width="%.2f" paint-order="stroke">%s</text>'%(x,y,sz,c,a,b,sz*.22,s)
def v1(d,box):
    o=['<path d="%s" fill="#f3f4f2" stroke="#8a8f8a" stroke-width=".25" fill-rule="evenodd"/>'%path(d['edge'])]
    for t in d['tracks']:
        if not SEN.match(t[0]) and not IS.match(t[0]): o.append(line(t,'#c9cdd0',min(t[2],.5)))
    for t in near(d): o.append(line(t,'#d62f1f',max(t[2],.3) if t[2]<1 else t[2]))
    for t in d['tracks']:
        if SEN.match(t[0]) or IS.match(t[0]): o.append(line(t,'#1463c4',.36))
    for p in d['pads']:
        if p['ref'] in('U20','R113','R114','R115','R143','R144','R145') : o+=['<path d="%s" fill="#5b6670"/>'%path(q) for q in list(p['poly'].values())[:1]]
    F={f['ref']:f for f in d['fps']}
    o.append(text(F['U20']['x'],F['U20']['y']+.5,'U20',1.7)); o.append(text(-28.6,29.2,'shunts',1.6,a='end'))
    return ''.join(o)
FILT=['C106','C107','C108','C126','C127','C128']; SUP=['C40','C44','C49','C141','C142','C143','C144','C145','C146','C147','C164','C140','C34','C153']
OFF={(6,'C143'):(-.15,1.6),(6,'C44'):(.35,1.45),(6,'C146'):(-.3,1.75),(6,'C142'):(.1,1.75),(6,'C40'):(1.35,.2),(6,'C106'):(-1.75,.25),(6,'C107'):(-.2,1.45),(6,'C108'):(.2,1.45)}
def v2(d,box):
    o=['<path d="%s" fill="#f3f4f2" stroke="#8a8f8a" stroke-width=".15" fill-rule="evenodd"/>'%path(d['edge'])]
    for t in d['tracks']:
        if IS.match(t[0]): o.append(line(t,'#1463c4',.24))
        elif SEN.match(t[0]): o.append(line(t,'#8db4e6',.2))
    for p in d['pads']:
        r=p['ref']; c='#5b6670' if r=='U20' else '#1463c4' if r in FILT else '#2e9b57' if r in SUP else None
        if c: o+=['<path d="%s" fill="%s"/>'%(path(q),c) for q in list(p['poly'].values())[:1]]
    F={f['ref']:f for f in d['fps']}; o.append(text(F['U20']['x'],F['U20']['y']+.4,'U20',1.5))
    for r in FILT+SUP:
        f=F[r]; dx,dy=OFF.get((len(d['layers']),r),(0,-.75)); o.append(text(f['x']+dx,f['y']+dy,r,.72,'#0d4a96' if r in FILT else '#1c6b3a'))
    return ''.join(o)
CSS='body{margin:0;padding:22px 26px 20px;background:#fff;font-family:Helvetica,Arial,sans-serif;color:#1a1a1a;width:max-content}h1{font-size:23px;margin:0 0 4px}p{margin:0 0 14px;font-size:15px;color:#444}.r{display:flex;gap:26px}.c h2{font-size:17px;margin:0 0 6px}svg{border:1px solid #d5d8d5;display:block}.k{margin-top:12px;font-size:15px}.k i{display:inline-block;width:26px;height:6px;border-radius:3px;margin:0 7px 3px 18px}.k i:first-child{margin-left:0}'
def page(t,sub,key,box,fn,sc,la,lb): return '<!doctype html><meta charset=utf-8><style>%s</style><h1>%s</h1><p>%s</p><div class=r><div class=c><h2>%s</h2>%s</div><div class=c><h2>%s</h2>%s</div></div><div class=k>%s</div>'%(CSS,t,sub,la,view(A,box,fn,sc),lb,view(B,box,fn,sc),key)
mm=lambda d:sum(math.hypot(t[5]-t[3],t[6]-t[4]) for t in near(d)); na,nb=mm(A),mm(B); print('switching tracks within 1 mm of a sense line, no plane between: %.1f -> %.1f mm'%(na,nb))
open(OUT+'/fig1.html','w').write(page('Current-sense lines and the switching tracks close to them','Seen from the top, all layers on top of each other. Rear left part of the board.','<i style="background:#1463c4"></i>current-sense lines, shunts to U20<i style="background:#d62f1f"></i>switching track within 1 mm, no solid ground between (%d mm &rarr; %d mm)<i style="background:#c9cdd0"></i>everything else'%(round(na),round(nb)),(-45,23,5,75),v1,15,'v1.2, four layers','six layers'))
open(OUT+'/fig2.html','w').write(page('Capacitors around the spindle processor U20','Seen from the top. The six filter capacitors belong right at the processor&rsquo;s inputs.','<i style="background:#1463c4"></i>sense filter capacitors and the tracks behind them<i style="background:#2e9b57"></i>supply capacitors',(-45,49,-19,71.5),v2,28,'v1.2, four layers','six layers'))
