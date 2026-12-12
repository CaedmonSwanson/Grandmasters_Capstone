#!/usr/bin/env python3
"""Make the schematic sheets the PCB viewer and the second display show, from the team's Altium files.

  python3 tools/build_schematics.py           write visual_lab/assets/schematics/<board>_<n>.schviz,
                                              <board>.index.tsv, coverage.json and sources.tsv
  python3 tools/build_schematics.py --check   change nothing; exit 1 when a sheet is missing, or (where
                                              the Altium folder is reachable) differs from what its
                                              SchDoc makes now (sources.tsv holds each SchDoc's SHA-256)
  --legacy       power ports and note links as the Chess Lab drew them (the way back; see below)
  --source DIR   the Altium folder (default: $LAB_ALTIUM_DIR, else ../../../altium_files)
  --output DIR   (default: visual_lab/assets/schematics)

A sheet becomes a list of lines, boxes, dots and texts in sheet units (format SCHVIZ 1, read by
visual_lab/schematic/schematic.c). This is the earlier Chess Lab's exporter
(chess_engine/visual_lab/schematic/export_schematics.py, which needed olefile) on tools/altium.py,
the Python standard library alone, with three corrections (design/pcb.md 2.5, V8): a parameter
without text draws nothing (the old exporter drew its name, "Value", as if it were a label); the
parameters of a simulation model are not drawn (they are a netlist, not on the sheet); text is
read as UTF-8 where the file says so (the micro sign). The tool prints how many labels the first
two corrections leave out. Two more, for the PCB VIEWER on the main CRT (the user judges them;
--legacy draws as before): a power port is drawn by its own style (a supply's arrow, a ground's
bars, a bar, a circle; a cross-sheet connector's two chevrons) with its net name beyond the
symbol, aligned away from it (the Chess Lab drew every port as a ground and wrote a left-pointing
port's name across its own symbol); a part of a multi-part symbol shows its letter (Q300A, Q300B,
as Altium names them); a note keeps its own line breaks, and an object link inside it
(@{"Id":...}) shows the linked part's name, or the net label on a linked wire, else "[link]". Embedded pictures and Bezier curves are still
left out and counted in coverage.json. Record meanings: https://dev-docs.kicad.org/en/import-formats/altium/
"""
import argparse
import collections
import hashlib
import json
import math
import os
import re
import sys
import textwrap
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from altium import sch_records                  # noqa: E402  (the compound-file reader)

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_OUT = ROOT / "visual_lab" / "assets" / "schematics"
BOARDS = {"rfid": "RFID Chess Squares", "chessboard": "Chessboard-Control-Board",
          "sensor": "Sensor-Board-Control-Board", "power": "ECE453-Power - Copy", "dac": "caedmon-binary-dac"}
SHEET_SIZES = [(1150, 760), (1550, 1110), (2230, 1570), (3150, 2230), (4460, 3150), (950, 750), (1500, 950),
               (2000, 1500), (3200, 2000), (4200, 3200), (1100, 850)]
MODEL_RECORDS = {"44", "45", "46", "47", "48"}   # footprint and simulation models: their parameters are not on the sheet
LINK = re.compile(r'@\{"Id":"([^"]*)","ObjectType":\d+\}')   # an object link inside a note


def num(d, k, default=0):
    try:
        return float(d.get(k, default)) + float(d.get(k + "_FRAC", 0)) / 100000
    except ValueError:
        return default


def read(path):
    """The sheet's records; where a text is also stored as UTF-8 (%UTF8%KEY), that spelling wins."""
    records = sch_records(path)
    for record in records:
        for key in [k for k in record if k.startswith("%UTF8%")]:
            record[key[6:]] = record[key]
    return records


def part_letter(component):
    """Altium names each part of a multi-part symbol by a letter after the designator (Q300A,
    Q300B: PARTCOUNT counts the parts plus one); a one-part symbol has none."""
    if int(num(component, "PARTCOUNT")) > 2:
        return chr(ord("A") + int(num(component, "CURRENTPARTID", 1)) - 1)
    return ""


