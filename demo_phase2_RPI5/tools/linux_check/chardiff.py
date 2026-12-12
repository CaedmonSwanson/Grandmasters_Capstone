#!/usr/bin/env python3
"""Does any translation unit depend on whether plain `char` is signed?

  chardiff.py REPORT_JSON OUT_DIR [CACHE_JSON]

macOS/arm64 has signed char, Linux/aarch64 has unsigned char. Each unit from a
check.py report is compiled to assembly twice for aarch64-linux (-fsigned-char
and -funsigned-char, otherwise the Makefile's flags); identical assembly proves
the unit cannot behave differently for that reason. The two compiles of a unit
are separate jobs, and the largest sources start first, so the slowest unit
(main.c) does not run its two compiles one after the other.

With CACHE_JSON, a unit whose compiler, flags and preprocessed text (in both
modes) are those of the earlier run takes that run's verdict instead of being
compiled again: the two -E passes cost a tenth of the two -S passes. Prints one
line per differing unit, writes OUT_DIR/chardiff.json (every unit: source,
flags, identical true/false/null for a failed compile, and the functions whose
code differs) and a .diff per differing unit; run.py reads the JSON file.
"""
import concurrent.futures
import difflib
import hashlib
import json
import os
import re
import shlex
import subprocess
import sys

report = json.load(open(sys.argv[1]))
out = sys.argv[2]
cache_path = sys.argv[3] if len(sys.argv) > 3 else None
os.makedirs(out, exist_ok=True)
sysroot = report["sysroot"]
base = ["clang", "--target=aarch64-linux-gnu", "--sysroot=" + sysroot,
        "-isystem", sysroot + "/usr/include/aarch64-linux-gnu", "-w", "-o", "-"]
MODES = ("-fsigned-char", "-funsigned-char")
compiler = subprocess.run(["clang", "--version"], stdout=subprocess.PIPE, text=True).stdout
with open(os.path.abspath(__file__)) as handle:
    compiler += handle.read()               # a changed comparison never reuses an old verdict


def clang(unit, mode, step):
    """The unit's output for one char signedness and step (-S assembly, -E preprocessed); None on failure."""
    flags = [flag for flag in shlex.split(unit["flags"]) if flag != "-g"]
    result = subprocess.run(base + [step] + flags + [mode, unit["source"]], cwd=report["cwd"],
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return result.stdout if result.returncode == 0 else None


def key(unit):
    """Everything the compiler sees for this unit in both modes, as one digest; None if it does not preprocess."""
    digest = hashlib.sha256((compiler + "\0" + unit["flags"]).encode())
    for mode in MODES:
        text = clang(unit, mode, "-E")
        if text is None:
            return None
        digest.update(mode.encode() + b"\0" + text)
    return digest.hexdigest()


def functions(text):
    table, name = {}, None
    for line in text.splitlines():
        match = re.match(r"^([A-Za-z_.$][\w.$]*):", line)
        if match and not match.group(1).startswith((".L", "$")):
            name = match.group(1)
        if name:
            table.setdefault(name, []).append(line)
    return table


def compare(signed, unsigned):
    """The verdict for one unit from its two assemblies (bytes, or None for a failed compile)."""
    if signed is None or unsigned is None:
        return {"identical": None, "functions": [], "diff": ""}
    if signed == unsigned:
        return {"identical": True, "functions": [], "diff": ""}
    signed, unsigned = signed.decode("utf-8", "replace"), unsigned.decode("utf-8", "replace")
    a, b = functions(signed), functions(unsigned)
    return {"identical": False, "functions": sorted(name for name in set(a) | set(b) if a.get(name) != b.get(name)),
            "diff": "\n".join(difflib.unified_diff(signed.splitlines(), unsigned.splitlines(),
                                                   "signed-char", "unsigned-char", lineterm="", n=6))}


def size(unit):
    try:
        return os.path.getsize(os.path.join(report["cwd"], unit["source"]))
    except OSError:
        return 0


seen = set()
units = []
for unit in report["units"]:
    if (unit["source"], unit["flags"]) not in seen:
        seen.add((unit["source"], unit["flags"]))
        units.append(unit)
cache = {}
if cache_path and os.path.exists(cache_path):
    try:
        cache = json.load(open(cache_path))
    except ValueError:
        cache = {}
with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
    keys = list(pool.map(key, units)) if cache_path else [None] * len(units)
    todo = sorted((i for i in range(len(units)) if keys[i] not in cache), key=lambda i: -size(units[i]))
    futures = {(i, mode): pool.submit(clang, units[i], mode, "-S") for i in todo for mode in MODES}
    assembly = {job: future.result() for job, future in futures.items()}

results, kept = [], {}
same = differ = reused = 0
for index, unit in enumerate(units):
    if (index, MODES[0]) in assembly:
        verdict = compare(assembly[(index, MODES[0])], assembly[(index, MODES[1])])
    else:
        verdict = cache[keys[index]]
        reused += 1
    if keys[index] and verdict["identical"] is not None:
        kept[keys[index]] = verdict
    if verdict["identical"] is None:
        print("COMPILE FAILED " + unit["source"])
    elif verdict["identical"]:
        same += 1
    else:
        differ += 1
        with open(os.path.join(out, unit["source"].replace("/", "_") + ".diff"), "w") as handle:
            handle.write(verdict["diff"])
        print("DIFFERS  %-44s symbols: %s" % (unit["source"], ", ".join(verdict["functions"])))
    results.append({"source": unit["source"], "flags": unit["flags"], "identical": verdict["identical"],
                    "functions": verdict["functions"]})
with open(os.path.join(out, "chardiff.json"), "w") as handle:
    json.dump(results, handle, indent=1)
if cache_path:
    with open(cache_path, "w") as handle:
        json.dump(kept, handle)
print("identical under both char signednesses: %d units; differing: %d (%d verdicts from the cache)" % (
    same, differ, reused))
