# import6.py board.kicad_pcb routes.txt problem.json out.kicad_pcb : router result -> tracks and vias
import pcbnew,sys,json
b=pcbnew.LoadBoard(sys.argv[1]); meta=json.load(open(sys.argv[3])); LAY=[pcbnew.F_Cu,pcbnew.In2_Cu,pcbnew.B_Cu]; keep=[]
V=lambda x,y: pcbnew.VECTOR2I(int(round(x*1e6)),int(round(y*1e6)))
net=None; nt=nv=0; seen=set()
def seg(l,a,c,w,n):
    global nt
    k=(l,n,min(a,c),max(a,c))
    if a==c or k in seen: return
    seen.add(k); t=pcbnew.PCB_TRACK(b); keep.append(t); t.SetStart(V(*a)); t.SetEnd(V(*c)); t.SetWidth(int(round(w*1e6))); t.SetLayer(LAY[l]); t.SetNet(b.FindNet(n)); b.Add(t); nt+=1
for line in open(sys.argv[2]):
    f=line.split()
    if f[0]=='R': net=meta['nets'][int(f[2])]; name=f[1]
    elif f[0]=='P':
        v=f[2:]; pts=[(int(v[i]),round(float(v[i+1]),3),round(float(v[i+2]),3),int(v[i+3])) for i in range(0,len(v),4)]
        i=0
        while i+1<len(pts):
            if pts[i][0]!=pts[i+1][0]: i+=1; continue
            w=min(meta['cls'][pts[i][3]][1],meta['cls'][pts[i+1][3]][1]); d=(round(pts[i+1][1]-pts[i][1],2),round(pts[i+1][2]-pts[i][2],2)); j=i+1
            while j+1<len(pts) and pts[j+1][0]==pts[i][0] and (round(pts[j+1][1]-pts[j][1],2),round(pts[j+1][2]-pts[j][2],2))==d and min(meta['cls'][pts[j][3]][1],meta['cls'][pts[j+1][3]][1])==w: j+=1
            seg(pts[i][0],pts[i][1:3],pts[j][1:3],w,net); i=j
    elif f[0]=='V':
        v=f[1:]
        for i in range(0,len(v),2):
            k=('v',net,round(float(v[i]),3),round(float(v[i+1]),3))
            if k in seen: continue
            seen.add(k); q=pcbnew.PCB_VIA(b); keep.append(q); q.SetPosition(V(k[2],k[3])); q.SetDrill(300000); q.SetWidth(500000); q.SetNet(b.FindNet(net)); q.SetLayerPair(pcbnew.F_Cu,pcbnew.B_Cu); b.Add(q); nv+=1
b.Save(sys.argv[4]); print('added',nt,'tracks',nv,'vias')
