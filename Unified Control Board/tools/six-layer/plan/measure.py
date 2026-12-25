import plan,sys,math,json
from serve import SERVE
def gap(M,cap,ref,pin):
    """shortest way from the capacitor's pad to the pin, copper edge to copper edge, seen from above"""
    B=[p for p in plan.pads(ref,M) if p[0]==pin and p[1]]; net=B[0][1]
    A=[p for p in plan.pads(cap,M) if p[1]==net]
    if not A: return None,None
    best=None
    for a in A:
        for b in B:
            d=max(0,plan.pdist(plan.prect(a),plan.prect(b))); c=math.hypot(a[2]-b[2],a[3]-b[3])
            if best is None or (d,c)<best[0]: best=((d,c),a[7]!=b[7] and not b[8])
    return best
def table(M,caps=None):
    r={}
    for c,(ref,pin,gnd,what) in SERVE.items():
        g=gap(M,c,ref,pin); r[c]=(round(g[0][0],2),round(g[0][1],2),g[1],what) if g[0] else (None,None,None,what)
    return r
if __name__=='__main__':
    M=plan.load(sys.argv[1]); A=table({}); 
    S=dict(SERVE); 
    B=table(M)
    for c in SERVE:
        a,b=A[c],B[c]; mv=c in M
        print(f"{c:5s} {plan.F[c]['val'][:12]:12s} {SERVE[c][0]+'.'+SERVE[c][1]:9s} {a[3][:34]:34s} {str(a[0]):>6s}{' via' if a[2] else '    '} -> {(str(b[0])+(' via' if b[2] else '')) if mv else '='}")