def link_names(records):
    """What a note's object links show (Altium writes @{"Id":"<sheet>\\<object>",...} into the text
    and draws the object's name there): a part's designator; for a wire, the net label on it."""
    designators = {int(r["OWNERINDEX"]): r.get("TEXT", "") for r in records
                   if r.get("RECORD") == "34" and "OWNERINDEX" in r}
    labels = [(num(r, "LOCATION.X"), num(r, "LOCATION.Y"), r.get("TEXT", "")) for r in records if r.get("RECORD") == "25"]
    names = {}
    for i, r in enumerate(records):
        uid = r.get("UNIQUEID")
        if not uid:
            continue
        if r.get("RECORD") == "1" and designators.get(i):
            names[uid] = designators[i] + part_letter(r)
        elif r.get("RECORD") == "27":
            n = int(num(r, "LOCATIONCOUNT"))
            pts = [(num(r, "X%d" % k), num(r, "Y%d" % k)) for k in range(1, n + 1)]
            for (ax, ay), (bx, by) in zip(pts, pts[1:]):
                for lx, ly, text in labels:
                    if min(ax, bx) - .5 <= lx <= max(ax, bx) + .5 and min(ay, by) - .5 <= ly <= max(ay, by) + .5 and \
                            abs((bx - ax) * (ly - ay) - (by - ay) * (lx - ax)) <= .5 * max(1, math.hypot(bx - ax, by - ay)):
                        names.setdefault(uid, text)
    return names


def link_text(match, names, links):
    """The name a link shows, or "[link]" when the files do not say what it points at."""
    name = names.get(match.group(1).split("\\")[-1])
    links["shown by name" if name else "not resolvable, shown as [link]"] += 1
    return name or "[link]"


