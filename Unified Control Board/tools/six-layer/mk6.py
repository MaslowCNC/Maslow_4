# mk6.py in.kicad_pcb moves.json out.kicad_pcb : six layers, parts moved, all copper out except the wide power copper that keeps its place
import pcbnew, json, sys, math
MM=1e6; b=pcbnew.LoadBoard(sys.argv[1]); mv={k:v for k,v in json.load(open(sys.argv[2])).items() if isinstance(v,list)}
gone=[]; P=lambda x,y: pcbnew.VECTOR2I(int(round(x*MM)),int(round(y*MM)))
KEEPZ=('PH','S','VCC','VIN_RAW'); 
def keep_track(t):
    n=t.GetNetname(); w=t.GetWidth(pcbnew.F_Cu)/MM if t.GetClass()=='PCB_VIA' else t.GetWidth()/MM
    if t.GetClass()=='PCB_VIA': return False
    if n.startswith('PH') and w>=1.0: return not (t.GetLayer()==pcbnew.F_Cu and max(t.GetStart().y,t.GetEnd().y)/MM>26)
    if 'OUT' in n and t.GetLayer()==pcbnew.F_Cu: return True
    return False
vias=[]
for t in list(b.GetTracks()):
    if t.GetClass()=='PCB_VIA':
        vias.append((t.GetNetname(),t.GetX()/MM,t.GetY()/MM))
    if not keep_track(t): b.Remove(t); gone.append(t)
for z in list(b.Zones()):
    nm=z.GetZoneName(); L=[b.GetLayerName(i) for i in z.GetLayerSet().CuStack()]
    inner=any(l.startswith('In') for l in L)
    if z.GetIsRuleArea():
        if nm.startswith('USB1'): continue
        b.Remove(z); gone.append(z); continue
    if inner or nm in ('GND bottom','GND top'): b.Remove(z); gone.append(z)
b.SetCopperLayerCount(6)
moved=0
for r,(x,y,s,ax) in mv.items():
    f=b.FindFootprintByReference(r)
    if (s=='B')!=f.IsFlipped(): f.Flip(f.GetPosition(),pcbnew.FLIP_DIRECTION_LEFT_RIGHT)
    ps=[p for p in f.Pads()]; a=[p for p in ps if p.GetNumber()=='1'][0]; c=[p for p in ps if p.GetNumber()=='2'][0]
    cur=math.degrees(math.atan2(c.GetY()-a.GetY(),c.GetX()-a.GetX()))
    f.SetOrientationDegrees(f.GetOrientationDegrees()-(ax-cur)); f.SetPosition(P(x,y)); moved+=1
    got=math.degrees(math.atan2(c.GetY()-a.GetY(),c.GetX()-a.GetX())); d=(got-ax+180)%360-180
    if abs(d)>.05: print('axis wrong',r,ax,got)
b.Save(sys.argv[3]); print('moved',moved,'tracks left',len(b.GetTracks()),'zones',len(b.Zones()),'layers',b.GetCopperLayerCount())
json.dump(vias,open('v12vias.json','w'))
