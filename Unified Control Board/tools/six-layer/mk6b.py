# mk6b.py step1 out : planes, pours and fixed vias of the six-layer board
import pcbnew, sys, math, json
MM=1e6; b=pcbnew.LoadBoard(sys.argv[1]); keep=[]
P=lambda x,y: pcbnew.VECTOR2I(int(round(x*MM)),int(round(y*MM)))
NET={n.GetNetname():n for n in b.GetNetInfo().NetsByNetcode().values()} if hasattr(b.GetNetInfo().NetsByNetcode(),'values') else {}
def net(n): return b.FindNet(n)
F,I1,I2,I3,I4,B=pcbnew.F_Cu,pcbnew.In1_Cu,pcbnew.In2_Cu,pcbnew.In3_Cu,pcbnew.In4_Cu,pcbnew.B_Cu
def zone(name,n,layers,pts,prio=0,clr=.15,minw=.15,conn='solid',island='area',minarea=1.0):
    z=pcbnew.ZONE(b); keep.append(z); z.SetZoneName(name)
    ls=pcbnew.LSET(); [ls.AddLayer(l) for l in layers]; z.SetLayerSet(ls)
    if n: z.SetNet(net(n))
    o=z.Outline(); o.NewOutline(); [o.Append(int(round(x*MM)),int(round(y*MM))) for x,y in pts]
    z.SetAssignedPriority(prio); z.SetLocalClearance(int(clr*MM)); z.SetMinThickness(int(minw*MM))
    z.SetPadConnection({'solid':pcbnew.ZONE_CONNECTION_FULL,'thermal':pcbnew.ZONE_CONNECTION_THERMAL,'tht':pcbnew.ZONE_CONNECTION_THT_THERMAL,'none':pcbnew.ZONE_CONNECTION_NONE}[conn])
    z.SetThermalReliefGap(int(.2*MM)); z.SetThermalReliefSpokeWidth(int(.3*MM))
    if island=='always': z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_ALWAYS)
    else: z.SetIslandRemovalMode(pcbnew.ISLAND_REMOVAL_MODE_AREA); z.SetMinIslandArea(int(minarea*MM*MM))
    b.Add(z); return z
def rule(name,layers,pts,tracks=True,vias=True,pour=True,pads=False,fps=False):
    z=pcbnew.ZONE(b); keep.append(z); z.SetIsRuleArea(True); z.SetZoneName(name)
    ls=pcbnew.LSET(); [ls.AddLayer(l) for l in layers]; z.SetLayerSet(ls)
    o=z.Outline(); o.NewOutline(); [o.Append(int(round(x*MM)),int(round(y*MM))) for x,y in pts]
    z.SetDoNotAllowTracks(tracks); z.SetDoNotAllowVias(vias); z.SetDoNotAllowZoneFills(pour); z.SetDoNotAllowPads(pads); z.SetDoNotAllowFootprints(fps); b.Add(z); return z
nv=[0]
def via(n,x,y,d=.6,h=.3):
    v=pcbnew.PCB_VIA(b); keep.append(v); v.SetPosition(P(x,y)); v.SetDrill(int(h*MM)); v.SetWidth(int(d*MM)); v.SetNet(net(n)); v.SetLayerPair(F,B); b.Add(v); nv[0]+=1
def grid(ref,pad,nx,ny,px=.85,py=.85,dx=0,dy=0,d=.6):
    """nx x ny vias in a pad, in the pad's own frame"""
    f=b.FindFootprintByReference(ref); ps=[p for p in f.Pads() if p.GetNumber()==pad and p.GetNetname()]
    p=max(ps,key=lambda p:p.GetSize().x*p.GetSize().y); a=-math.radians(p.GetOrientationDegrees())
    for i in range(nx):
        for j in range(ny):
            u=(i-(nx-1)/2)*px+dx; v=(j-(ny-1)/2)*py+dy
            via(p.GetNetname(),p.GetX()/MM+u*math.cos(a)-v*math.sin(a),p.GetY()/MM+u*math.sin(a)+v*math.cos(a),d)
def track(n,l,w,*pts):
    for (x0,y0),(x1,y1) in zip(pts,pts[1:]):
        t=pcbnew.PCB_TRACK(b); keep.append(t); t.SetStart(P(x0,y0)); t.SetEnd(P(x1,y1)); t.SetLayer(l); t.SetWidth(int(round(w*MM))); t.SetNet(net(n)); b.Add(t)
