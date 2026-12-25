"""JLCPCB order package from the board, in the formats of the previous order (jlcpcb/ at 500dc69c):
BOM  "Comment","Designator","Footprint","LCSC Part #","Quantity" one line per LCSC part number (JLCPCB warns when two lines match one part), from the
     footprints' own fields (synced from the schematic), skipping parts excluded from the BOM or DNP;
CPL  Designator,Mid X,Mid Y,Layer,Rotation = KiCad's position export (both sides, mm), with the angles as JLCPCB counts them
     (see TURNED below);
Gerbers with the board's plot settings + PTH/NPTH Excellon drill, zipped.
usage: gen_jlcpcb.py board.kicad_pcb out_dir   (run with KiCad's python; needs kicad-cli)"""
import sys, os, csv, glob, shutil, zipfile, subprocess, collections, pcbnew
board, out = sys.argv[1], sys.argv[2]
KC = '/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli'
os.makedirs(out, exist_ok=True); gdir = os.path.join(out, 'gerbers')
shutil.rmtree(gdir, ignore_errors=True); os.makedirs(gdir)
b = pcbnew.LoadBoard(board)
groups = collections.OrderedDict(); missing = []
for f in sorted(b.GetFootprints(), key=lambda f: (f.GetReference().rstrip('0123456789'), int(''.join(c for c in f.GetReference() if c.isdigit()) or 0))):
    if f.IsExcludedFromBOM() or (hasattr(f, 'IsDNP') and f.IsDNP()): continue
    ref = f.GetReference()
    lc = f.GetFieldText('Supplier Part') if f.HasField('Supplier Part') else (f.GetFieldText('LCSC') if f.HasField('LCSC') else '')
    if not lc: missing.append(ref)
    fp = f.GetFPID().GetLibItemName().wx_str() if hasattr(f.GetFPID().GetLibItemName(), 'wx_str') else str(f.GetFPID().GetLibItemName())
    key = lc or ('NO-LCSC', f.GetValue(), fp)
    groups.setdefault(key, []).append((ref, f.GetValue(), fp))
with open(os.path.join(out, 'UnifiedControlBoard_BOM_JLCPCB.csv'), 'w', newline='') as fh:
    w = csv.writer(fh, quoting=csv.QUOTE_ALL); w.writerow(['Comment', 'Designator', 'Footprint', 'LCSC Part #', 'Quantity'])
    for key, parts in groups.items():
        lc = key if isinstance(key, str) else ''
        # comment: the most specific value text in the group (longest, e.g. '100nF/50V' over '100nF'); footprint: the most common name
        val = max((v for _, v, _ in parts), key=lambda v: (len(v), v))
        fp = collections.Counter(p for _, _, p in parts).most_common(1)[0][0]
        w.writerow([val, ','.join(r for r, _, _ in parts), fp, lc, str(len(parts))])
