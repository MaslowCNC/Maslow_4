# v1.2_whatif.py <in.kicad_pcb> <out.kicad_pcb> NET:LAYER:x0,y0,x1,y1 ...: a what-if copy for tools/v1.2_gnddrop.py.
# Takes out the tracks of NET on LAYER ("via" for its vias, "*" for both) that lie wholly inside the box, refills the
# zones and saves the copy (the net is left open: only for the model, which asks "what if this run went elsewhere").
# Run with KiCad 10's Python.
import sys, pcbnew
TO = pcbnew.ToMM
b = pcbnew.LoadBoard(sys.argv[1]); keep = []
for spec in sys.argv[3:]:
    net, lay, box = spec.split(":"); x0, y0, x1, y1 = [float(v) for v in box.split(",")]
    n = 0
    for t in list(b.GetTracks()):
        if t.GetNetname() != net:
            continue
        isvia = t.GetClass() == "PCB_VIA"
        if lay == "via" and not isvia: continue
        if lay not in ("via", "*") and (isvia or b.GetLayerName(t.GetLayer()) != lay): continue
        pts = [t.GetPosition()] if isvia else [t.GetStart(), t.GetEnd()]
        if all(x0 <= TO(p.x) <= x1 and y0 <= TO(p.y) <= y1 for p in pts):
            b.Remove(t); keep.append(t); n += 1
    print(spec, "removed", n)
pcbnew.ZONE_FILLER(b).Fill(b.Zones()); pcbnew.SaveBoard(sys.argv[2], b)
