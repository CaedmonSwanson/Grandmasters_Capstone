#!/usr/bin/env python3
"""rf_team.py - the team's own RF data, as small text extracts the build can read.

The team simulated the reader's matching network in Qucs (final/team_data/antenna_prj,
100-differential.sch and its 5.7 MB result 100-differential.dat). This reads that dataset and
writes visual_lab/rf/team_sweep.conf: the simulation's parameters, its own input impedance at
13.56 MHz (Zrtoz), S[1,1] (port P1, reference 50 ohm) and dB(S[4,3]) (the file's dBS21: from the
chip's port to the antenna) at every one of its 1,001 frequencies. tools/rf_data.c puts the points
inside the pages' band into the data file, and the Smith and Bode pages draw them as the team's
curves beside our model (CONTRACT.md 5.19, DECISIONS 12). It also prints the cells of the team's
work sheets (--sheets), from which visual_lab/rf/team_values.conf is typed by hand.

  tools/rf_team.py --dat FILE.dat --out FILE.conf     write the extract
  tools/rf_team.py --check [--dat FILE.dat]           the committed extract's figures; with the
                                                      dataset there, extract again and compare
  tools/rf_team.py --sheets FILE.xlsx                 every cell of a workbook, sheet by sheet

A Qucs dataset is text: "<indep NAME N>" or "<dep NAME INDEP>", one value a line, then "</indep>"
or "</dep>"; a real value is "+1.5e+06", a complex one "+a+jb" or "+a-jb". Python 3, standard
library only (zipfile and xml.etree for the workbooks); nothing leaves this machine.
"""
import argparse
import hashlib
import math
import os
import re
import sys
import time
import zipfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXTRACT = ROOT / "visual_lab" / "rf" / "team_sweep.conf"
CARRIER_HZ = 13.56e6
PARAMS = ("Lant1 Rant1 Cant1 Rq_s Rq_p Cs1 Cp1 Lemc1 RLemc1 Cemc1 Rtran Cofftran Zchip Zmatch "
          "Cvdr1 Cvdr2").split()


def number(text):
    """A Qucs value: a real number, or a complex one written +a+jb / +a-jb."""
    text = text.strip()
    if "j" not in text:
        return float(text)
    m = re.fullmatch(r"([+-]?[0-9.]+(?:e[+-]?\d+)?)([+-])j([0-9.]+(?:e[+-]?\d+)?)", text)
    if not m:
        raise ValueError("not a Qucs number: " + text)
    imag = float(m.group(3))
    return complex(float(m.group(1)), imag if m.group(2) == "+" else -imag)