# dead copper of v1.2: three VCC pours no pad and no track touches
gone=[]
for z in list(b.Zones()):
    if z.GetNetname()=='VCC' and z.GetZoneName()=='' : b.Remove(z); gone.append(z)
BOX=[(-52,-45),(52,-45),(52,78.5),(-52,78.5)]
# ---- planes
zone('GND plane L2','GND',[I1],BOX,0,.2,.2,'tht','always')
zone('GND plane L5','GND',[I4],BOX,0,.2,.2,'tht','always')
zone('GND fill L3','GND',[I2],BOX,0,.2,.2,'none','always')     # joined by the ground vias; connector pins use the two planes
zone('GND top','GND',[F],BOX,0,.2,.2,'thermal','always')
zone('GND bottom','GND',[B],BOX,0,.2,.2,'thermal','always')
R36=[(-52,-45),(52,-45),(52,8),(25.5,8),(25.5,13.2),(17,13.2),(17,24.2),(-4.3,24.2),(-4.3,46.2),(-2.6,47.9),(8.8,55.2),(14.6,61),(14.6,67.4),(10.3,67.4),(10.3,64.2),(5.2,61.2),(-8.6,50.6),(-35.2,50.6),(-35.2,41.4),(-52,41.4)]
zone('36V plane L4','VCC',[I3],R36,2,.25,.25,'tht','always')
zone('3V3 plane L4','3V3',[I3],BOX,0,.2,.2,'tht','always')
RA=[(-36.55,60.3),(-20.2,60.3),(-20.2,65.7),(-22.5,65.7),(-22.5,63.0),(-28.4,63.0),(-28.4,68.3),(-36.55,68.3)]
zone('3V3A island L4','3V3A',[I3],RA,3,.2,.2,'tht','always')
json.dump({'VCC':[R36],'3V3':[BOX],'3V3A':[RA]},open('regions.json','w'))
rule('USB1 shell: no sliver 2',[F],[(31.4,25.75),(32.3,25.75),(32.3,26.85),(31.4,26.85)],tracks=False,vias=False)
rule('U8 antenna keepout',[F,I1,I2,I3,I4,B],[(22.5,57.3),(41.5,57.3),(41.5,76.9),(22.5,76.9)])
# ---- buck
zone('SW_NODE U9/L1/D5','SW_NODE',[B],[(2.85,70.1),(5.95,70.1),(5.95,69.05),(7.75,69.05),(7.75,71.4),(4.15,71.4),(4.15,72.85),(-1.25,72.85),(-1.25,71.65),(.25,71.65),(.25,71.4),(2.85,71.4)],10)
zone('3V3 out L1/C23/C33','3V3',[B],[(-1.95,74.45),(.25,74.45),(.25,74.6),(4.15,74.6),(4.15,73.7),(6.4,73.7),(6.4,75.4),(5.2,76.0),(-1.95,76.0)],10)
zone('VSUP input','VSUP',[B],[(-9.2,68.4),(-4.05,68.4),(-4.05,68.45),(-.6,68.8),(-.6,69.7),(-2.4,69.95),(-9.2,70.2)],10)
zone('VSUP D1/D2','VSUP',[B],[(.4,52.9),(3.05,52.9),(3.05,60.3),(.4,60.3)],10)
zone('VSUP top','VSUP',[F],[(.3,52.9),(3.1,52.9),(3.1,61.6),(-2.9,67.6),(-2.9,70.3),(-9.2,70.3),(-9.2,67.4),(.3,57.9)],10)
grid('D1','1',2,2,.9,.8); grid('D2','1',2,2,.9,.8); grid('C28','1',4,2,.9,.8); via('VSUP',-3.3,69.0); 
grid('C28','2',4,2,.9,.8); grid('C32','2',2,2,.7,.7); grid('D5','2',2,2,.9,.8)
grid('U9','9',3,4,.85,.85); grid('C23','1',2,2,.7,.7); grid('C33','2',2,2,.7,.7); grid('C23','2',2,2,.7,.7); grid('L1','2',1,4,.85,.85); grid('C33','1',2,1,.7)
grid('D1','2',2,2,.9,.8); grid('C1','1',3,1,.9); grid('C1','2',3,1,.9)
# ---- half bridges: 4 vias in every drain pad (as v1.2), more ground vias in capacitors and shunts
SOLID=[]
def solid(ref,pad):
    for p in b.FindFootprintByReference(ref).Pads():
        if p.GetNumber()==pad and p.GetNetname(): p.SetLocalZoneConnection(pcbnew.ZONE_CONNECTION_FULL)
