# geo.py board.kicad_pcb out.json : all copper as polygons / lines per layer, plus outline, silk circles, courtyards
import pcbnew, json, sys
b=pcbnew.LoadBoard(sys.argv[1]); mm=lambda v: round(v/1e6,4); L=lambda i:b.GetLayerName(i)
CU=[i for i in b.GetEnabledLayers().CuStack()]
o={'layers':[L(i) for i in CU],'zones':[],'pads':[],'tracks':[],'vias':[],'edge':[],'fps':[],'silk':[]}
def chain(ls): return [[mm(p.x),mm(p.y)] for p in ls.CPoints()]
def polys(ps): return [[chain(ps.Outline(k))]+[chain(ps.Hole(k,h)) for h in range(ps.HoleCount(k))] for k in range(ps.OutlineCount())]
for z in b.Zones():
    if z.GetIsRuleArea():
        o['zones'].append({'rule':1,'name':z.GetZoneName(),'layers':[L(i) for i in z.GetLayerSet().CuStack()],'poly':polys(z.Outline())}); continue
    for i in z.GetLayerSet().CuStack():
        o['zones'].append({'rule':0,'name':z.GetZoneName(),'net':z.GetNetname(),'layer':L(i),'poly':polys(z.GetFilledPolysList(i)),'prio':z.GetAssignedPriority()})
for f in b.GetFootprints():
    crt=f.GetCourtyard(pcbnew.B_CrtYd if f.IsFlipped() else pcbnew.F_CrtYd)
    o['fps'].append({'ref':f.GetReference(),'x':mm(f.GetX()),'y':mm(f.GetY()),'side':'B' if f.IsFlipped() else 'F','cy':polys(crt),'val':f.GetValue()})
    for p in f.Pads():
        lay=[i for i in p.GetLayerSet().CuStack()]
        if not lay: continue
        d={'ref':f.GetReference(),'n':p.GetNumber(),'net':p.GetNetname(),'x':mm(p.GetX()),'y':mm(p.GetY()),'th':p.GetDrillSize().x>0,'drill':[mm(p.GetDrillSize().x),mm(p.GetDrillSize().y)],'npth':p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH,'rot':p.GetOrientationDegrees(),'poly':{}}
        for i in lay:
            ps=p.GetEffectivePolygon(i,pcbnew.ERROR_OUTSIDE); d['poly'][L(i)]=polys(ps)
        o['pads'].append(d)
for t in b.GetTracks():
    if t.GetClass()=='PCB_VIA': o['vias'].append([t.GetNetname(),mm(t.GetX()),mm(t.GetY()),mm(t.GetWidth(pcbnew.F_Cu)),mm(t.GetDrillValue())])
    elif t.GetClass()=='PCB_ARC': o['tracks'].append([t.GetNetname(),L(t.GetLayer()),mm(t.GetWidth()),mm(t.GetStart().x),mm(t.GetStart().y),mm(t.GetMid().x),mm(t.GetMid().y)]); o['tracks'].append([t.GetNetname(),L(t.GetLayer()),mm(t.GetWidth()),mm(t.GetMid().x),mm(t.GetMid().y),mm(t.GetEnd().x),mm(t.GetEnd().y)])
    else: o['tracks'].append([t.GetNetname(),L(t.GetLayer()),mm(t.GetWidth()),mm(t.GetStart().x),mm(t.GetStart().y),mm(t.GetEnd().x),mm(t.GetEnd().y)])
ps=pcbnew.SHAPE_POLY_SET(); b.GetBoardPolygonOutlines(ps,False); o['edge']=polys(ps)
for g in b.GetDrawings():
    if g.GetLayer() in (pcbnew.F_SilkS,pcbnew.B_SilkS) and g.GetClass()=='PCB_SHAPE':
        s=g.GetShape(); d={'side':'F' if g.GetLayer()==pcbnew.F_SilkS else 'B'}
        if s==pcbnew.SHAPE_T_CIRCLE: d.update(k='c',x=mm(g.GetCenter().x),y=mm(g.GetCenter().y),r=mm(g.GetRadius()))
        elif s==pcbnew.SHAPE_T_SEGMENT: d.update(k='l',x1=mm(g.GetStart().x),y1=mm(g.GetStart().y),x2=mm(g.GetEnd().x),y2=mm(g.GetEnd().y))
        else: continue
        o['silk'].append(d)
json.dump(o,open(sys.argv[2],'w')); print(len(o['zones']),'zone fills',len(o['pads']),'pads',len(o['tracks']),'tracks',len(o['vias']),'vias',len(o['edge']),'outline(s)',o['layers'])
