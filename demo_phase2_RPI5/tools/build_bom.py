#!/usr/bin/env python3
"""Make the PCB viewer's bill of materials from the team's Altium files.

  python3 tools/build_bom.py [--purchase FILE.xlsx]
        read the five Altium projects and write visual_lab/assets/bom/<board>.bom.tsv and
        bom_report.json. With --purchase, first extract the team's purchase list of the RFID
        module into rfid_purchase.tsv; the RFID module's table then takes a part number from it
        where the Altium file has none, marked " *" (CONTRACT.md 5.19). Without --purchase an
        rfid_purchase.tsv that is already there is used; --purchase none leaves the list out.
  python3 tools/build_bom.py --check
        change nothing; exit 1 when a data file is missing or malformed, its counts do not add
        up, or (where the Altium folder is reachable) it was made from older files (SHA-256:
        "STALE ... run tools/build_bom.py"). Without the Altium folder (a Pi) the files alone.
  python3 tools/build_bom.py --links
        print the datasheet links the schematic symbols hold (ComponentLink<n>URL), for a person
        to read. They are not written into any file and never shown on a CRT.
  --source DIR   the Altium folder (default: $LAB_ALTIUM_DIR, else ../../../altium_files)
  --output DIR   where the data files go (default: visual_lab/assets/bom)

Where the data comes from. One record per part that is ON THE BOARD: the PcbDoc's component
records give the designator as printed, the footprint, the description, the side and the place;
its pad records give the part's outline. The project's SchDoc sheets give what the sheet shows
beside the part (VALUE), the comment, and the maker, part number and supplier where a symbol has
them. The two are joined by Altium's own unique id; a board laid out without ids (the VGA adapter)
is joined by designator and footprint, else by a footprint all of whose symbols agree. Nothing
is guessed: a field the files do not hold stays empty, and bom_report.json counts every field.
The tool stops when a stream's record count differs from its header, or when the board asset the
viewer draws (visual_lab/assets/boards/<board>.pcbviz) does not hold the same components at the
same places (one constant offset): the BOM and the copper are then the same revision.
The .BomDoc files are not read: they hold supplier search results, no designators, and the
chessboard project's copy is the input board's file.

The file (UTF-8, one record a line, fields split by tabs):
  BOMVIZ 1 / BOARD id / SOURCE pcb|sch|board|purchase path sha256 / COUNT parts lines /
  HAS field parts (designator value comment footprint description maker part supplier supplier_part) /
  LINE number quantity value comment footprint description maker part supplier supplier_part /
  PART line component designator T|B x y x0 y0 x1 y1 sheet      (millimetres of the board asset)
Parts that agree in all eight line fields share a line; lines are in designator order (C1, C2,
C10, R1). A part number taken from the purchase list ends in " *". Read by visual_lab/pcb/bom.c.

Python standard library only (tools/altium.py reads the containers). The Altium files and the
purchase list are opened read only and never written.
"""
import argparse
import collections
import hashlib
import json
import math
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from altium import Compound, pcb_binary_records, pcb_text_records, sch_records, stream_count  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]                  # demo_phase2_RPI5
BOARDS_DIR = ROOT / "visual_lab" / "assets" / "boards"
DEFAULT_OUT = ROOT / "visual_lab" / "assets" / "bom"
PURCHASE_NAME = "rfid_purchase.tsv"
PURCHASE_BOARD = "rfid"
FORMAT = 1
UNIT = 0.0254 / 10000                                       # Altium's binary coordinate: 1/10000 mil, in mm

