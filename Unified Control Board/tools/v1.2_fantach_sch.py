# v1.2_fantach_sch.py <board dir>: schematic half of the v1.2 vacuum-fan tach change (layout: tools/v1.2_fantach.py).
# Kept as the record; it asserts on the schematic it changes, so it does not run twice.
#  - CN10, the fan connector (was JST B3B-XH-2: 1 VAC_CONTROL, 2 VCC, 3 GND), becomes a Molex Nano-Fit 2x2 vertical header
#    (105310-1104, LCSC C5271185; mates with housing 105308-1204 and 105300 terminals): 1 VAC_CONTROL (PWM), 2 VCC
#    (36 V), 3 VAC_TACH, 4 GND.  The tach sits diagonally across from VCC, so no neighbouring pin carries 36 V to it.
#    A 2x2 Nano-Fit is smaller than the XH-3 it replaces, so it stays on the board tab cut for the XH-3.
#  - VAC_TACH goes to U20 pin 6, PF1 (until now a no-connect), on U20's west side between PF0 (no-connect) and NRST, far
#    from the sense inputs and on no OPAMP / COMP mux.  The firmware times its edges in the EXTI1 interrupt against
#    TIM2 (32-bit, unused) running free.  The timer pins on U20's digital side were the first choice (PB3 = TIM2_CH2),
#    but PD2 / PB3 / PB5 / PB9 are boxed in by R177, SPINDLE_BOOT0, U9_SYNC, INLC2 and DETECTORLED's copper with no
#    room for a track to turn or a via; PF1 leaves straight west.
#  - R179 10k (VAC_TACH to 3V3): the pull-up the fan's open-collector tach needs.  C166 1nF (VAC_TACH to GND): with
#    R179, a 10 us filter against PWM edges coupled in the cable and along the board.
#  - R180 1k (VAC_CONTROL to GND): holds the fan's PWM input low (0 %) while the G474 is in reset, in its bootloader or
#    unprogrammed; a fan's own pull-up would otherwise run it at full speed.  PB6 sources 3.3 mA into it when high.
import re, sys, uuid
D = sys.argv[1].rstrip("/") + "/"
U = lambda: str(uuid.uuid4())
ROOT_PATH = "/dfafd8b3-c553-40fe-89ed-f7586d7cf6a1"
KICAD_SYM = "/Applications/KiCad/KiCad.app/Contents/SharedSupport/symbols/Connector_Generic.kicad_sym"


def one(s, old, new):
    assert s.count(old) == 1, ("expected once", old[:80], s.count(old))
    return s.replace(old, new)


def balanced(s, i):
    depth = 0
    j = i
    while True:
        c = s[j]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                return s[i:j + 1]
        j += 1


def top_blocks(s, kind):
    for m in re.finditer(r"\n\t\(" + kind + r"\b", s):
        yield balanced(s, m.start() + 2)


def prop(name, value, x, y, hide=True, size="1.27", angle=0, justify=None):
    j = "\n\t\t\t\t(justify %s)" % justify if justify else ""
    h = "\t\t\t(hide yes)\n" if hide else ""
    return ('\t\t(property "%s" "%s"\n\t\t\t(at %s %s %s)\n%s\t\t\t(show_name no)\n\t\t\t(do_not_autoplace no)\n'
            '\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size %s %s)\n\t\t\t\t)%s\n\t\t\t)\n\t\t)\n') % (name, value, x, y, angle, h, size, size, j)


def symbol(lib_id, x, y, ref, value, props, pins, sym_uuid=None, unit=1, body_style=1, ref_at=None, val_at=None, show_value=True):
    sym_uuid = sym_uuid or U()
    rx, ry = ref_at or (x + 2.54, y - 1.27)
    vx, vy = val_at or (x + 2.54, y + 1.27)
    hide_ref = ref.startswith("#")
    t = '\t(symbol\n\t\t(lib_id "%s")\n\t\t(at %s %s 0)\n\t\t(unit %d)\n\t\t(body_style %d)\n\t\t(exclude_from_sim no)\n' \
        '\t\t(in_bom %s)\n\t\t(on_board %s)\n\t\t(in_pos_files %s)\n\t\t(dnp no)\n\t\t(uuid "%s")\n' % (
            lib_id, x, y, unit, body_style, "no" if hide_ref else "yes", "no" if hide_ref else "yes", "no" if hide_ref else "yes", sym_uuid)
    t += prop("Reference", ref, rx, ry, hide=hide_ref, justify=None if hide_ref else "left")
    t += prop("Value", value, vx, vy, hide=not show_value, justify=None if hide_ref else "left")
    for k, v in props:
        t += prop(k, v, x, y)
    for num, pu in pins:
        t += '\t\t(pin "%s"\n\t\t\t(uuid "%s")\n\t\t)\n' % (num, pu)
    t += '\t\t(instances\n\t\t\t(project "Unified Control Board"\n\t\t\t\t(path "%s"\n\t\t\t\t\t(reference "%s")\n' \
         '\t\t\t\t\t(unit %d)\n\t\t\t\t)\n\t\t\t)\n\t\t)\n\t)\n' % (ROOT_PATH, ref, unit)
    return t, sym_uuid


