# v1.2_motor_room_sch.py <board dir>: schematic half of the v1.2 "room for the front motors" change (layout:
# tools/v1.2_motor_room.py).  Kept as the record; it asserts on the state it changes, so it does not run twice.
#  - USB1, the USB-C socket, was a side-entry KH-TYPE-C-16P at the board's edge, in the front-left motor's path.  It
#    becomes an upright G-Switch GT-USB-7051A (LCSC C2843970, 10.5 mm tall), which needs no board edge.  Same 16 pins,
#    same nets: only the symbol's fields change.
#  - its footprint is KiCad's Connector_USB:USB_C_Receptacle_G-Switch_GT-USB-7051x (checked against the maker's drawing),
#    copied into MaslowMerged.pretty with the four shell legs, all "SH" there, numbered 1-4 as the symbol has them.
#  - KiCad has no 3D model for it, so a plain one (shell, tongue, legs) is written into EASYEDA_MODELS.
import math, sys
D = sys.argv[1].rstrip("/") + "/"
KFP = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/footprints/Connector_USB.pretty/"
NAME = "USB_C_Receptacle_G-Switch_GT-USB-7051A"

# ---------------------------------------------------------------- the footprint
f = open(KFP + "USB_C_Receptacle_G-Switch_GT-USB-7051x.kicad_mod", encoding="utf-8").read()
assert f.count('(pad "SH"') == 4 and f.count("USB_C_Receptacle_G-Switch_GT-USB-7051x\"") == 2
f = f.replace("USB_C_Receptacle_G-Switch_GT-USB-7051x\"", NAME + "\"")
for k in "1234":
    f = f.replace('(pad "SH"', '(pad "%s"' % k, 1)
a = "${KICAD10_3DMODEL_DIR}/Connector_USB.3dshapes/USB_C_Receptacle_G-Switch_GT-USB-7051x.step"
assert f.count(a) == 1
f = f.replace(a, "${KIPRJMOD}/EASYEDA_MODELS/" + NAME + ".wrl")
open(D + "MaslowMerged.pretty/" + NAME + ".kicad_mod", "w", encoding="utf-8").write(f)

# ---------------------------------------------------------------- its 3D model (mm here; KiCad reads VRML in 0.1 inch)
def slot(r, n=10):
    """outline of the shell's shape: half circles of radius r round (-2.89, 0) and (2.89, 0)"""
    q = [(2.89 + r * math.sin(math.pi * i / n), -r * math.cos(math.pi * i / n)) for i in range(n + 1)]
    return q + [(-x, -y) for x, y in q]


def box(w, h, x=0.0, y=0.0):
    return [(x - w / 2, y - h / 2), (x + w / 2, y - h / 2), (x + w / 2, y + h / 2), (x - w / 2, y + h / 2)]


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


out, inn, TOP, FLOOR = slot(1.58), slot(1.28), 10.5, 4.0            # 8.94 x 3.16 outside, 8.34 x 2.56 inside
rim = [[(*a, TOP), (*b, TOP), (*d, TOP), (*c, TOP)] for a, b, c, d in zip(out, out[1:] + out[:1], inn, inn[1:] + inn[:1])]
steel = walls(out, 0.3, TOP) + walls(inn, FLOOR, TOP) + rim
for x in (-2.4, 2.4):
    for y in (-2.15, 2.15):
        steel += solid(box(0.8, 0.3, x, y), -1.2, 1.2) + solid(box(0.8, 0.75, x, y * 0.86), 1.2, 1.5)
black = [[(*p, FLOOR) for p in inn]] + solid(box(6.69, 0.7), FLOOR, 9.7) + solid(box(8.3, 3.0), 0.0, 0.8)
open(D + "EASYEDA_MODELS/" + NAME + ".wrl", "w", encoding="utf-8").write(
    "#VRML V2.0 utf8\n# " + NAME + ": plain model written by tools/v1.2_motor_room_sch.py\n" + shape("0.78 0.78 0.80", steel) + shape("0.12 0.12 0.12", black))

# ---------------------------------------------------------------- the symbol's fields
p = D + "Unified Control Board.kicad_sch"
s = open(p, encoding="utf-8").read()
i = s.index('(uuid "a89b5ce9-8275-4d84-8c77-96c2e5ffbde5")')
j = s.index('\n\t(symbol\n', i)
b = s[i:j]
assert '(property "Reference" "USB1"' in b
for name, old, new in (
        ("Value", "KH-TYPE-C-16P", "GT-USB-7051A"),
        ("Footprint", "MaslowMerged:USB-C-SMD_KH-TYPE-C-16P", "MaslowMerged:" + NAME),
        ("Datasheet", "", "https://datasheet.lcsc.com/lcsc/2108072030_G-Switch-GT-USB-7051A_C2843970.pdf"),
        ("Description", "USB-C 2.0 socket, 16 pins, upright (plug goes in from above), 10.5 mm tall", None),
        ("MPN", "KH-TYPE-C-16P", "GT-USB-7051A"),
        ("Manufacturer", "kinghelm(金航标)", "G-Switch"),
        ("Supplier Part", "C709357", "C2843970")):
    if new is None:
        old, new = "", old
    a = '(property "%s" "%s"' % (name, old)
    assert b.count(a) == 1, (name, b.count(a))
    b = b.replace(a, '(property "%s" "%s"' % (name, new))
s = s[:i] + b + s[j:]
open(p, "w", encoding="utf-8").write(s)
print("USB1 -> GT-USB-7051A (C2843970), footprint MaslowMerged:" + NAME)