# (board id as in assets/boards/index.tsv, Altium folder, PcbDoc)
BOARDS = [
    ("rfid", "RFID Chess Squares", "RFID Multiplex Evaluation.PcbDoc"),
    ("chessboard", "Chessboard-Control-Board", "Rules.PcbDoc"),
    ("sensor", "Sensor-Board-Control-Board", "Rules.PcbDoc"),
    ("power", "ECE453-Power - Copy", "ECE453.PcbDoc"),
    ("dac", "caedmon-binary-dac", "binary_dac.PcbDoc"),
]
# The same thing under several parameter names: the first one with text wins.
MAKER = ["Manufacturer", "Manufacturer 1", "MF", "Manufacturer_Name"]
PART = ["Manufacturer Part Number", "Manufacturer Part Number 1", "MP", "Manufacturer_Part_Number",
        "Manufacturer Order Number"]
SUPPLIER = ["Supplier 1", "Supplier"]
SUPPLIER_PART = ["Supplier Part Number 1", "Supplier Part Number"]
PLACEHOLDERS = {"", "*", "-", "Comment", "Value", "N/A", "n/a", "None"}
LINE_FIELDS = ("value", "comment", "footprint", "description", "maker", "part", "supplier", "supplier_part")
# Text damaged before it reached the Altium library, repaired where the damage is certain.
REPAIRS = {"卤": "±",      # the plus-minus sign read as GBK
           "μ": "µ"}      # Greek mu for micro: one sign for both


# ---- fields -------------------------------------------------------------------------------
def clean(text):
    """A field as shown: one line, no placeholder, known damage repaired."""
    text = " ".join(str(text or "").replace("\0", " ").split())
    try:                                    # UTF-8 bytes stored in a Windows-1252 field ("Âµ")
        again = text.encode("cp1252").decode("utf-8")
        if any(ord(c) > 126 for c in text):
            text = again
    except (UnicodeEncodeError, UnicodeDecodeError):
        pass
    for bad, good in REPAIRS.items():
        text = text.replace(bad, good)
    wrapped = re.match(r"^\{'manufacturer': u?'(.*)'\}$", text)   # one library's maker field
    if wrapped:
        text = wrapped.group(1)
    return "" if text in PLACEHOLDERS else text


def text_of(record, key):
    return record.get("%UTF8%" + key, record.get(key, ""))


def first(params, names):
    for name in names:
        if params.get(name):
            return params[name]
    return ""


def natural(text):
    return [int(t) if t.isdigit() else t.lower() for t in re.findall(r"\d+|\D+", text)]


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def mm(value):
    s = str(value).strip().lower()
    if s.endswith("mil"):
        return float(s[:-3]) * 0.0254
    if s.endswith("mm"):
        return float(s[:-2])
    return float(s or 0) * UNIT


def unicode_field(record, key):
    packed = record.get("UNICODE__" + key, "")
    if packed:
        return "".join(chr(int(x)) for x in packed.split(",") if x)
    return record.get(key, "")


# ---- the schematic side --------------------------------------------------------------------
def sch_symbols(folder):
    """Every schematic symbol of a project, keyed by its unique id; and the sheets read."""
    symbols, files = {}, []
    for path in sorted(Path(folder).glob("*.SchDoc")):
        files.append(path)
        records = sch_records(path)
        children = collections.defaultdict(list)
        for i, r in enumerate(records):
            if "OWNERINDEX" in r:
                children[int(r["OWNERINDEX"])].append((i, r))
        for i, r in enumerate(records):
            if r.get("RECORD") != "1":
                continue
            designator, params, shown, footprint, links = "", {}, [], "", []
            for j, c in children.get(i, []):
                kind = c.get("RECORD")
                if kind == "34":
                    designator = clean(text_of(c, "TEXT"))
                elif kind == "41":
                    name, text = c.get("NAME", ""), clean(text_of(c, "TEXT"))
                    params[name] = text
                    if text and c.get("ISHIDDEN") != "T":
                        shown.append((name, text))
                elif kind in ("44", "45"):                      # the footprint in use
                    for _, m in ([(j, c)] if kind == "45" else children.get(j, [])):
                        if m.get("RECORD") == "45" and m.get("ISCURRENT") == "T" and m.get("MODELTYPE") == "PCBLIB":
                            footprint = clean(m.get("MODELNAME", ""))
            for name, text in sorted(params.items()):         # ComponentLink1URL, ...: parameters of the symbol
                if re.match(r"^ComponentLink\d+URL$", name, re.IGNORECASE) and text:
                    links.append(text)
            symbols[r.get("UNIQUEID", "")] = {
                "designator": designator, "params": params, "shown": shown, "footprint": footprint,
                "description": clean(text_of(r, "COMPONENTDESCRIPTION")), "sheet": path.stem, "links": links}
    return symbols, files