def export(path, legacy=False):
    records = read(path)
    sheet = next((r for r in records if r.get("RECORD") == "31"), {})
    style = int(num(sheet, "SHEETSTYLE"))
    width, height = SHEET_SIZES[style] if style < len(SHEET_SIZES) else (1500, 950)
    if sheet.get("USECUSTOMSHEET") == "T":
        width, height = num(sheet, "CUSTOMX", 1500), num(sheet, "CUSTOMY", 950)
    lines = ["SCHVIZ 1 %s %s" % (width, height)]
    unsupported, counts, left_out, links = collections.Counter(), collections.Counter(), collections.Counter(), collections.Counter()
    params = {r.get("NAME", "").lower(): r.get("TEXT", "") for r in records
              if r.get("RECORD") == "41" and int(num(r, "OWNERINDEX", -1)) < 0}
    names = link_names(records)

    def add(kind, *args):
        lines.append(kind + " " + " ".join("%.5f" % x if isinstance(x, float) else str(x) for x in args))
        counts[kind] += 1

    def point(r, p="LOCATION"):
        return num(r, p + ".X"), height - num(r, p + ".Y")

    def line(x, y, xx, yy, w=1, c=8388608):
        add("L", x, y, xx, yy, w, int(c))

    def text(x, y, s, size=7, c=8388608, angle=0, align=0):
        if not s:
            return
        if s.startswith("="):
            s = params.get(s[1:].lower(), s)
        s = s.replace("\t", " ").replace("\r", " ").replace("\n", " ").replace("~1", " ")
        add("T", x, y, size, angle, align, int(c), "\t" + s)

    def rect(x, y, xx, yy, w, c, fill=-1):
        add("R", min(x, xx), min(y, yy), abs(xx - x), abs(yy - y), w, int(c), int(fill))

    def power_port(r, x, y, w, c):
        """A power port or cross-sheet connector (record 17) drawn by its own style: a ground's
        bars, a supply's arrow, a bar, a circle; a cross-sheet connector's two chevrons. The net
        name sits beyond the symbol, aligned away from it, so no line crosses it."""
        o = int(num(r, "ORIENTATION")) % 4
        dx, dy = [(1, 0), (0, -1), (-1, 0), (0, 1)][o]         # right, up, left, down on the screen
        px, py = -dy, dx                                        # across the stem

        def at(along, across=0.0):
            return x + dx * along + px * across, y + dy * along + py * across

        if r.get("ISCROSSSHEETCONNECTOR") == "T":
            line(*at(0), *at(2), w, c)
            for start in (2, 6):                                # two chevrons pointing away from the wire
                line(*at(start, 3), *at(start + 3), w, c)
                line(*at(start + 3), *at(start, -3), w, c)
            reach = 12
        else:
            style = int(num(r, "STYLE"))
            if style == 1:                                      # arrow: a supply rail
                line(*at(0), *at(5), w, c)
                line(*at(5, 3), *at(10), w, c)
                line(*at(10), *at(5, -3), w, c)
                line(*at(5, 3), *at(5, -3), w, c)
                reach = 13
            elif style == 0:                                    # circle
                line(*at(0), *at(5), w, c)
                cx, cy = at(7.5)
                pts = [(cx + 2.5 * math.cos(math.radians(a)), cy + 2.5 * math.sin(math.radians(a))) for a in range(0, 361, 30)]
                for a, b in zip(pts, pts[1:]):
                    line(*a, *b, w, c)
                reach = 13
            elif style in (2, 3):                               # bar (and wave, drawn as a bar)
                line(*at(0), *at(8), w, c)
                line(*at(8, 5), *at(8, -5), w, c)
                reach = 11
            else:                                               # the grounds (4, 5, 6 and the GOST ones)
                line(*at(0), *at(8), w, c)
                for step, half in [(8, 5), (10, 3), (12, 1)]:
                    line(*at(step, half), *at(step, -half), w, c)
                reach = 15
        if r.get("SHOWNETNAME", "T") == "T":
            # align: 3 left-middle, 1 centre-bottom, 5 right-middle, 7 centre-top (schematic.c's codes)
            text(*at(reach), r.get("TEXT", ""), 7, c, 0, [3, 1, 5, 7][o])

    for r in records:
        typ = int(num(r, "RECORD", -1))
        x, y = point(r)
        xx, yy = point(r, "CORNER")
        c = int(num(r, "COLOR", 8388608))
        w = max(.55, num(r, "LINEWIDTH", 1) * .65)
        owner = int(num(r, "OWNERINDEX", -1))
        if 0 <= owner < len(records) and records[owner].get("RECORD") == "1":
            parent = records[owner]
            if int(num(r, "OWNERPARTID", -1)) not in (-1, 0, int(num(parent, "CURRENTPARTID", 1))):
                continue
            if int(num(r, "OWNERPARTDISPLAYMODE")) != int(num(parent, "DISPLAYMODE")):
                continue
        if r.get("ISHIDDEN") == "T":
            continue
        font = int(num(r, "FONTID", 1))
        size = max(5, num(sheet, "SIZE%d" % font, 10) * .72)
        angle = -90 * int(num(r, "ORIENTATION"))
        if typ in (4, 25, 32, 33, 34, 41, 217, 226):
            if typ == 41:
                if "LOCATION.X" not in r and "LOCATION.Y" not in r:
                    continue
                drawn_before = r.get("TEXT", r.get("NAME", ""))   # what the Chess Lab's exporter drew
                if 0 <= owner < len(records) and records[owner].get("RECORD") in MODEL_RECORDS:
                    if drawn_before:
                        left_out["a simulation model's parameter"] += 1
                    continue                                   # a model's parameter (a simulation netlist)
                label = r.get("TEXT", "")                      # no text: nothing is drawn on the sheet
                if drawn_before and not label:
                    left_out["a parameter's name, no text"] += 1
            else:
                label = r.get("TEXT", r.get("NAME", ""))
                if typ == 34 and not legacy and 0 <= owner < len(records) and records[owner].get("RECORD") == "1":
                    label += part_letter(records[owner])      # Q300A, Q300B as Altium shows them
            text(x, y, label, size, c, angle, int(num(r, "JUSTIFICATION")))
        elif typ in (6, 7, 26, 27, 218):
            n = int(num(r, "LOCATIONCOUNT"))
            pts = [(num(r, "X%d" % i), height - num(r, "Y%d" % i)) for i in range(1, n + 1)]
            for a, b in zip(pts, pts[1:]):
                line(*a, *b, w * (2 if typ in (26, 218) else 1), c)
            if typ == 7 and len(pts) > 2:
                line(*pts[-1], *pts[0], w, c)
        elif typ in (13, 37):
            line(x, y, xx, yy, w, c)
        elif typ in (10, 14, 15, 215):
            if typ in (15, 215):
                xx = x + num(r, "XSIZE")
                yy = y + num(r, "YSIZE")
            fill = num(r, "AREACOLOR", 16777215) if r.get("ISSOLID") == "T" and r.get("TRANSPARENT") != "T" else -1
            rect(x, y, xx, yy, w, c, fill)
        elif typ in (8, 9, 11, 12):
            rx = num(r, "RADIUS", 1)
            ry = num(r, "SECONDARYRADIUS", rx) if typ in (8, 11) else rx
            start = num(r, "STARTANGLE")
            end = num(r, "ENDANGLE", 360)
            if end <= start:
                end += 360
            n = max(12, int((end - start) / 4))
            pts = [(x + rx * math.cos(math.radians(start + (end - start) * i / n)),
                    y - ry * math.sin(math.radians(start + (end - start) * i / n))) for i in range(n + 1)]
            if typ == 8 and r.get("ISSOLID") == "T":
                add("E", x, y, rx, ry, int(num(r, "AREACOLOR", 16777215)))
            for a, b in zip(pts, pts[1:]):
                line(*a, *b, w, c)
        elif typ == 29:
            add("E", x, y, 1.6, 1.6, c)
        elif typ == 2:
            bits = int(num(r, "PINCONGLOMERATE"))
            if bits & 4:
                continue
            dx, dy = [(1, 0), (0, -1), (-1, 0), (0, 1)][bits & 3]
            length = num(r, "PINLENGTH", 10)
            ex, ey = x + dx * length, y + dy * length
            line(x, y, ex, ey, .7, c)
            if bits & 16:
                text((x + ex) / 2 - 2, (y + ey) / 2 - 2, r.get("DESIGNATOR", ""), 5.5, c, -90 if dy else 0)
            if bits & 8:
                text(x - dx * 3, y - dy * 3, r.get("NAME", ""), 5.8, c, 0, 2 if dx > 0 else 0)
            if int(num(r, "SYMBOL_OUTEREDGE")) in (1, 4):
                add("E", ex, ey, 1.5, 1.5, c)
        elif typ == 17 and legacy:                             # the Chess Lab's drawing: every port a ground
            turn = math.radians(-90 * int(num(r, "ORIENTATION")))
            dx, dy = math.cos(turn), math.sin(turn)
            line(x, y, x + dx * 8, y + dy * 8, w, c)
            for step, half in [(8, 5), (10, 3), (12, 1)]:
                line(x + dx * step - dy * half, y + dy * step + dx * half, x + dx * step + dy * half, y + dy * step - dx * half, w, c)
            if r.get("SHOWNETNAME", "T") == "T":
                text(x + dx * 16, y + dy * 16, r.get("TEXT", ""), 7, c)
        elif typ == 17:
            power_port(r, x, y, w, c)
        elif typ == 18:
            pw, ph = num(r, "WIDTH", 50), num(r, "HEIGHT", 10)
            rect(x, y - ph / 2, x + pw, y + ph / 2, w, c, num(r, "AREACOLOR", 16777215))
            text(x + 4, y + 3, r.get("NAME", ""), 7, c)
        elif typ == 16 and 0 <= owner < len(records):
            parent = records[owner]
            sx, sy = point(parent)
            side = int(num(r, "SIDE"))
            offset = num(r, "DISTANCEFROMTOP") * 10
            if side in (0, 1):
                sx += num(parent, "XSIZE") if side == 1 else 0
                sy += offset
            else:
                sx += offset
                sy += num(parent, "YSIZE") if side == 3 else 0
            line(sx - 3, sy, sx + 3, sy, .8, c)
            text(sx + (4 if side == 0 else -4), sy - 1, r.get("NAME", ""), 6, c, 0, 2 if side == 1 else 0)
        elif typ in (28, 209):
            if r.get("SHOWBORDER") == "T":
                rect(x, y, xx, yy, .5, c)
            s = r.get("TEXT", "") if legacy else LINK.sub(lambda m: link_text(m, names, links), r.get("TEXT", ""))
            s = s.replace("~1", "\n")
            limit = max(12, int(abs(xx - x) / (size * .55)))
            if legacy:
                rows = textwrap.wrap(s, limit)
            else:                                              # the note's own line breaks kept (Altium's ~1)
                rows = [row for part in s.split("\n") for row in (textwrap.wrap(part, limit) or [""])]
                while rows and not rows[-1]:
                    rows.pop()
            for i, t in enumerate(rows):
                text(min(x, xx) + 3, min(y, yy) + size * (i + 1), t, size, c)
        elif typ == 22:
            line(x - 2, y - 2, x + 2, y + 2, .7, c)
            line(x - 2, y + 2, x + 2, y - 2, .7, c)
        elif typ == 30:
            unsupported["embedded image / logo"] += 1
        elif typ == 5:
            unsupported["Bezier adornment"] += 1
        elif typ not in (1, 31, 39, 43, 44, 45, 46, 47, 48):
            unsupported[str(typ)] += 1
    return "\n".join(lines) + "\n", dict(counts), dict(unsupported), left_out, links


