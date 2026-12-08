# v1.2_schematic.py <board dir>: the Unified Control Board 36V v1.2 schematic change, applied to v1.1 (branch
# 36V-board-v1.1, commit 94d0de994).  Kept as the record; it asserts on v1.1's schematic, so it does not run twice.
#  - The XY <-> G474 link moves from USART2 (PA2 TX / PA3 RX) to USART1 (PA9 TX / PA10 RX, AF7):
#    BoardCOM1 (G474 TX -> ESP32-S3 IO16, U8 pin 9) goes from U20 pin 14 (PA2) to pin 43 (PA9),
#    BoardCOM2 (ESP32-S3 IO15, U8 pin 8 -> G474 RX) goes from U20 pin 17 (PA3) to pin 44 (PA10).
#    PA2 is OPAMP1's VOUT pad and sits beside PA1 (ISA1, motor 1 phase A's sense input); PA3 is one of OPAMP1's and
#    OPAMP5's inputs and COMP2's alternate input.  PA9/PA10 are no-connects on v1.1; PA2/PA3 become no-connects.
#    Both nets keep their only other node (U8).
#  - title block rev 1.2.
import re, sys, uuid
D = sys.argv[1].rstrip("/") + "/"
U = lambda: str(uuid.uuid4())


def one(s, old, new):
    assert s.count(old) == 1, ("expected once", old[:80], s.count(old))
    return s.replace(old, new)


def move_label(s, name, x0, y0, x1, y1):
    pat = re.compile(r'\t\(global_label "%s"\n\t\t\(shape \w+\)\n\t\t\(at %s %s \d+\).*?\n\t\)\n' % (re.escape(name), re.escape(x0), re.escape(y0)), re.S)
    found = pat.findall(s)
    assert len(found) == 1, (name, x0, y0, len(found))
    blk = found[0]
    return s.replace(blk, blk.replace("(at %s %s " % (x0, y0), "(at %s %s " % (x1, y1)))


def no_connect_at(s, x, y):
    pat = re.compile(r'\t\(no_connect\n\t\t\(at %s %s\)\n\t\t\(uuid "[^"]+"\)\n\t\)\n' % (re.escape(x), re.escape(y)))
    return pat.findall(s)


def no_connect(x, y):
    return '\t(no_connect\n\t\t(at %s %s)\n\t\t(uuid "%s")\n\t)\n' % (x, y, U())


# ---------------------------------------------------------------- Spindle Drive sheet (U20 at 101.6, 152.4)
p = D + "Spindle Drive.kicad_sch"; s = open(p, encoding="utf-8").read()
# U20's right-hand pin ends: PA2 (pin 14) 116.84, PA3 (17) 119.38, PA9 (43) 134.62, PA10 (44) 137.16, all at x 119.38
PA2, PA3, PA9, PA10 = ("119.38", "116.84"), ("119.38", "119.38"), ("119.38", "134.62"), ("119.38", "137.16")
for pin in (PA9, PA10):
    nc = no_connect_at(s, *pin)
    assert len(nc) == 1, ("no_connect expected on", pin)
    s = s.replace(nc[0], "")
for pin in (PA2, PA3):
    assert not no_connect_at(s, *pin), ("unexpected no_connect on", pin)
s = move_label(s, "BoardCOM1", *PA2, *PA9)
s = move_label(s, "BoardCOM2", *PA3, *PA10)
i = s.index("\n\t(no_connect\n")
s = s[:i + 1] + no_connect(*PA2) + no_connect(*PA3) + s[i + 1:]
open(p, "w", encoding="utf-8").write(s)

# ---------------------------------------------------------------- root sheet: revision
p = D + "Unified Control Board.kicad_sch"; r = open(p, encoding="utf-8").read()
r = one(r, '\t\t(rev "1.1")\n', '\t\t(rev "1.2")\n')
open(p, "w", encoding="utf-8").write(r)
print("schematic edited")
