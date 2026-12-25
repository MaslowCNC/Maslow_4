# v1.2_mr30_sch.py <board dir>: schematic half of the v1.2 change of the spindle motor connectors to Amass MR30 (layout:
# tools/v1.2_mr30.py).  Kept as the record; it asserts on the state it changes, so it does not run twice.
#  - CN9 and CN11, the spindle motors' connectors, were JST B3B-XH-2 (3 A per contact).  They become Amass MR30PB-M,
#    upright board part, 3 pins at 3.5 mm (LCSC C30170185; the wire plug is MR30-FB, LCSC C99875).  Pins 1, 2, 3 stay
#    phases A, B, C on both, so the netlist does not change.
#  - KiCad has only the right-angle MR30PW, so the footprint is ours, from Amass's catalogue (February 2026, p. 12).  The
#    drawing gives no hole size for the upright part: the legs measure 1.6 mm in it, and 1.8 mm holes in 2.5 mm pads are
#    an estimate.  Amass's sheet for the right-angle part asks for 1.7 mm.  CHECK A SAMPLE BEFORE ORDERING THE BOARD.
#  - The part looks the same turned round, so the silkscreen shows its key (the narrow neck between pins 1 and 2) and a dot
#    at pin 1.
#  - A plain 3D model is written into EASYEDA_MODELS.
#  - The symbol becomes KiCad's generic 3-pin connector, with its pin ends where the old ones were.
import math, re, sys, uuid
D = sys.argv[1].rstrip("/") + "/"
U = lambda: str(uuid.uuid4())
ROOT_PATH = "/dfafd8b3-c553-40fe-89ed-f7586d7cf6a1"
KICAD_SYM = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols/Connector_Generic.kicad_sym"
NAME = "CONN-TH_MR30PB-M"
CATALOGUE = "https://www.china-amass.com/public/upload/20260207/7fa24f5a6f35ec66c7a115c07a34ab06.pdf"
PITCH, HOLE, PAD = 3.5, 1.8, 2.5

# ---------------------------------------------------------------- the footprint, seen from the side the plug goes in
def slot(layer, r, w):
    """outline round half circles about (-3.3, 0) and (3.3, 0): the collar is 11.9 x 5.3"""
    s = '(stroke (width %g) (type solid)) (layer "%s")' % (w, layer)
    return ["(fp_line (start -3.3 %g) (end 3.3 %g) %s)" % (y, y, s) for y in (-r, r)] + [
        "(fp_arc (start -3.3 %g) (mid %g 0) (end -3.3 %g) %s)" % (r, -3.3 - r, -r, s),
        "(fp_arc (start 3.3 %g) (mid %g 0) (end 3.3 %g) %s)" % (-r, 3.3 + r, r, s)]


text = '(effects (font (size 1 1) (thickness 0.15)))'
lines = ['(property "Reference" "REF**" (at 0 -3.9 0) (layer "F.SilkS") %s)' % text, '(property "Value" "%s" (at 0 3.9 0) (layer "F.Fab") %s)' % (NAME, text)]
lines += slot("F.SilkS", 2.76, 0.12) + slot("F.Fab", 2.65, 0.1) + slot("F.CrtYd", 2.8, 0.05)
for y in (-1, 1):                                    # the key, and the dot at pin 1
    lines.append('(fp_line (start %g %g) (end %g %g) (stroke (width 0.15) (type solid)) (layer "F.SilkS"))' % (-PITCH / 2, 2.76 * y, -PITCH / 2, 1.0 * y))
    lines.append('(fp_line (start %g %g) (end %g %g) (stroke (width 0.1) (type solid)) (layer "F.Fab"))' % (-PITCH / 2, 2.65 * y, -PITCH / 2, 0.75 * y))
lines.append('(fp_circle (center -5.7 2.4) (end -5.45 2.4) (stroke (width 0) (type solid)) (fill yes) (layer "F.SilkS"))')
for n in (1, 2, 3):
    lines.append('(pad "%d" thru_hole circle (at %g 0) (size %g %g) (drill %g) (layers "*.Cu" "*.Mask"))' % (n, PITCH * (n - 2), PAD, PAD, HOLE))