def read_dataset(path):
    """The dataset's blocks: name -> (kind, index name or None, list of values); and its header."""
    blocks, header = {}, ""
    name = None
    with open(path, encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("<Qucs Dataset"):
                header = line.strip("<>")
            elif line.startswith("<indep ") or line.startswith("<dep "):
                parts = line.strip("<>").split()
                kind, name = parts[0], parts[1]
                blocks[name] = (kind, parts[2] if kind == "dep" else None, [])
            elif line.startswith("</"):
                name = None
            elif name and line:
                blocks[name][2].append(number(line))
    return blocks, header


def db(value):
    return 20 * math.log10(abs(value))


def extract(dat):
    """The text of team_sweep.conf for one dataset."""
    blocks, header = read_dataset(dat)
    for need in ("Zrtoz", "frequency", "S[1,1]", "S[4,3]"):
        if need not in blocks:
            raise SystemExit("rf_team: %s has no %s block" % (dat, need))
    freq = blocks["frequency"][2]
    s11, s43 = blocks["S[1,1]"][2], blocks["S[4,3]"][2]
    if not (len(freq) == len(s11) == len(s43)):
        raise SystemExit("rf_team: the S blocks and the frequencies differ in length")
    data = Path(dat).read_bytes()
    when = time.strftime("%Y-%m-%d", time.localtime(os.path.getmtime(dat)))
    zin = blocks["Zrtoz"][2][0]
    lines = ["TEAMSWEEP\t1",
             "# The team's Qucs simulation of the reader's matching network (final/team_data/antenna_prj).",
             "# Written by tools/rf_team.py; do not edit by hand. S[1,1]: port P1, reference Zmatch;",
             "# s43 is the file's dBS21 = dB(S[4,3]), from port 3 (Zchip) to port 4 (Rant1).",
             "source\t%s\t%s\t%s\t%d bytes\tsha256 %s" % (Path(dat).name, header, when, len(data),
                                                          hashlib.sha256(data).hexdigest())]
    for p in PARAMS:
        if p in blocks:
            lines.append("param\t%s\t%.10g" % (p, blocks[p][2][0].real if isinstance(blocks[p][2][0], complex)
                                                else blocks[p][2][0]))
    lines.append("zin\t%.4f\t%.4f" % (zin.real, zin.imag))
    lines.append("s11\t%d" % len(freq))
    lines += ["%.0f\t%.9f\t%.9f" % (f, complex(s).real, complex(s).imag) for f, s in zip(freq, s11)]
    lines.append("s43\t%d" % len(freq))
    lines += ["%.0f\t%.6f" % (f, db(s)) for f, s in zip(freq, s43)]
    lines.append("end")
    return "\n".join(lines) + "\n"


def read_extract(path):
    """team_sweep.conf back: zin, s11 [(hz, complex)], s43 [(hz, dB)], the source line."""
    out = {"zin": None, "s11": [], "s43": [], "source": ""}
    block, left = None, 0
    for line in Path(path).read_text().splitlines():
        if line.startswith("#") or not line.strip():
            continue
        f = line.split("\t")
        if left:
            if block == "s11":
                out["s11"].append((float(f[0]), complex(float(f[1]), float(f[2]))))
            else:
                out["s43"].append((float(f[0]), float(f[1])))
            left -= 1
        elif f[0] in ("s11", "s43"):
            block, left = f[0], int(f[1])
        elif f[0] == "zin":
            out["zin"] = complex(float(f[1]), float(f[2]))
        elif f[0] == "source":
            out["source"] = " ".join(f[1:4])
    return out


def crossing(points, level, start, step):
    """Walk from index start by step until the curve drops below level: the Hz where it crosses
    (linear between the two samples, in dB) and the first sample outside."""
    i = start
    while 0 <= i + step < len(points) and points[i + step][1] >= level:
        i += step
    if not 0 <= i + step < len(points):
        return None, None
    (f0, d0), (f1, d1) = points[i], points[i + step]
    return f0 + (level - d0) / (d1 - d0) * (f1 - f0), f1


def figures(ex):
    """Zin at the carrier, the peak of s43, its level at the carrier, its 3 dB points."""
    s43 = ex["s43"]
    k = max(range(len(s43)), key=lambda i: s43[i][1])
    peak_hz, peak = s43[k]
    j = min(range(len(s43)), key=lambda i: abs(s43[i][0] - CARRIER_HZ))
    low, low_sample = crossing(s43, peak - 3, k, -1)
    high, high_sample = crossing(s43, peak - 3, k, +1)
    return {"zin": ex["zin"], "peak_hz": peak_hz, "peak_db": peak,
            "carrier_hz": s43[j][0], "carrier_db": s43[j][1] - peak,
            "low_hz": low, "high_hz": high, "low_sample_hz": low_sample, "high_sample_hz": high_sample,
            "points": (len(ex["s11"]), len(s43))}


def check(dat):
    if not EXTRACT.exists():
        print("rf_team: %s is missing" % EXTRACT)
        return 1
    status = 0
    if dat and Path(dat).exists():
        same = extract(dat) == EXTRACT.read_text()
        print("rf_team: extracted again from %s: %s" % (dat, "the same as the committed file" if same else "DIFFERENT"))
        status = 0 if same else 1
    else:
        print("rf_team: the team's dataset is not here (%s); the committed extract is checked alone" % (dat or "no --dat"))
    ex = read_extract(EXTRACT)
    f = figures(ex)
    print("source %s" % ex["source"])
    print("Zin %.2f %s j%.2f ohm (the file's Zrtoz at 13.56 MHz)" % (f["zin"].real, "-" if f["zin"].imag < 0 else "+", abs(f["zin"].imag)))
    print("peak of dB(S[4,3]) %.3f MHz, %.2f dB; %.2f dB lower at %.3f MHz (the sample nearest the carrier)"
          % (f["peak_hz"] / 1e6, f["peak_db"], -f["carrier_db"], f["carrier_hz"] / 1e6))
    print("3 dB points %.3f and %.3f MHz (between samples); the first samples outside %.3f and %.3f MHz"
          % (f["low_hz"] / 1e6, f["high_hz"] / 1e6, f["low_sample_hz"] / 1e6, f["high_sample_hz"] / 1e6))
    print("%d points in s11, %d in s43" % f["points"])
    return status


# ---- workbooks: every cell, as the sheet shows its value ----

NS = {"m": "http://schemas.openxmlformats.org/spreadsheetml/2006/main",
      "r": "http://schemas.openxmlformats.org/officeDocument/2006/relationships"}


def sheets(path):
    with zipfile.ZipFile(path) as z:
        shared = []
        if "xl/sharedStrings.xml" in z.namelist():
            for si in ET.fromstring(z.read("xl/sharedStrings.xml")).findall("m:si", NS):
                shared.append("".join(t.text or "" for t in si.iter("{%s}t" % NS["m"])))
        book = ET.fromstring(z.read("xl/workbook.xml"))
        rels = ET.fromstring(z.read("xl/_rels/workbook.xml.rels"))
        target = {r.get("Id"): r.get("Target") for r in rels}
        for s in book.find("m:sheets", NS):
            rid = s.get("{%s}id" % NS["r"])
            part = target[rid].lstrip("/")
            part = part if part.startswith("xl/") else "xl/" + part
            print("== sheet %s (%s)" % (s.get("name"), part))
            for c in ET.fromstring(z.read(part)).iter("{%s}c" % NS["m"]):
                v, f = c.find("m:v", NS), c.find("m:f", NS)
                value = v.text if v is not None else ""
                if c.get("t") == "s" and value:
                    value = shared[int(value)]
                inline = c.find("m:is", NS)
                if inline is not None:
                    value = "".join(t.text or "" for t in inline.iter("{%s}t" % NS["m"]))
                if value or f is not None:
                    print("%-6s %s%s" % (c.get("r"), value, ("    = " + f.text) if f is not None and f.text else ""))


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--dat")
    ap.add_argument("--out")
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--sheets")
    a = ap.parse_args()
    if a.sheets:
        sheets(a.sheets)
        return 0
    if a.check:
        return check(a.dat)
    if a.dat and a.out:
        if not Path(a.dat).exists():
            print("rf_team: %s is not here; nothing written" % a.dat)
            return 0
        Path(a.out).write_text(extract(a.dat))
        print("rf_team: wrote %s" % a.out)
        return 0
    ap.print_usage()
    return 2


if __name__ == "__main__":
    sys.exit(main())
