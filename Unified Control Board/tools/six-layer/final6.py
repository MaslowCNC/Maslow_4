# final6.py in.kicad_pcb out.kicad_pcb : the six-layer stack (JLC06161H-3313, jlcpcb.com/impedance), filled and capped vias, the title block of v1.3
import sys,re
s=open(sys.argv[1]).read()
cu=lambda n,t:'\t\t\t(layer "%s"\n\t\t\t\t(type "copper")\n\t\t\t\t(thickness %s)\n\t\t\t)\n'%(n,t)
di=lambda k,ty,t,m,e:'\t\t\t(layer "dielectric %d"\n\t\t\t\t(type "%s")\n\t\t\t\t(thickness %s)\n\t\t\t\t(material "%s")\n\t\t\t\t(epsilon_r %s)\n\t\t\t\t(loss_tangent 0.02)\n\t\t\t)\n'%(k,ty,t,m,e)
ot=lambda n,ty,x='':'\t\t\t(layer "%s"\n\t\t\t\t(type "%s")\n%s\t\t\t)\n'%(n,ty,x)
mask='\t\t\t\t(color "Green")\n\t\t\t\t(thickness 0.01)\n'
st='\t\t(stackup\n'+ot('F.SilkS','Top Silk Screen')+ot('F.Paste','Top Solder Paste')+ot('F.Mask','Top Solder Mask',mask)+cu('F.Cu',0.035)+di(1,'prepreg',0.0994,'3313',4.1)+cu('In1.Cu',0.0152)+di(2,'core',0.55,'FR4',4.6)+cu('In2.Cu',0.0152)+di(3,'prepreg',0.1088,'2116',4.16)+cu('In3.Cu',0.0152)+di(4,'core',0.55,'FR4',4.6)+cu('In4.Cu',0.0152)+di(5,'prepreg',0.0994,'3313',4.1)+cu('B.Cu',0.035)+ot('B.Mask','Bottom Solder Mask',mask)+ot('B.Paste','Bottom Solder Paste')+ot('B.SilkS','Bottom Silk Screen')+'\t\t\t(copper_finish "ENIG")\n\t\t\t(dielectric_constraints no)\n\t\t)\n'
assert '(stackup' not in s
s=s.replace('(setup\n','(setup\n'+st,1)
for k in('capping','filling'):
    assert s.count('(%s no)'%k)>=1; s=s.replace('\t\t(%s no)'%k,'\t\t(%s yes)'%k,1)
for o,n in(('(rev "1.2")','(rev "1.3")'),('(date "2026-11-21")','(date "2026-12-25")')):
    assert s.count(o)==1; s=s.replace(o,n)
open(sys.argv[2],'w').write(s)
