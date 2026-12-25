# export6.py board out.json : exact shapes for the router
import pcbnew, json, sys
b=pcbnew.LoadBoard(sys.argv[1]); mm=lambda v: round(v/1e6,4); L=lambda i:b.GetLayerName(i)
CU=list(b.GetEnabledLayers().CuStack()); o={'pads':[],'tracks':[],'vias':[],'zones':[],'edge':[],'layers':[L(i) for i in CU]}
def chain(ls): return [[mm(p.x),mm(p.y)] for p in ls.CPoints()]
def polys(ps): return [[chain(ps.Outline(k))]+[chain(ps.Hole(k,h)) for h in range(ps.HoleCount(k))] for k in range(ps.OutlineCount())]
for f in b.GetFootprints():
    for k,p in enumerate(f.Pads()):
        lay=[i for i in p.GetLayerSet().CuStack()]
        dr=p.GetDrillSize()
        if not lay and dr.x==0: continue
        d={'ref':f.GetReference(),'n':p.GetNumber(),'k':k,'net':p.GetNetname(),'x':mm(p.GetX()),'y':mm(p.GetY()),'drill':[mm(dr.x),mm(dr.y)],'npth':p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH,'rot':p.GetOrientationDegrees(),'poly':{}}
        for i in lay: d['poly'][L(i)]=polys(p.GetEffectivePolygon(i,pcbnew.ERROR_OUTSIDE))
        o['pads'].append(d)
for t in b.GetTracks():
    if t.GetClass()=='PCB_VIA': o['vias'].append([t.GetNetname(),mm(t.GetX()),mm(t.GetY()),mm(t.GetWidth(pcbnew.F_Cu)),mm(t.GetDrillValue())])
    else: o['tracks'].append([t.GetNetname(),L(t.GetLayer()),mm(t.GetWidth()),mm(t.GetStart().x),mm(t.GetStart().y),mm(t.GetEnd().x),mm(t.GetEnd().y)])
allz=list(b.Zones())
for f in b.GetFootprints(): allz+=list(f.Zones())
for z in allz:
    o['zones'].append({'rule':z.GetIsRuleArea(),'name':z.GetZoneName(),'net':z.GetNetname(),'layers':[L(i) for i in z.GetLayerSet().CuStack()],'prio':z.GetAssignedPriority(),'poly':polys(z.Outline()),'notrack':z.GetDoNotAllowTracks() if z.GetIsRuleArea() else False,'novia':z.GetDoNotAllowVias() if z.GetIsRuleArea() else False})
ps=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(ps,False); o['edge']=polys(ps)
json.dump(o,open(sys.argv[2],'w')); print(len(o['pads']),'pads',len(o['tracks']),'tracks',len(o['vias']),'vias',len(o['zones']),'zones',o['layers'])