for q1,q2,r,c in (('Q10','Q11','R113','C109'),('Q12','Q13','R114','C110'),('Q14','Q15','R115','C111'),('Q20','Q21','R143','C129'),('Q22','Q23','R144','C130'),('Q24','Q25','R145','C131')):
    y=b.FindFootprintByReference(q1).GetY()/MM
    for q in (q1,q2):
        n=[p for p in b.FindFootprintByReference(q).Pads() if p.GetNumber()=='5'][0].GetNetname(); x=-12.24 if q==q1 else -16.64
        for u in (-.445,.445):
            for v in (-.55,.55): via(n,x+u,y+v)
    if r=='R145': grid(r,'2',2,2,.57,.65,0,-.27,.5)       # pad frame is turned 180 deg: moves the group away from the PHA1 run
    else: grid(r,'2',2,2,.57,1.1,0,0,.5)
    grid(c,'2',2,2,.57,1.1,0,0,.5); grid(c,'1',2,2,.57,1.1,0,0,.5); solid(r,'2'); solid(c,'2')
# small stage capacitors: 36 V comes over the pour, the ground via moves to the pad's edge so that the gate lanes stay open
for c in ('C112','C113','C114','C132','C133','C134'):
    p=[p for p in b.FindFootprintByReference(c).Pads() if p.GetNumber()=='2'][0].GetPosition(); via('GND',p.x/MM,p.y/MM-.6,.5); solid(c,'2'); solid(c,'1')
# phase runs: from the drain pads into the gaps between the rows, so that every shunt keeps ground vias in its pad
W=1.4
track('PHA2',F,W,(-17,36.1),(-19.6,36.1),(-21.7,34.0),(-25.0,34.0),(-26.56,32.44),(-26.56,28.9))
track('PHB2',F,W,(-17,31.9),(-19.6,31.9),(-21.75,29.75),(-24.11,29.75),(-24.96,28.9))
track('PHC2',F,W,(-17,27.7),(-19.6,27.7),(-19.6,14.5))
track('PHA1',F,W,(-17,40.0),(-19.6,40.0),(-21.7,37.9),(-27.16,37.9),(-28.16,36.9),(-28.16,27.35),(-27.16,26.35),(-22.9,26.35),(-21.9,25.35),(-21.9,9.6))
track('PHB1',F,W,(-17,44.2),(-19.6,44.2),(-21.7,42.1),(-28.76,42.1),(-29.76,41.1),(-29.76,25.11))
track('PHC1',F,W,(-17,48.4),(-19.6,48.4),(-21.7,46.3),(-30.45,46.3),(-31.45,45.3),(-31.45,24.4))
for n,xs,ys in (('PHB1',(-22.3,-21.5),(6.0,6.8)),('PHA2',(-26.96,-26.16),(28.5,29.3)),('PHB2',(-25.36,-24.56),(28.5,29.3))):
    for x in xs:
        for y in ys: via(n,x,y)
# bulk capacitors of the stage: vias beside the phase runs
for z in list(b.Zones()):
    if z.GetZoneName()=='VCC C74': b.Remove(z); gone.append(z)
zone('VCC C74','VCC',[B],[(-30.2,23.0),(-28.2,23.0),(-28.2,29.9),(-34.5,29.9),(-34.5,28.1),(-33.3,25.95),(-30.2,25.95)],10,.2,.2)
for x,y in ((-32.8,26.4),(-32.8,27.3),(-32.8,28.2),(-33.7,28.2),(-32.8,29.1),(-33.7,29.1)): via('VCC',x,y)
for x in (-31.6,-32.45):
    for y in (47.6,48.45,49.3): via('VCC',x,y)
