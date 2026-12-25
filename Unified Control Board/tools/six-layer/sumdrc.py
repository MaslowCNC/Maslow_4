import json,sys
d=json.load(open(sys.argv[1])); from collections import Counter
v=d['violations']; c=Counter((x['severity'],x['type']) for x in v)
for k in sorted(c): print(k[0],k[1],c[k],end=' ; ')
print('\nunconnected',len(d.get('unconnected_items',[])),'parity',len(d.get('schematic_parity',[])))
show=[x for x in v if x['severity']=='error' or x['type'] in sys.argv[2:]]
for x in show[:int(40)]:
    print('-',x['type'],x['description'][:110],'|',' || '.join(i['description'][:70]+f" @{i['pos']['x']:.2f},{i['pos']['y']:.2f}" for i in x['items'][:2]))