def sheets_of(source, folder):
    return sorted((source / folder).glob("*.SchDoc"), key=lambda p: (p.name != "Top.SchDoc", p.name))


def sha256(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def make_all(source, legacy=False):
    """Every file of the schematics folder as text, by name; and the labels left out, by kind."""
    files, report, sources, left_out, links = {}, {}, [], collections.Counter(), collections.Counter()
    for board, folder in BOARDS.items():
        entries, report[board] = [], []
        for i, path in enumerate(sheets_of(source, folder)):
            name = "%s_%d.schviz" % (board, i)
            text, counts, omitted, dropped, linked = export(path, legacy)
            files[name] = text
            left_out.update(dropped)
            links.update(linked)
            report[board].append({"source": Path(os.path.relpath(path, source)).as_posix(), "vectors": counts,
                                  "omitted": omitted})
            entries.append("%s\t%s" % (name, path.stem))
            sources.append("%s\t%s\t%s" % (name, Path(os.path.relpath(path, source.parent)).as_posix(), sha256(path)))
        files["%s.index.tsv" % board] = "\n".join(entries) + "\n"
    files["coverage.json"] = json.dumps(report, indent=2) + "\n"
    files["sources.tsv"] = "\n".join(sources) + "\n"
    return files, left_out, links


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--legacy", action="store_true")
    ap.add_argument("--source", type=Path, default=Path(os.environ.get("LAB_ALTIUM_DIR") or ROOT.parents[2] / "altium_files"))
    ap.add_argument("--output", type=Path, default=DEFAULT_OUT)
    args = ap.parse_args()
    source, out = args.source.resolve(), args.output
    if args.check:
        problems = []
        listed = (out / "sources.tsv").read_text(encoding="utf-8").splitlines() if (out / "sources.tsv").exists() else []
        if not listed:
            problems.append("no %s: run tools/build_schematics.py" % (out / "sources.tsv"))
        for row in listed:
            name = row.split("\t")[0]
            if not (out / name).exists():
                problems.append("missing: %s" % name)
            elif not (out / name).read_text(encoding="utf-8").startswith("SCHVIZ 1 "):
                problems.append("%s: not a SCHVIZ 1 sheet" % name)
        if source.is_dir() and not problems:                    # made again in memory: the same bytes?
            def differing(files):
                return [n for n, t in files.items() if not (out / n).exists() or (out / n).read_text(encoding="utf-8") != t]
            stale = differing(make_all(source, args.legacy)[0])
            if stale and not args.legacy and not differing(make_all(source, True)[0]):
                stale = []                                      # the folder holds the --legacy drawing
                print("(the sheets are the --legacy drawing)")
            problems += ["%s: STALE, differs from what the Altium files make now: run tools/build_schematics.py" % n
                         for n in stale]
        for p in problems:
            print(p)
        print("Schematic sheets %s (%d sheets%s)" % ("are good" if not problems else "HAVE PROBLEMS", len(listed),
                                                    "" if source.is_dir() else "; no Altium folder here, sources not compared"))
        return 1 if problems else 0
    if not source.is_dir():
        print("No Altium folder at %s (set LAB_ALTIUM_DIR or --source)" % source)
        return 1
    files, left_out, links = make_all(source, args.legacy)
    out.mkdir(parents=True, exist_ok=True)
    for name, text in files.items():
        (out / name).write_text(text, encoding="utf-8")
    for board in BOARDS:
        print("%s: %d sheets" % (board, sum(1 for n in files if n.startswith(board + "_"))))
    print("labels not on the real sheets, left out: %d (%s)" % (
        sum(left_out.values()), ", ".join("%d %s" % (n, kind) for kind, n in sorted(left_out.items()))))
    print("object links in notes: %s" % (", ".join("%d %s" % (n, kind) for kind, n in sorted(links.items())) or "none"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