def glabel(name, x, y, angle, shape="input", size="1.5748"):
    justify = {0: "left", 180: "right", 90: "left", 270: "right"}[angle]
    return ('\t(global_label "%s"\n\t\t(shape %s)\n\t\t(at %s %s %d)\n\t\t(effects\n\t\t\t(font\n\t\t\t\t(size %s %s)\n\t\t\t)\n'
            '\t\t\t(justify %s)\n\t\t)\n\t\t(uuid "%s")\n\t\t(property "Intersheetrefs" "${INTERSHEET_REFS}"\n\t\t\t(at %s %s 0)\n'
            '\t\t\t(hide yes)\n\t\t\t(show_name no)\n\t\t\t(do_not_autoplace no)\n\t\t\t(effects\n\t\t\t\t(font\n\t\t\t\t\t(size 1.27 1.27)\n'
            '\t\t\t\t)\n\t\t\t)\n\t\t)\n\t)\n') % (name, shape, x, y, angle, size, size, justify, U(), x, y)


# ---------------------------------------------------------------- root sheet
p = D + "Unified Control Board.kicad_sch"
r = open(p, encoding="utf-8").read()
spin = open(D + "Spindle Drive.kicad_sch", encoding="utf-8").read()

# 1. library symbols: KiCad's 2x2 connector, and Device:R (the root sheet has none yet; same as the Spindle Drive sheet's)
assert '(symbol "Connector_Generic:Conn_02x02_Odd_Even"' not in r and '(symbol "Device:R"' not in r
lib = open(KICAD_SYM, encoding="utf-8").read()
conn = balanced(lib, lib.index('(symbol "Conn_02x02_Odd_Even"'))
conn = conn.replace('(symbol "Conn_02x02_Odd_Even"', '(symbol "Connector_Generic:Conn_02x02_Odd_Even"', 1)
dev_r = balanced(spin, spin.index('(symbol "Device:R"'))
r = one(r, "(lib_symbols\n", "(lib_symbols\n\t\t" + conn.replace("\n", "\n\t") + "\n\t\t" + dev_r + "\n")

# 2. CN10: same symbol UUID (the board footprint stays linked), new part, four pins
old = [b for b in top_blocks(r, "symbol") if '(reference "CN10")' in b]
assert len(old) == 1 and '(lib_id "ProPrj_Dri-easyedapro:B3B-XH-2 (LF)(SN)")' in old[0] and "(at 732.79 38.1 0)" in old[0]
pin_uuid = dict(re.findall(r'\(pin "(\d)"\s*\(uuid "([^"]+)"\)', old[0]))
cn10_uuid = re.search(r'\(uuid "([^"]+)"\)', old[0]).group(1)
new_cn10, _ = symbol("Connector_Generic:Conn_02x02_Odd_Even", 731.52, 35.56, "CN10", "105310-1104", [
    ("Footprint", "Connector_Molex:Molex_Nano-Fit_105310-xx04_2x02_P2.50mm_Vertical"),
    ("Datasheet", "https://www.molex.com/pdm_docs/sd/1053101104_sd.pdf"),
    ("Description", "Vacuum fan: 1 PWM (VAC_CONTROL), 2 VCC 36 V, 3 tach (VAC_TACH), 4 GND. Plug: housing 105308-1204, terminals 105300"),
    ("MPN", "105310-1104"), ("Manufacturer", "Molex"), ("Supplier Part", "C5271185"), ("Supplier", "LCSC")],
    [("1", pin_uuid["1"]), ("2", pin_uuid["2"]), ("3", pin_uuid["3"]), ("4", U())], sym_uuid=cn10_uuid,
    ref_at=(729.0, 31.75), val_at=(729.0, 41.91))
r = one(r, old[0], new_cn10.strip("\t").rstrip("\n"))