open(D + "MaslowMerged.pretty/" + NAME + ".kicad_mod", "w", encoding="utf-8").write(
    '(footprint "%s"\n\t(version 20241229)\n\t(generator "v1.2_mr30_sch.py")\n\t(layer "F.Cu")\n'
    '\t(descr "Amass MR30PB-M, upright 3-pin board connector, 3.5 mm pitch, 10.4 mm tall, collar 11.9 x 5.3 mm, legs 3.0 mm. Catalogue Feb 2026 p. 12, %s. '
    'Holes 1.80 +0.20/-0.00 mm, as the datasheet of C30170185 (MR30APB, 2021V1) asks")\n\t(tags "Amass MR30 MR30PB-M 3 pin motor")\n\t(attr through_hole)\n\t%s\n\t(embedded_fonts no)\n'
    '\t(model "${KIPRJMOD}/EASYEDA_MODELS/%s.wrl" (offset (xyz 0 0 0)) (scale (xyz 1 1 1)) (rotate (xyz 0 0 0)))\n)\n' % (NAME, CATALOGUE, "\n\t".join(lines), NAME))

# ---------------------------------------------------------------- its 3D model (mm here; KiCad reads VRML in 0.1 inch)
def rounded(length, width, n=12):
    r, c = width / 2, length / 2 - width / 2
    q = [(c + r * math.sin(math.pi * i / n), -r * math.cos(math.pi * i / n)) for i in range(n + 1)]
    return q + [(-x, -y) for x, y in q]


def disc(x, d, n=20):
    return [(x + d / 2 * math.cos(2 * math.pi * i / n), d / 2 * math.sin(2 * math.pi * i / n)) for i in range(n)]


def shape(colour, faces):
    pts, idx = [], []
    for q in faces:
        idx.append(",".join(str(len(pts) + i) for i in range(len(q))) + ",-1")
        pts += ["%.4f %.4f %.4f" % tuple(v / 2.54 for v in p) for p in q]
    return ("Shape {\n  appearance Appearance { material Material { diffuseColor %s specularColor 0.4 0.4 0.4 ambientIntensity 0.6 shininess 0.4 } }\n"
            "  geometry IndexedFaceSet { ccw TRUE solid FALSE\n    coord Coordinate { point [ %s ] }\n    coordIndex [ %s ] }\n}\n") % (colour, ", ".join(pts), ",".join(idx))


def walls(q, z0, z1):
    return [[(*a, z0), (*b, z0), (*b, z1), (*a, z1)] for a, b in zip(q, q[1:] + q[:1])]


def solid(q, z0, z1):
    return walls(q, z0, z1) + [[(*p, z1) for p in q], [(*p, z0) for p in reversed(q)]]


def half_out(x):                                     # half width of the body (11.5 x 4.75) at x
    r, c = 2.375, 5.75 - 2.375
    return math.sqrt(max(0.0, r * r - max(0.0, abs(x) - c) ** 2))


def half_in(x):                                      # and of the socket: round pin 1, a neck, then round pins 2 and 3
    r = 1.75
    lobe = math.sqrt(max(0.0, r * r - (x + PITCH) ** 2)) if abs(x + PITCH) <= r else 0.0
    rest = r if 0 <= x <= PITCH else math.sqrt(max(0.0, r * r - min((x - 0) ** 2, (x - PITCH) ** 2))) if -r <= x <= PITCH + r else 0.0
    return max(lobe, rest, 0.75 if -PITCH < x < 0 else 0.0)


TOP, FLOOR = 10.4, 4.4
xs = sorted({round(-5.75 + 11.5 * i / 92, 4) for i in range(93)} | {-5.25, 5.25})
rim, inner = [], []
for x0, x1 in zip(xs, xs[1:]):
    for s in (1, -1):
        rim.append([(x0, s * half_in(x0), TOP), (x1, s * half_in(x1), TOP), (x1, s * half_out(x1), TOP), (x0, s * half_out(x0), TOP)][::s])
        if -5.25 <= x0 and x1 <= 5.25:
            inner.append([(x0, s * half_in(x0), FLOOR), (x1, s * half_in(x1), FLOOR), (x1, s * half_in(x1), TOP), (x0, s * half_in(x0), TOP)][::s])
    if -5.25 <= x0 and x1 <= 5.25:
        inner.append([(x0, -half_in(x0), FLOOR), (x1, -half_in(x1), FLOOR), (x1, half_in(x1), FLOOR), (x0, half_in(x0), FLOOR)])
yellow = solid(rounded(10.45, 3.55), 0, 1.4) + solid(rounded(11.9, 5.3), 1.4, 1.9) + solid(rounded(10.25, 3.4), 1.9, 2.95)
yellow += walls(rounded(11.5, 4.75), 2.95, TOP) + [[(*p, 2.95) for p in reversed(rounded(11.5, 4.75))]] + rim + inner
gold = []
for n in (-1, 0, 1):
    gold += solid(disc(PITCH * n, 1.6), -3.0, 0.0) + solid(disc(PITCH * n, 2.0), FLOOR, 9.9)