def shown_value(symbol):
    """What the sheet shows beside the part (pcb.md 2.6.1 VALUE): the visible Value; else another
    visible parameter that is not a comment, maker or supplier field; else the visible comment;
    else any visible parameter; with nothing visible, Value, then the comment."""
    shown = symbol["shown"]
    for name, text in shown:
        if name == "Value":
            return text
    for name, text in shown:
        if name != "Comment" and "Part Number" not in name and "Supplier" not in name and "Manufacturer" not in name:
            return text
    for name, text in shown:
        if name == "Comment":
            return text
    if shown:
        return shown[0][1]
    return symbol["params"].get("Value", "") or symbol["params"].get("Comment", "")


# ---- the board side ------------------------------------------------------------------------
def pstring(b):
    return b[1:1 + b[0]].decode("cp1252", errors="replace") if b else ""


def pcb_parts(path):
    """The components on the board, with the designator and comment printed for each and the
    box around its pads (millimetres, Altium's own origin)."""
    c = Compound(path)
    parts = [{"record": r, "designator": "", "comment": "", "box": None} for r in pcb_text_records(c, "Components6")]
    if len(parts) != stream_count(c, "Components6"):
        raise ValueError("%s: Components6 holds %d records, its header says %d" % (path, len(parts), stream_count(c, "Components6")))

    texts = pcb_binary_records(c, "Texts6", 5, 2)              # geometry, then the text itself
    if len(texts) != stream_count(c, "Texts6"):
        raise ValueError("%s: Texts6 holds %d records, its header says %d" % (path, len(texts), stream_count(c, "Texts6")))
    for geometry, text in texts:
        owner = struct.unpack_from("<H", geometry, 7)[0]
        if owner < len(parts):
            if len(geometry) > 41 and geometry[41]:            # flagged as the designator
                parts[owner]["designator"] = pstring(text)
            elif len(geometry) > 40 and geometry[40]:          # flagged as the comment
                parts[owner]["comment"] = pstring(text)

    pads = pcb_binary_records(c, "Pads6", 2, 6)                # the fifth block is the geometry
    if len(pads) != stream_count(c, "Pads6"):
        raise ValueError("%s: Pads6 holds %d records, its header says %d" % (path, len(pads), stream_count(c, "Pads6")))
    for blocks in pads:
        b = blocks[4]
        owner = struct.unpack_from("<H", b, 7)[0]
        if owner >= len(parts):
            continue                                            # a free pad, no component
        x, y = (v * UNIT for v in struct.unpack_from("<ii", b, 13))
        sx, sy = (abs(v) * UNIT for v in struct.unpack_from("<ii", b, 21))
        turn = math.radians(struct.unpack_from("<d", b, 52)[0])
        hx = (abs(math.cos(turn)) * sx + abs(math.sin(turn)) * sy) / 2
        hy = (abs(math.sin(turn)) * sx + abs(math.cos(turn)) * sy) / 2
        box = parts[owner]["box"]
        parts[owner]["box"] = [x - hx, y - hy, x + hx, y + hy] if box is None else \
            [min(box[0], x - hx), min(box[1], y - hy), max(box[2], x + hx), max(box[3], y + hy)]
    return parts


