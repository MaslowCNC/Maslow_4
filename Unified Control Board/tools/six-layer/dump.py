import pcbnew, json, sys
b=pcbnew.LoadBoard(sys.argv[1]); mm=lambda v: round(v/1e6,4)
L=lambda i: b.GetLayerName(i)
o={'fps':[], 'tracks':[], 'vias':[], 'zones':[], 'draw':[]}
for f in b.GetFootprints():
    bb=f.GetBoundingBox(False)
    d={'ref':f.GetReference(),'val':f.GetValue(),'fp':f.GetFPIDAsString(),'x':mm(f.GetX()),'y':mm(f.GetY()),'rot':f.GetOrientationDegrees(),'side':'B' if f.IsFlipped() else 'F','locked':f.IsLocked(),
       'bb':[mm(bb.GetLeft()),mm(bb.GetTop()),mm(bb.GetRight()),mm(bb.GetBottom())],'pads':[]}
    cy=f.GetCourtyard(pcbnew.B_CrtYd if f.IsFlipped() else pcbnew.F_CrtYd)
    if cy.OutlineCount():
        c=cy.BBox(); d['cy']=[mm(c.GetLeft()),mm(c.GetTop()),mm(c.GetRight()),mm(c.GetBottom())]
    d['h']=max([0]+[0])
    for p in f.Pads():
        s=p.GetSize(); dr=p.GetDrillSize()
        d['pads'].append({'n':p.GetNumber(),'net':p.GetNetname(),'x':mm(p.GetX()),'y':mm(p.GetY()),'w':mm(s.x),'h':mm(s.y),'rot':p.GetOrientationDegrees(),'shape':int(p.GetShape()),
          'drill':[mm(dr.x),mm(dr.y)],'attr':int(p.GetAttribute()),'layers':[L(i) for i in p.GetLayerSet().CuStack()],'fn':p.GetPinFunction()})
    o['fps'].append(d)
for t in b.GetTracks():
    if t.GetClass()=='PCB_VIA':
        o['vias'].append({'net':t.GetNetname(),'x':mm(t.GetX()),'y':mm(t.GetY()),'d':mm(t.GetWidth(pcbnew.F_Cu)),'drill':mm(t.GetDrillValue()),'l':[L(t.TopLayer()),L(t.BottomLayer())]})
    else:
        o['tracks'].append({'net':t.GetNetname(),'l':L(t.GetLayer()),'x1':mm(t.GetStart().x),'y1':mm(t.GetStart().y),'x2':mm(t.GetEnd().x),'y2':mm(t.GetEnd().y),'w':mm(t.GetWidth()),'c':t.GetClass()})
for z in b.Zones():
    ol=z.Outline(); pts=[[mm(p.x),mm(p.y)] for p in ol.Outline(0).CPoints()] if ol.OutlineCount() else []
    fill={}
    for i in z.GetLayerSet().CuStack():
        try: fill[L(i)]=round(z.GetFilledPolysList(i).Area()/1e12,1)
        except Exception: pass
    o['zones'].append({'name':z.GetZoneName(),'net':z.GetNetname(),'rule':z.GetIsRuleArea(),'layers':[L(i) for i in z.GetLayerSet().CuStack()],'prio':z.GetAssignedPriority(),'pts':pts,'fill':fill,'clr':mm(z.GetLocalClearance() or 0),'minw':mm(z.GetMinThickness()),'conn':int(z.GetPadConnection())})
json.dump(o,open(sys.argv[2],'w'))
print(len(o['fps']),'parts',len(o['tracks']),'tracks',len(o['vias']),'vias',len(o['zones']),'zones; layers',b.GetCopperLayerCount())
nc={}
for n,net in b.GetNetsByName().items(): nc.setdefault(net.GetNetClassName(),[]).append(str(n))
for k,v in nc.items(): print(k,len(v),v if len(v)<60 else v[:60])
