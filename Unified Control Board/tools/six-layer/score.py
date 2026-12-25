# score.py problem.json routes... : one line per result, plus the worst detours of the best one
import json,math,collections,sys,re
meta=json.load(open(sys.argv[1])); v=json.load(open('v12.json')); old=collections.defaultdict(float)
for t in v['tracks']: old[t['net']]+=math.hypot(t['x1']-t['x2'],t['y1']-t['y2'])
GR=(('S','^S[ABC][12]$'),('IS','^IS'),('G_G','^G.*_G$'),('G','^G[HL][ABC][12]$'),('PH','^PH'),('INx','^IN[HL]'))
res=[]
for fn in sys.argv[2:]:
    L=collections.defaultdict(float); V=collections.Counter(); bad=[]; net=''
    for l in open(fn):
        f=l.split()
        if f[0]=='R':
            net=meta['nets'][int(f[2])]
            if f[4]=='0' or int(f[5]): bad.append(f[1])
        elif f[0]=='P':
            q=f[2:]; p=[(int(q[i]),float(q[i+1]),float(q[i+2])) for i in range(0,len(q),4)]
            for a,b in zip(p,p[1:]):
                if a[0]==b[0]: L[net]+=math.hypot(a[1]-b[1],a[2]-b[2])
        elif f[0]=='V': V[net]+=(len(f)-1)//2
    g={k:(sum(x for n,x in L.items() if re.match(r,n)),sum(x for n,x in V.items() if re.match(r,n))) for k,r in GR}
    sig=sum(x for n,x in L.items() if n not in('GND','VCC','3V3','3V3A'))
    sc=len(bad)*60+2*(g['S'][0]+g['G_G'][0]+g['PH'][0])+6*g['IS'][0]+8*(g['S'][1]+g['G_G'][1]+g['PH'][1])+sig
    res.append((sc,fn,bad,L,V)); print(f"{fn[-6:-4]} score {sc:5.0f}  bad {len(bad)}  signals {sig:4.0f} mm  "+'  '.join(f'{k} {a:.0f}/{b}' for k,(a,b) in g.items())+'  '+' '.join(bad)[:90])
res.sort(key=lambda r:r[0]); sc,fn,bad,L,V=res[0]; print('best',fn)
for n in sorted((n for n in L if re.match(r'^(S[ABC][12]$|IS|G.*_G$|PH)',n))): print(f'{n}:{L[n]:.0f}/{V[n]}(was {old[n]:.0f})',end=' ')
print(); open('best.txt','w').write(fn)