pos = os.path.join(out, 'pos.csv')
subprocess.run([KC, 'pcb', 'export', 'pos', '--format', 'csv', '--units', 'mm', '--side', 'both', '-o', pos, board], check=True, capture_output=True)
rows = list(csv.DictReader(open(pos))); os.remove(pos)
# JLCPCB's angles are not KiCad's. On the bottom side theirs is 180 - KiCad's (they look at the board from below), and some
# parts lie turned in their library compared with our footprint: LCSC number -> extra degrees. Without this their preview
# shows the XT60, the bottom diodes and electrolytics reversed and the arm connectors askew (seen 2026-12-25; for v1.0 and
# v1.1 their staff turned the parts by hand). A new part type: compare its pin 1 in their preview (2D view), add it here if
# needed.
TURNED = {
    'C2286': 180,      # LED1
    'C123402': 180,    # Q30, SOT-89
    'C1235414': 270,   # U20, LQFP-64
    'C524806': 270,    # U9, SO-8 with pad
    'C2830323': 90,    # U7, LGA-8
    'C5271185': 90,    # CN10, Nano-Fit
}
# They place a part by the middle of its pads. Where our footprint's origin lies elsewhere, move the position there: the middle
# between the pads' centres, or between their outer edges, whichever puts the part on its pads in their preview.
MIDDLE = {
    'C5271185': 'centres',   # CN10, Nano-Fit: our origin is pin 1
    'C165230': 'centres',    # Q1, TO-252: 1.9 mm
    'C123402': 'edges',      # Q30, SOT-89: 0.3 mm
}
fps = {f.GetReference(): f for f in b.GetFootprints()}
def lcsc(f): return f.GetFieldText('Supplier Part') if f.HasField('Supplier Part') else (f.GetFieldText('LCSC') if f.HasField('LCSC') else '')
def jlc_place(r):
    f, x, y, a = fps[r['Ref']], float(r['PosX']), float(r['PosY']), float(r['Rot'])
    if lcsc(f) in MIDDLE:
        if MIDDLE[lcsc(f)] == 'edges':
            bb = [p.GetBoundingBox() for p in f.Pads() if p.GetNumber()]
            xs, ys = [v for q in bb for v in (q.GetLeft(), q.GetRight())], [v for q in bb for v in (q.GetTop(), q.GetBottom())]
        else:
            xs, ys = zip(*[(p.GetPosition().x, p.GetPosition().y) for p in f.Pads() if p.GetNumber()])
        x += pcbnew.ToMM(int((min(xs) + max(xs)) / 2 - f.GetPosition().x))
        y -= pcbnew.ToMM(int((min(ys) + max(ys)) / 2 - f.GetPosition().y))
    return x, y, (180 - a if r['Side'] == 'bottom' else a) + TURNED.get(lcsc(f), 0)
with open(os.path.join(out, 'UnifiedControlBoard_CPL_JLCPCB.csv'), 'w', newline='') as fh:
    w = csv.writer(fh); w.writerow(['Designator', 'Mid X', 'Mid Y', 'Layer', 'Rotation'])
    for r in rows:
        x, y, a = jlc_place(r)
        w.writerow([r['Ref'], f"{x:.4f}mm", f"{y:.4f}mm", r['Side'].capitalize(), f"{a % 360:.2f}"])
# every copper layer the board has (four on v1.0-v1.2, six on the six-layer version), then the outer layers
LAYERS = ','.join([b.GetLayerName(l) for l in b.GetEnabledLayers().CuStack()] + ['F.Paste', 'B.Paste', 'F.Silkscreen', 'B.Silkscreen', 'F.Mask', 'B.Mask', 'Edge.Cuts'])
subprocess.run([KC, 'pcb', 'export', 'gerbers', '--layers', LAYERS, '--subtract-soldermask', '--check-zones', '-o', gdir + '/', board], check=True, capture_output=True)
subprocess.run([KC, 'pcb', 'export', 'drill', '--format', 'excellon', '--excellon-separate-th', '--excellon-units', 'mm', '-o', gdir + '/', board], check=True, capture_output=True)
zg = os.path.join(out, 'UnifiedControlBoard_Gerbers.zip')
with zipfile.ZipFile(zg, 'w', zipfile.ZIP_DEFLATED) as z:
    for p in sorted(glob.glob(gdir + '/*')): z.write(p, os.path.basename(p))
with zipfile.ZipFile(os.path.join(out, 'UnifiedControlBoard_JLCPCB.zip'), 'w', zipfile.ZIP_DEFLATED) as z:
    for n in ('UnifiedControlBoard_Gerbers.zip', 'UnifiedControlBoard_BOM_JLCPCB.csv', 'UnifiedControlBoard_CPL_JLCPCB.csv'): z.write(os.path.join(out, n), n)
top = sum(1 for r in rows if r['Side'] == 'top'); bot = len(rows) - top
print(f'BOM: {len(groups)} lines, {sum(len(v) for v in groups.values())} parts, without LCSC: {missing}')
print(f'CPL: {len(rows)} parts ({top} top, {bot} bottom); gerbers: {len(os.listdir(gdir))} files')