# 3. labels and GND on the new pin ends: 1 (726.44, 35.56) VAC_CONTROL (stays), 3 (726.44, 38.1) VAC_TACH (new),
#    2 (739.14, 35.56) VCC (moved from pin 3's old place), 4 (739.14, 38.1) GND (#PWR99 moved from (726.44, 40.64))
vcc = [b for b in top_blocks(r, "global_label") if b.startswith('(global_label "VCC"') and "(at 726.44 38.1 180)" in b]
assert len(vcc) == 1
r = one(r, vcc[0], vcc[0].replace("(at 726.44 38.1 180)", "(at 739.14 35.56 0)").replace("(justify right)", "(justify left)")
        .replace("(at 726.44 38.1 0)", "(at 739.14 35.56 0)"))
gnd = [b for b in top_blocks(r, "symbol") if '(reference "#PWR99")' in b]
assert len(gnd) == 1 and "(at 726.44 40.64 0)" in gnd[0]
r = one(r, gnd[0], gnd[0].replace("726.44 40.64", "739.14 38.1").replace("726.44 46.99", "739.14 44.45"))

# 4. R179, C166, R180 below CN10, each pin end on a label or a power symbol
pwr = max(int(x) for x in re.findall(r'"#PWR(\d+)"', r + spin))
new = [glabel("VAC_TACH", 726.44, 38.1, 180)]


def power(lib_id, value, x, y):
    global pwr
    pwr += 1
    t, _ = symbol(lib_id, x, y, "#PWR%d" % pwr, value, [("Footprint", ""), ("Datasheet", ""), ("Description", "")],
                  [("1", U())], unit=1 if lib_id != "3V3" else 0, body_style=0, ref_at=(x, y),
                  val_at=(x, y - 3.81) if lib_id == "3V3" else (x, y + 6.35))
    return t


parts = {}
for ref, val, lib_id, fp, mpn, lcsc, x, top, bottom in (
        ("R179", "10k", "Device:R", "Resistor_SMD:R_0402_1005Metric", "0402WGF1002TCE", "C25744", 701.04, ("3V3",), ("VAC_TACH",)),
        ("C166", "1nF", "Device:C", "Capacitor_SMD:C_0402_1005Metric", "0402B102K500NT", "C1523", 716.28, ("VAC_TACH",), ("GND",)),
        ("R180", "1k", "Device:R", "Resistor_SMD:R_0402_1005Metric", "0402WGF1001TCE", "C11702", 731.52, ("VAC_CONTROL",), ("GND",))):
    y = 58.42
    t, su = symbol(lib_id, x, y, ref, val, [("Footprint", fp), ("Datasheet", ""), ("Description", ""), ("MPN", mpn),
                                            ("Supplier Part", lcsc), ("Supplier", "LCSC")], [("1", U()), ("2", U())])
    parts[ref] = su
    new.append(t)
    for (name,), py in ((top, y - 3.81), (bottom, y + 3.81)):
        if name == "3V3":
            new.append(power("3V3", "3V3", x, py))
        elif name == "GND":
            new.append(power("ProPrj_Dri-easyedapro:Ground-GND", "GND", x, py))
        else:
            new.append(glabel(name, x, py, 0))
new.append('\t(text "Fan tach: R179 pulls the open-collector tach up, C166 filters it (10 us).\\n'
           'R180 holds PWM low (fan at 0 %%) while the G474 is in reset or its bootloader."\n'
           '\t\t(exclude_from_sim no)\n\t\t(at 698.5 72.39 0)\n\t\t(effects\n\t\t\t(font\n\t\t\t\t(size 1.5748 1.5748)\n\t\t\t)\n'
           '\t\t\t(justify left bottom)\n\t\t)\n\t\t(uuid "%s")\n\t)\n' % U())
i = r.index("\n\t(global_label ")
r = r[:i + 1] + "".join(new) + r[i + 1:]
open(p, "w", encoding="utf-8").write(r)

# ---------------------------------------------------------------- Spindle Drive sheet: U20 pin 6 (PF1) gets VAC_TACH
p = D + "Spindle Drive.kicad_sch"
s = spin
nc = re.findall(r'\t\(no_connect\n\t\t\(at 83\.82 124\.46\)\n\t\t\(uuid "[^"]+"\)\n\t\)\n', s)
assert len(nc) == 1, ("no_connect on PF1 expected", len(nc))
s = s.replace(nc[0], "")
i = s.index("\n\t(global_label ")
s = s[:i + 1] + glabel("VAC_TACH", 83.82, 124.46, 180, size="1.27") + s[i + 1:]
open(p, "w", encoding="utf-8").write(s)
print("schematic edited: CN10 -> 105310-1104 (uuid %s), VAC_TACH on U20 PF1, %s" % (
    cn10_uuid, ", ".join("%s %s" % kv for kv in parts.items())))