open(D + "EASYEDA_MODELS/" + NAME + ".wrl", "w", encoding="utf-8").write(
    "#VRML V2.0 utf8\n# " + NAME + ": plain model written by tools/v1.2_mr30_sch.py\n" + shape("0.93 0.74 0.10", yellow) + shape("0.83 0.69 0.35", gold))

# ---------------------------------------------------------------- the symbols
OLD = "ProPrj_Dri-easyedapro:B3B-XH-2 (LF)(SN)"
NEW = "Connector_Generic:Conn_01x03"


def balanced(s, i):
    depth, j = 0, i
    while True:
        depth += (s[j] == "(") - (s[j] == ")")
        if depth == 0:
            return s[i:j + 1]
        j += 1


def prop(name, value, x, y, hide=True, size="1.27", justify=None):
    j = "\n\t\t\t\t(justify %s)" % justify if justify else ""
    h = "\t\t\t(hide yes)\n" if hide else ""
    return ('\t\t(property "%s" "%s"\n\t\t\t(at %s %s 0)\n%s\t\t\t(show_name no)\n\t\t\t(do_not_autoplace no)\n'
            '\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size %s %s)\n\t\t\t\t)%s\n\t\t\t)\n\t\t)\n') % (name, value, x, y, h, size, size, j)


p = D + "Unified Control Board.kicad_sch"
s = open(p, encoding="utf-8").read()
assert s.count('(lib_id "%s")' % OLD) == 2 and '(symbol "%s"' % NEW not in s, "not the schematic this applies to"
lib = open(KICAD_SYM, encoding="utf-8").read()
conn = balanced(lib, lib.index('(symbol "Conn_01x03"')).replace('(symbol "Conn_01x03"', '(symbol "%s"' % NEW, 1)
old = balanced(s, s.index('(symbol "%s"' % OLD))
s = s.replace("\t\t" + old + "\n", "", 1)            # CN10 left it in v1.2's fan change; CN9 and CN11 were the last to use it
assert s.count("(lib_symbols\n") == 1
s = s.replace("(lib_symbols\n", "(lib_symbols\n\t\t" + conn.replace("\n", "\n\t") + "\n", 1)
for ref, motor in (("CN9", 1), ("CN11", 2)):
    i = next(m.start() + 2 for m in re.finditer(r"\n\t\(symbol\n", s) if '(reference "%s")' % ref in balanced(s, m.start() + 2))
    was = balanced(s, i)
    assert '(lib_id "%s")' % OLD in was
    x, y = (float(v) for v in re.search(r"\(at (\S+) (\S+) 0\)", was).groups())
    pins = dict(re.findall(r'\(pin "(\d)"\s*\(uuid "([^"]+)"\)', was))
    assert sorted(pins) == ["1", "2", "3"]
    x = round(x - 1.27, 4)                           # its pins reach 5.08 to the left, the old symbol's 6.35: same pin ends
    t = '(symbol\n\t\t(lib_id "%s")\n\t\t(at %g %g 0)\n\t\t(unit 1)\n\t\t(body_style 1)\n\t\t(exclude_from_sim no)\n\t\t(in_bom yes)\n\t\t(on_board yes)\n' \
        '\t\t(in_pos_files yes)\n\t\t(dnp no)\n\t\t(uuid "%s")\n' % (NEW, x, y, re.search(r'\(uuid "([^"]+)"\)', was).group(1))
    t += prop("Reference", ref, x - 2.54, y - 5.08, hide=False, size="1.5748", justify="left bottom")
    t += prop("Value", "MR30PB-M", x - 2.54, y + 7.62, hide=False, size="1.5748", justify="left bottom")
    for k, v in (("Footprint", "MaslowMerged:" + NAME), ("Datasheet", CATALOGUE),
                 ("Description", "Spindle motor %d: 1 phase A, 2 phase B, 3 phase C. Plug on the motor: Amass MR30-FB (C99875)" % motor),
                 ("MPN", "MR30PB-M30.A.G.Y"), ("Manufacturer", "Amass"), ("Supplier Part", "C30170185"), ("Supplier", "LCSC")):
        t += prop(k, v, x, y)
    for n in "123":
        t += '\t\t(pin "%s"\n\t\t\t(uuid "%s")\n\t\t)\n' % (n, pins[n])
    t += '\t\t(instances\n\t\t\t(project "Unified Control Board"\n\t\t\t\t(path "%s"\n\t\t\t\t\t(reference "%s")\n\t\t\t\t\t(unit 1)\n\t\t\t\t)\n\t\t\t)\n\t\t)\n\t)' % (ROOT_PATH, ref)
    s = s[:i] + t + s[i + len(was):]
    print("%s -> MR30PB-M30.A.G.Y (C30170185), spindle motor %d" % (ref, motor))
open(p, "w", encoding="utf-8").write(s)
