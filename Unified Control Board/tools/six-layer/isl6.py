# isl6.py board net[,net...] : pieces of copper fill that no copper joins to the rest of their net, on every layer (KiCad Python)
import pcbnew,sys,os
sys.path.insert(0,os.path.join(os.path.dirname(os.path.abspath(__file__)),'..'))
from gndislands import cut_off_islands
b=pcbnew.LoadBoard(sys.argv[1])
for n in sys.argv[2].split(','):
    o,isl,anch=cut_off_islands(b,n,None); print('%-8s %3d pieces of fill, %d cut off'%(n,len(isl),len(o)))
    for x in o: print('   ',x['key'][0],b.GetLayerName(x['layer']),'%.2f mm2'%x['area'],'x %.1f..%.1f y %.1f..%.1f'%(x['bbox'][0],x['bbox'][2],x['bbox'][1],x['bbox'][3]),x['pads'] or 'no pads')