zone('GND C74/C75','GND',[B],[(-34.2,32.6),(-28.3,32.0),(-28.3,36.8),(-31.0,36.8),(-31.0,40.5),(-34.2,40.5)],10,.2,.2)
for x in (-32.75,-33.6):
    for y in (33.4,34.4,35.4,36.4,37.4,38.4,39.4): via('GND',x,y)
zone('VCC C10','VCC',[F],[(-25.7,16.5),(-23.3,16.2),(-23.3,18.95),(-24.2,20.15),(-25.7,20.15)],10,.2,.2)
for y in (16.7,17.6,18.5): via('VCC',-23.7,y)
for y in (20.1,20.95): via('GND',-23.7,y)
solid('C10','2')
for u in ('U21','U22'): grid(u,'25',2,2,1.1,1.1)
grid('C7','1',3,1,.95); grid('C7','2',3,1,.95); grid('C9','1',1,1); grid('C9','2',1,1)
for y in (-20.3,-21.1):      # C27: in its two pads, clear of C5 and D6 on the other side and of the SCL3 track on layer 3
    for x in (14.6,15.4,16.2): via('VCC',x,y)
    for x in (4.4,5.05,5.7): via('GND',x,y)
for x in (10.9,11.75,12.6): via('GND',x,-29.95)
grid('U8','41',3,3,1.3,1.3)
for u in ('U2','U3','U5'): grid(u,'5',2,1,.75,0,0,0,.5)
via('VCC',28.95,.94,.5); via('VCC',28.09,.87,.5)      # U4 pin 5: the second one is in C162's VCC pad on the other side too
track('VCC',F,.8,(-21.3303,-19.4186),(-20.4739,-20.275),(-19.145,-20.275))        # C160 - U2 pin 5
track('VCC',F,.5,(25.0308,-13.7039),(25.0308,-11.7008),(24.725,-11.395))          # C163 - U5 pin 5
track('3V3',B,.6,(20.35,40.305),(18.2952,40.305))                                  # C54 - SD card chip U7 pin 8
track('3V3',B,.5,(11.3999,29.5267),(11.3999,28.0))                                 # C22 - U6 pin 16
grid('Q1','2',3,3,2.2,1.9); grid('D3','1',2,3,.9,1.1)
for x,y in ((1.4,-32.5),(.2,-32.6),(2.75,-32.6),(2.75,-33.6),(.1,-33.6)): via('VCC',x,y)
for r,p in (('C28','2'),('C32','2'),('D5','2'),('C23','1'),('C33','2'),('C1','2'),('C7','2'),('C27','2'),('C18','2'),('D3','1'),('U9','9'),('C74','2'),('C75','2'),('C9','2'),('C104','2'),('C124','2'),('U21','25'),('U22','25')): solid(r,p)
track('GND',F,.25,(32.35,25.6),(32.35,24.8))      # second ground spoke for the USB shell
# the gate pads sit at the edge of these pours: cut a corner out so that the gate track can leave
def notch(name,x0,y0,x1,y1):
    for z in b.Zones():
        if z.GetZoneName()==name and z.IsOnLayer(B):
            q=pcbnew.SHAPE_POLY_SET(); q.NewOutline(); keep.append(q); [q.Append(int(x*MM),int(y*MM)) for x,y in ((x0,y0),(x1,y0),(x1,y1),(x0,y1))]; z.Outline().BooleanSubtract(q); return
    print('no pour',name)
for h,l,r,ph,s_ in (('Q10','Q11','R113','PHA1','SA1'),('Q12','Q13','R114','PHB1','SB1'),('Q14','Q15','R115','PHC1','SC1'),('Q20','Q21','R143','PHA2','SA2'),('Q22','Q23','R144','PHB2','SB2'),('Q24','Q25','R145','PHC2','SC2')):
    g=[p for p in b.FindFootprintByReference(h).Pads() if p.GetNumber()=='4'][0].GetPosition(); gy=g.y/MM
    notch(f'{ph} {l}/{h}',-14.70,gy-.45,-13.5,gy+.40); notch(f'{s_} {l}/{r}',-19.10,gy-.45,-18.0,gy+.40)
solid('C63','1'); solid('C61','1'); solid('USB1','A12'); solid('USB1','B1'); solid('U3','7'); solid('U2','7'); solid('R8','1'); solid('C26','1'); solid('R12','1')
b.Save(sys.argv[2]); print('zones',len(b.Zones()),'fixed vias',nv[0])
