#!/usr/bin/env python3
"""Do two schematics describe the same circuit?  Compares two KiCad XML netlists.

Export one netlist from each version of the schematic (kicad-cli reads the root sheet and all its pages):

    kicad-cli sch export netlist --format kicadxml -o old.xml "Unified Control Board.kicad_sch"
    python3 tools/compare_netlists.py old.xml new.xml [-v]

It reports as a difference: a part that exists on one side only, another footprint, another field (LCSC number, maker's
part number ...), another "do not populate" / "not in the BOM" / "not on the board" flag, another symbol id (the board
file links to it), and every net that does not join exactly the same pins.  Nets that join the same pins under another
name, and values written in another way, are only listed (values with -v), because a redrawn page changes those.

Exit status 0 = the same circuit.  Needs only Python, not KiCad's.
"""
import sys
import xml.etree.ElementTree as ET

FLAGS = ("dnp", "exclude_from_bom", "exclude_from_board")


def load(path):
    root = ET.parse(path).getroot()
    parts = {}
    for c in root.find("components"):
        fields = c.find("fields")
        parts[c.get("ref")] = {
            "value": c.findtext("value"),
            "footprint": c.findtext("footprint"),
            "fields": {f.get("name"): f.text or "" for f in (fields if fields is not None else [])},
            "ids": set((c.findtext("tstamps") or "").split()),
            "flags": sorted(p.get("name") for p in c.findall("property") if p.get("name") in FLAGS),
        }
    nets = {n.get("name"): frozenset((p.get("ref"), p.get("pin")) for p in n.findall("node")) for n in root.find("nets")}
    return parts, nets


def main():
    args = [a for a in sys.argv[1:] if a != "-v"]
    if len(args) != 2:
        sys.exit(__doc__)
    (old, old_nets), (new, new_nets) = load(args[0]), load(args[1])
    differences = []
    for name, parts, nets in (("old", old, old_nets), ("new", new, new_nets)):
        print(f"{name}: {len(parts)} parts, {len(nets)} nets, {sum(map(len, nets.values()))} pins")

    differences += [f"{r}: only in the old one" for r in sorted(set(old) - set(new))]
    differences += [f"{r}: only in the new one" for r in sorted(set(new) - set(old))]
    values = []
    for r in sorted(set(old) & set(new)):
        a, b = old[r], new[r]
        if a["value"] != b["value"]:
            values.append(f"{r}: {a['value']} -> {b['value']}")
        for key in ("footprint", "flags"):
            if a[key] != b[key]:
                differences.append(f"{r}: {key} {a[key]} -> {b[key]}")
        if not a["ids"] & b["ids"]:
            differences.append(f"{r}: symbol id {sorted(a['ids'])} -> {sorted(b['ids'])}")
        for f in sorted((set(a["fields"]) | set(b["fields"])) - {"Value"}):
            if a["fields"].get(f, "") != b["fields"].get(f, ""):
                differences.append(f"{r}: field {f!r} {a['fields'].get(f)!r} -> {b['fields'].get(f)!r}")

    old_by_pins, new_by_pins = ({pins: name for name, pins in nets.items()} for nets in (old_nets, new_nets))
    for by_pins, other, name in ((old_by_pins, new_by_pins, "old"), (new_by_pins, old_by_pins, "new")):
        for pins in sorted(set(by_pins) - set(other), key=lambda p: by_pins[p]):
            differences.append(f"net {by_pins[pins]} joins these pins only in the {name} one: "
                               + " ".join(".".join(p) for p in sorted(pins)))
    same = set(old_by_pins) & set(new_by_pins)
    renamed = sorted((old_by_pins[p], new_by_pins[p]) for p in same if old_by_pins[p] != new_by_pins[p])
    print(f"nets that join the same pins: {len(same)}, {len(renamed)} of them under another name")
    for a, b in renamed:
        print(f"    {a} -> {b}")
    print(f"values written differently: {len(values)}")
    if "-v" in sys.argv:
        print("".join(f"    {v}\n" for v in values), end="")
    print(f"differences: {len(differences)}")
    for d in differences:
        print(f"    {d}")
    return 1 if differences else 0


if __name__ == "__main__":
    sys.exit(main())