def viewer_components(slug):
    """The COMPONENT records of the board asset the viewer draws: id, x, y, footprint."""
    rows = []
    with open(BOARDS_DIR / (slug + ".pcbviz"), encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("COMPONENT "):
                a = line.rstrip("\n").split(None, 6)
                rows.append((int(a[1]), float(a[2]), float(a[3]), a[6] if len(a) > 6 else ""))
    return rows


# ---- the team's purchase list of the RFID module (CONTRACT.md 5.19) -------------------------
def read_purchase_workbook(path):
    """The rows of the purchase list workbook: (part number, description, designators,
    quantity per board, value), cells as written. Standard library: zipfile and xml.etree."""
    ns = {"m": "http://schemas.openxmlformats.org/spreadsheetml/2006/main"}
    tag = "{%s}" % ns["m"]
    with zipfile.ZipFile(path) as z:
        strings = []
        if "xl/sharedStrings.xml" in z.namelist():
            for si in ET.fromstring(z.read("xl/sharedStrings.xml")).findall("m:si", ns):
                strings.append("".join(t.text or "" for t in si.iter(tag + "t")))
        sheet = ET.fromstring(z.read("xl/worksheets/sheet1.xml"))
    table = []
    for row in sheet.iter(tag + "row"):
        cells = {}
        for c in row.findall("m:c", ns):
            v = c.find("m:v", ns)
            value = v.text if v is not None and v.text is not None else ""
            if c.get("t") == "s":
                value = strings[int(value)]
            elif c.get("t") == "inlineStr":
                value = "".join(x.text or "" for x in c.iter(tag + "t"))
            cells[re.match(r"[A-Z]+", c.get("r")).group(0)] = " ".join(value.split())
        table.append(cells)
    head = table[0] if table else {}
    column = {name: col for col, name in head.items()}
    needed = ["Name", "Description", "Designator", "Quantity per board", "Value"]
    if any(n not in column for n in needed):
        raise ValueError("%s: the first row does not name the columns %s" % (path, ", ".join(needed)))
    rows = []
    for cells in table[1:]:
        if not cells.get(column["Name"]):
            continue                                            # the sheet's empty rows below the list
        quantity = cells.get(column["Quantity per board"], "")
        if re.match(r"^\d+\.0$", quantity):
            quantity = quantity[:-2]
        rows.append([cells.get(column[n], "") if n != "Quantity per board" else quantity for n in needed])
    return rows


def write_purchase(workbook, out):
    rows = read_purchase_workbook(workbook)
    lines = ["SOURCE\t%s\t%s" % (Path(workbook).name, sha256(workbook))]
    lines += ["\t".join(row) for row in rows]
    (out / PURCHASE_NAME).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return len(rows)


def read_purchase(path):
    """rfid_purchase.tsv: {designator: [part numbers of the rows that list it]}."""
    lines = Path(path).read_text(encoding="utf-8").split("\n")
    if not lines or not lines[0].startswith("SOURCE\t"):
        raise ValueError("%s: the first line names no source" % path)
    by_designator = collections.defaultdict(list)
    for line in lines[1:]:
        if not line:
            continue
        part, _description, designators, _quantity, _value = line.split("\t")
        for d in designators.split(","):
            if d.strip():
                by_designator[d.strip()].append(part)
    return by_designator


# ---- one board -------------------------------------------------------------------------------
def build(slug, folder, pcb_path, relative_to, purchase=None):
    symbols, sheets = sch_symbols(folder)
    parts = pcb_parts(pcb_path)
    asset = viewer_components(slug)
    if len(asset) != len(parts):
        raise ValueError("%s: the board asset has %d components, the PcbDoc %d: run the board importer first" %
                         (slug, len(asset), len(parts)))
    # The asset's frame is the PcbDoc's, moved by one constant offset (the outline's corner).
    offsets = [(mm(p["record"].get("X", 0)) - a[1], mm(p["record"].get("Y", 0)) - a[2]) for p, a in zip(parts, asset)]
    ox, oy = offsets[0]
    if max(abs(x - ox) + abs(y - oy) for x, y in offsets) > 1e-4:
        raise ValueError("%s: the board asset and the PcbDoc disagree about where the parts are" % slug)

    by_name = collections.defaultdict(list)                     # (designator, footprint) -> symbols
    by_footprint = collections.defaultdict(list)
    for s in symbols.values():
        by_name[(s["designator"], s["footprint"].lower())].append(s)
        by_footprint[s["footprint"].lower()].append(s)

    rows, joined, links = [], collections.Counter(), []
    purchased, ambiguous = 0, []
    for index, p in enumerate(parts):
        r = p["record"]
        footprint = clean(r.get("PATTERN", ""))
        if " ".join(asset[index][3].split()) != footprint:
            raise ValueError("%s: component %d is %r in the board asset and %r in the PcbDoc" % (slug, index, asset[index][3], footprint))
        designator = clean(p["designator"])
        if designator.lower() == ".designator":
            designator = clean(r.get("SOURCEDESIGNATOR", ""))
        symbol = symbols.get(r.get("SOURCEUNIQUEID", "").split("\\")[-1]) if r.get("SOURCEUNIQUEID") else None
        how = "id" if symbol else ""
        if not symbol:                                          # no unique id: the same name on the same footprint
            named = by_name.get((designator, footprint.lower()), [])
            if len(named) == 1:
                symbol, how = named[0], "name"
        if not symbol:                                          # ...or a footprint all of whose symbols say the same
            same = by_footprint.get(footprint.lower(), [])
            if same and len({(shown_value(s), s["description"], first(s["params"], PART)) for s in same}) == 1:
                symbol, how = same[0], "footprint"
        joined[how or "none"] += 1
        params = symbol["params"] if symbol else {}
        comment = clean(p["comment"])
        if comment.lower() == ".comment":
            comment = ""
        if not comment and symbol:
            comment = params.get("Comment", "")
        value = shown_value(symbol) if symbol else comment
        description = clean(unicode_field(r, "SOURCEDESCRIPTION")) or (symbol["description"] if symbol else "")
        part_number = first(params, PART)
        if part_number.endswith(" *"):
            raise ValueError("%s: %s's own part number ends in ' *', the purchase list's mark" % (slug, designator))
        if not part_number and purchase is not None:            # the purchase list fills a gap, never replaces
            candidates = sorted(set(purchase["rows"].get(designator, [])))
            if len(candidates) == 1:
                part_number = candidates[0] + " *"
                purchased += 1
            elif candidates:
                ambiguous.append("%s (%s)" % (designator, ", ".join(candidates)))
        if symbol:
            for url in symbol["links"]:
                links.append((designator, value or comment, url))
        box = p["box"]
        x, y = mm(r.get("X", 0)) - ox, mm(r.get("Y", 0)) - oy
        rows.append({
            "index": index, "designator": designator, "side": "B" if r.get("LAYER", "TOP").upper() == "BOTTOM" else "T",
            "x": x, "y": y, "box": [box[0] - ox, box[1] - oy, box[2] - ox, box[3] - oy] if box else [x, y, x, y],
            "sheet": symbol["sheet"] if symbol else "",
            "value": value, "comment": "" if comment == value else comment, "footprint": footprint,
            "description": description, "maker": first(params, MAKER), "part": part_number,
            "supplier": first(params, SUPPLIER), "supplier_part": first(params, SUPPLIER_PART)})

    groups = collections.OrderedDict()
    for row in sorted(rows, key=lambda row: natural(row["designator"])):
        groups.setdefault(tuple(row[k] for k in LINE_FIELDS), []).append(row)

    def relative(p):
        return Path(os.path.relpath(p, relative_to)).as_posix()

    out = ["BOMVIZ\t%d" % FORMAT, "BOARD\t%s" % slug, "SOURCE\tpcb\t%s\t%s" % (relative(pcb_path), sha256(pcb_path))]
    out += ["SOURCE\tsch\t%s\t%s" % (relative(s), sha256(s)) for s in sheets]
    out.append("SOURCE\tboard\tvisual_lab/assets/boards/%s.pcbviz\t%s" % (slug, sha256(BOARDS_DIR / (slug + ".pcbviz"))))
    if purchase is not None:
        out.append("SOURCE\tpurchase\tvisual_lab/assets/bom/%s\t%s" % (PURCHASE_NAME, purchase["sha256"]))
    present = {k: sum(1 for row in rows if row[k]) for k in ("designator",) + LINE_FIELDS}
    out.append("COUNT\t%d\t%d" % (len(rows), len(groups)))
    for name in ("designator",) + LINE_FIELDS:
        out.append("HAS\t%s\t%d" % (name, present[name]))
    for number, (key, members) in enumerate(groups.items(), 1):
        out.append("LINE\t%d\t%d\t%s" % (number, len(members), "\t".join(key)))
        for m in members:
            out.append("PART\t%d\t%d\t%s\t%s\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%.3f\t%s" % (
                number, m["index"], m["designator"], m["side"], m["x"], m["y"], *m["box"], m["sheet"]))
    text = "\n".join(out) + "\n"
    report = {"parts": len(rows), "lines": len(groups), "schematic_symbols": len(symbols),
              "joined_by": dict(joined), "fields_present": present,
              "sources": [relative(pcb_path)] + [relative(s) for s in sheets]}
    if purchase is not None:
        report["part_number_from_purchase_list"] = purchased
        report["purchase_list_ambiguous"] = ambiguous
    return text, report, links


# ---- the check -------------------------------------------------------------------------------
def check_file(path, source_root):
    """Problems with one data file ([] when it is good)."""
    if not path.exists():
        return ["missing: %s (run tools/build_bom.py)" % path]
    problems = []
    lines = path.read_text(encoding="utf-8").split("\n")
    if lines[0] != "BOMVIZ\t%d" % FORMAT:
        return ["%s: not a BOMVIZ %d file" % (path.name, FORMAT)]
    parts = quantity = line_count = 0
    declared = None
    for number, line in enumerate(lines[1:], 2):
        f = line.split("\t")
        if f[0] == "SOURCE" and len(f) == 4:
            local = f[1] in ("board", "purchase")               # inside this project
            source = ROOT / f[2] if local else (source_root.parent / f[2] if source_root else None)
            if source is None:
                continue
            if not source.exists():
                problems.append("%s: source not found: %s" % (path.name, f[2]))
            elif sha256(source) != f[3]:
                problems.append("%s: STALE, %s changed: run tools/build_bom.py" % (path.name, f[2]))
        elif f[0] == "COUNT":
            declared = (int(f[1]), int(f[2]))
        elif f[0] == "LINE":
            if len(f) != 11:
                problems.append("%s:%d: a LINE needs 11 fields, has %d" % (path.name, number, len(f)))
            else:
                line_count += 1
                quantity += int(f[2])
        elif f[0] == "PART":
            if len(f) != 12:
                problems.append("%s:%d: a PART needs 12 fields, has %d" % (path.name, number, len(f)))
            parts += 1
    if declared != (parts, line_count) or quantity != parts:
        problems.append("%s: counts do not add up (COUNT %s, %d parts, %d lines, quantities %d)" %
                        (path.name, declared, parts, line_count, quantity))
    return problems


def check_purchase(path, team_file):
    """The purchase list extract: well formed and, when the workbook is here, made from it as it is."""
    if not path.exists():
        return []
    lines = path.read_text(encoding="utf-8").rstrip("\n").split("\n")
    head = lines[0].split("\t")
    if len(head) != 3 or head[0] != "SOURCE":
        return ["%s: the first line names no source" % path.name]
    problems = ["%s:%d: a row needs 5 fields" % (path.name, i) for i, row in enumerate(lines[1:], 2)
                if len(row.split("\t")) != 5]
    if team_file and team_file.exists() and team_file.name == head[1] and sha256(team_file) != head[2]:
        problems.append("%s: STALE, %s changed: run tools/build_bom.py --purchase %s" % (path.name, head[1], team_file))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--links", action="store_true")
    ap.add_argument("--purchase", default="")
    ap.add_argument("--source", type=Path, default=Path(os.environ.get("LAB_ALTIUM_DIR") or ROOT.parents[2] / "altium_files"))
    ap.add_argument("--output", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()
    source = args.source.resolve()
    out = args.output
    if args.check:
        have_source = source.is_dir()
        problems = []
        for slug, _, _ in BOARDS:
            problems += check_file(out / (slug + ".bom.tsv"), source if have_source else None)
        if have_source and not problems:                        # made again in memory: the same bytes?
            purchase = None
            if (out / PURCHASE_NAME).exists() and "SOURCE\tpurchase" in (out / (PURCHASE_BOARD + ".bom.tsv")).read_text(encoding="utf-8"):
                purchase = {"rows": read_purchase(out / PURCHASE_NAME), "sha256": sha256(out / PURCHASE_NAME)}
            for slug, folder, pcb in BOARDS:
                text, _, _ = build(slug, source / folder, source / folder / pcb, source.parent,
                                   purchase if slug == PURCHASE_BOARD else None)
                if text != (out / (slug + ".bom.tsv")).read_text(encoding="utf-8"):
                    problems.append("%s.bom.tsv: differs from what the Altium files make now: run tools/build_bom.py" % slug)
        problems += check_purchase(out / PURCHASE_NAME, Path(args.purchase) if args.purchase not in ("", "none") else None)
        for p in problems:
            print(p)
        print("BOM data %s (%d boards%s)" % ("is good" if not problems else "HAS PROBLEMS", len(BOARDS),
                                             "" if have_source else "; no Altium folder here, sources not compared"))
        return 1 if problems else 0
    if not source.is_dir():
        print("No Altium folder at %s (set LAB_ALTIUM_DIR or --source)" % source)
        return 1
    out.mkdir(parents=True, exist_ok=True)
    purchase = None
    if args.purchase == "none":
        if (out / PURCHASE_NAME).exists():
            (out / PURCHASE_NAME).unlink()
    elif args.purchase and not args.links:
        print("%s: %d rows from %s" % (PURCHASE_NAME, write_purchase(args.purchase, out), args.purchase))
    if args.purchase != "none" and (out / PURCHASE_NAME).exists():
        purchase = {"rows": read_purchase(out / PURCHASE_NAME), "sha256": sha256(out / PURCHASE_NAME)}
    reports, all_links = {}, []
    for slug, folder, pcb in BOARDS:
        text, report, links = build(slug, source / folder, source / folder / pcb, source.parent,
                                    purchase if slug == PURCHASE_BOARD else None)
        all_links += [(slug,) + link for link in links]
        if args.links:
            continue
        (out / (slug + ".bom.tsv")).write_text(text, encoding="utf-8")
        reports[slug] = report
        extra = ""
        if "part_number_from_purchase_list" in report:
            extra = "; %d part numbers from the purchase list" % report["part_number_from_purchase_list"]
            if report["purchase_list_ambiguous"]:
                extra += " (listed twice, left empty: %s)" % "; ".join(report["purchase_list_ambiguous"])
        print("%-10s %3d parts in %2d lines; joined %s; maker on %d, part number on %d, supplier on %d%s" % (
            slug, report["parts"], report["lines"], report["joined_by"], report["fields_present"]["maker"],
            report["fields_present"]["part"], report["fields_present"]["supplier"], extra))
    if args.links:
        for slug, designator, value, url in all_links:
            print("%s\t%s\t%s\t%s" % (slug, designator, value, url))
        return 0
    (out / "bom_report.json").write_text(json.dumps(reports, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    sys.exit(main())
