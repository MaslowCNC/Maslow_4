# slots.py board layer... : gaps in a ground plane: the largest holes in the fill that are not board features (KiCad Python)
import pcbnew,sys,math
b=pcbnew.LoadBoard(sys.argv[1]); TO=pcbnew.ToMM
npth=[(TO(p.GetX()),TO(p.GetY()),TO(max(p.GetDrillSize().x,p.GetDrillSize().y))/2) for f in b.GetFootprints() for p in f.Pads() if p.GetAttribute()==pcbnew.PAD_ATTRIB_NPTH]
for l in sys.argv[2:]:
    L=b.GetLayerID(l); H=[]; A=0; n=0
    for z in b.Zones():
        if z.GetIsRuleArea() or z.GetNetname()!='GND' or not z.IsOnLayer(L): continue
        ps=pcbnew.SHAPE_POLY_SET(z.GetFilledPolysList(L)); ps.Unfracture() if hasattr(ps,'Unfracture') else None; A+=ps.Area()/1e14; n+=ps.OutlineCount()
        for k in range(ps.OutlineCount()):
            for h in range(ps.HoleCount(k)):
                bb=ps.Hole(k,h).BBox(); w,hh=TO(bb.GetWidth()),TO(bb.GetHeight()); H.append((max(w,hh),round(TO(bb.GetX())+w/2,1),round(TO(bb.GetY())+hh/2,1),round(w,1),round(hh,1)))
    H.sort(reverse=True); print(l,'GND %.1f cm2 in %d piece(s), %d holes; longest:'%(A,n,len(H)),' '.join('%.1fx%.1f@%.0f,%.0f'%(h[3],h[4],h[1],h[2]) for h in H[:26]))
