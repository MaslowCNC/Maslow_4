# net rules, links between supply pins and their capacitors, halos
SENSE={'SA1':('R113','R116'),'SB1':('R114','R117'),'SC1':('R115','R118'),'SA2':('R143','R146'),'SB2':('R144','R147'),'SC2':('R145','R148')}
NOISY=re.compile(r'^(G[HL][ABC][12].*|PH.*|BST.*|SW_NODE|VAC_CONTROL|U9_SYNC|IN[HL].*|CLKV|MOSIV|MISOV|USBD.*|SS_GATE|VIN_RAW)$')
def RULE(n):
    if n in SENSE: return 'A','S',1
    if re.match(r'^IS[ABC][12]$',n): return 'A','IS',1
    if n.startswith('PH'): return 'K','gate',2
    if re.match(r'^(G[HL][ABC][12]|BST[ABC])',n): return 'G','gate',2
    if n=='BST': return 'H','gate',2
    if re.match(r'^IN[HL]',n): return 'A','pwm',2
    if n in ('12V_GD',): return 'H','pow',0
    if n=='GD_REF': return 'T','pow',0
    if n=='USB5V': return 'D','pow',0
    if n in ('VIN_RAW','SS_GATE'): return 'K','pow',2
    if n in ('TEMP1','TEMP2','VBUS_SENSE','FB','COMP','RT','COMP_Z') or n.startswith(('ADC','Net-(U')): return 'A','an',1
    return 'A','sig',2 if NOISY.match(n) else 0
LINKS={'3V3':[{'pads':['C144.1','U20.1']},{'pads':['C140.1','U20.64']},{'pads':['C143.1','U20.48','C44.2']},{'pads':['C142.1','U20.32','C40.2']},{'pads':['C141.1','U20.16']},
  {'pads':['CN8.4','C21.1','U5.4','U4.4','CN5.4','C61.2','U2.4','CN7.4','C63.2','R179.1','U3.4','CN4.4','R45.2','R58.2'],'cls':'H','grp':'pow'}],
 '3V3A':[{'pads':['C146.1','U20.28','U20.29']}],
 'VCC':[{'pads':['C160.2','U2.5'],'cls':'C'},{'pads':['C161.2','U3.5'],'cls':'C'},{'pads':['C163.2','U5.5'],'cls':'C'},{'pads':['R171.1'],'cls':'U','grp':'sig'}],
 'GND':[]}
HALOS=[]
NECK={'G':('T',1.0),'K':('U',1.0),'C':('U',.8),'H':('T',1.2),'D':('N',1.6)}
KELVIN={'PHA1':'Q10','PHB1':'Q12','PHC1':'Q14','PHA2':'Q20','PHB2':'Q22','PHC2':'Q24'}
