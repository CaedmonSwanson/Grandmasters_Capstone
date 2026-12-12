#!/usr/bin/env python3
"""Pre-flight aarch64-linux syntax check driven by the project's own Makefile.

  check.py --cwd DIR --out OUT --sysroot SYSROOT [--make-arg ARG]... [--target T]...
           [--extra FLAG]... [--emit-obj] [--label NAME]

The compile commands are taken from `make -n -B -k` (nothing is built or written
in DIR), so the flags are exactly the Makefile's. Each `cc ... file.c` is re-run as
  clang --target=aarch64-linux-gnu --sysroot=SYSROOT -isystem SYSROOT/usr/include/aarch64-linux-gnu
        -fsyntax-only <the Makefile's flags> file.c
Diagnostics are parsed, de-duplicated across translation units and written to
OUT/report.json and OUT/report.txt; raw compiler output goes to OUT/logs/.
"""
import argparse
import concurrent.futures
import json
import os
import re
import shlex
import subprocess
import sys

DIAG = re.compile(r"^(?P<file>[^\s:][^:]*):(?P<line>\d+):(?P<col>\d+): "
                  r"(?P<level>fatal error|error|warning|note): (?P<msg>.*)$")
FLAG = re.compile(r" \[(-W[^\]]+)\]$")
COMPILERS = ("cc", "gcc", "clang")


def make_commands(cwd, make_args, targets):
    command = ["make", "-n", "-B", "-k"] + make_args + targets
    result = subprocess.run(command, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    compiles, links, problems, others = [], [], [], []
    for line in result.stderr.splitlines():
        if line.strip():
            problems.append(line.strip())
    for line in result.stdout.splitlines():
        line = line.strip()
        if not line:
            continue
        try:
            words = shlex.split(line)
        except ValueError:
            others.append(line)
            continue
        if not words or words[0] not in COMPILERS:
            if not line.startswith(("mkdir", "touch")):
                others.append(line)
            continue
        flags, sources, objects, libs, output = [], [], [], [], None
        index = 1
        while index < len(words):
            word = words[index]
            if word == "-o":
                output = words[index + 1]
                index += 2
                continue
            if word in ("-include", "-isystem", "-I", "-D", "-x") and index + 1 < len(words):
                flags += [word, words[index + 1]]
                index += 2
                continue
            if word == "-c":
                pass
            elif word.startswith("-l"):
                libs.append(word)
            elif word.endswith(".c"):
                sources.append(word)
            elif word.endswith((".o", ".a")):
                objects.append(word)
            else:
                flags.append(word)
            index += 1
        for source in sources:
            compiles.append({"source": source, "flags": flags, "output": output, "line": line,
                             "single": "-c" in words})
        if not sources or "-c" not in words:
            links.append({"output": output, "objects": objects, "sources": sources, "libs": libs, "line": line})
    return compiles, links, problems, others, " ".join(command)


def classify(path, cwd, roots):
    absolute = os.path.normpath(os.path.join(cwd, path))
    for name, root in roots:
        if absolute == root or absolute.startswith(root + os.sep):
            return name
    relative = os.path.relpath(absolute, cwd)
    if relative.startswith(".."):
        return "outside"
    if relative.startswith("vendor" + os.sep):
        return "vendor"
    if relative.startswith("external" + os.sep) or os.sep + "external" + os.sep in relative:
        return "vendor"
    return "project"


def run_one(job):
    result = subprocess.run(job["argv"], cwd=job["cwd"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    with open(job["log"], "w") as handle:
        handle.write("$ " + " ".join(shlex.quote(a) for a in job["argv"]) + "\n" + result.stdout)
    return job, result.returncode, result.stdout


def parse_deps(path):
    try:
        text = open(path).read()
    except OSError:
        return []
    text = text.replace("\\\n", " ")
    _, _, rest = text.partition(":")
    return [item.replace("\\ ", " ") for item in re.findall(r"(?:[^\s\\]|\\.)+", rest)]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cwd", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--sysroot", required=True)
    parser.add_argument("--make-arg", action="append", default=[])
    parser.add_argument("--target", action="append", default=[])
    parser.add_argument("--extra", action="append", default=[])
    parser.add_argument("--root", action="append", default=[], help="NAME=DIR classification root")
    parser.add_argument("--emit-obj", action="store_true")
    parser.add_argument("--project-is-vendor", action="store_true", help="classify every in-tree file as vendor")
    parser.add_argument("--label", default="")
    args = parser.parse_args()

    cwd = os.path.abspath(args.cwd)
    out = os.path.abspath(args.out)
    sysroot = os.path.abspath(args.sysroot)
    for sub in ("logs", "deps", "obj"):
        os.makedirs(os.path.join(out, sub), exist_ok=True)
    roots = [("sysroot", sysroot)]
    for item in args.root:
        name, _, folder = item.partition("=")
        roots.append((name, os.path.abspath(folder)))
    resource = subprocess.run(["clang", "-print-resource-dir"], stdout=subprocess.PIPE, text=True).stdout.strip()
    roots.append(("clang", resource))

    compiles, links, problems, others, make_line = make_commands(cwd, args.make_arg, args.target)
    base = ["clang", "--target=aarch64-linux-gnu", "--sysroot=" + sysroot,
            "-isystem", sysroot + "/usr/include/aarch64-linux-gnu",
            "-fno-color-diagnostics", "-ferror-limit=0"]
    jobs = []
    seen = {}
    for number, item in enumerate(compiles):
        key = (item["source"], tuple(item["flags"]))
        if key in seen:
            continue
        seen[key] = True
        tag = "%03d_%s" % (number, item["source"].replace("/", "_"))
        dep = os.path.join(out, "deps", tag + ".d")
        argv = base + ["-fsyntax-only", "-MD", "-MF", dep] + item["flags"] + args.extra + [item["source"]]
        jobs.append({"argv": argv, "cwd": cwd, "log": os.path.join(out, "logs", tag + ".log"),
                     "source": item["source"], "flags": item["flags"], "dep": dep, "tag": tag, "kind": "syntax"})
        if args.emit_obj:
            obj = os.path.join(out, "obj", tag + ".o")
            argv = base + ["-c", "-w"] + item["flags"] + [item["source"], "-o", obj]
            jobs.append({"argv": argv, "cwd": cwd, "log": os.path.join(out, "logs", tag + ".obj.log"),
                         "source": item["source"], "flags": item["flags"], "obj": obj, "tag": tag, "kind": "obj",
                         "make_output": item["output"] if item["single"] else None})

    units, diagnostics, deps, objects, unparsed = [], {}, {}, [], []
    with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
        for job, code, text in pool.map(run_one, jobs):
            if job["kind"] == "obj":
                objects.append({"source": job["source"], "obj": job["obj"], "ok": code == 0,
                                "make_output": job["make_output"], "flags": job["flags"]})
                if code != 0:
                    unparsed.append("object emission failed: " + job["source"] + " (see " + job["log"] + ")")
                continue
            counts = {"error": 0, "warning": 0}
            current = None
            for line in text.splitlines():
                match = DIAG.match(line)
                if not match:
                    if current is not None and not line.startswith(("In file included", "                 from")):
                        current["context"].append(line)
                    continue
                level = match.group("level")
                if level == "note":
                    if current is not None:
                        current["notes"].append("%s:%s: %s" % (match.group("file"), match.group("line"), match.group("msg")))
                    continue
                message = match.group("msg")
                flag = FLAG.search(message)
                level = "error" if level == "fatal error" else level
                counts[level] += 1
                key = (match.group("file"), int(match.group("line")), int(match.group("col")), level, message)
                current = diagnostics.setdefault(key, {
                    "file": match.group("file"), "line": int(match.group("line")), "col": int(match.group("col")),
                    "level": level, "fatal": match.group("level") == "fatal error", "message": message,
                    "flag": flag.group(1) if flag else "",
                    "where": "vendor" if args.project_is_vendor and classify(match.group("file"), cwd, roots) == "project"
                    else classify(match.group("file"), cwd, roots),
                    "units": [], "notes": [], "context": []})
                if job["source"] not in current["units"]:
                    current["units"].append(job["source"])
            units.append({"source": job["source"], "flags": " ".join(job["flags"]), "exit": code,
                          "errors": counts["error"], "warnings": counts["warning"], "log": job["log"]})
            if code != 0 and counts["error"] == 0:
                unparsed.append("clang exit %d without a parsed error: %s (see %s)" % (code, job["source"], job["log"]))
            for header in parse_deps(job["dep"]):
                where = classify(header, cwd, roots)
                deps.setdefault(where, {}).setdefault(os.path.normpath(os.path.join(cwd, header)), []).append(job["source"])

    ordered = sorted(diagnostics.values(), key=lambda d: (d["where"], d["level"], d["file"], d["line"], d["col"]))
    report = {"label": args.label, "cwd": cwd, "sysroot": sysroot, "make": make_line, "extra": args.extra,
              "make_problems": problems, "other_commands": others, "links": links, "units": units,
              "diagnostics": ordered, "objects": objects, "unparsed": unparsed,
              "deps": {where: sorted(paths) for where, paths in deps.items()}}
    with open(os.path.join(out, "report.json"), "w") as handle:
        json.dump(report, handle, indent=1)

    lines = ["# %s" % (args.label or cwd), "# %s  (cwd %s)" % (make_line, cwd), "# sysroot %s" % sysroot,
             "# extra flags: %s" % (" ".join(args.extra) or "(none)"), ""]
    for problem in problems:
        lines.append("MAKE: " + problem)
    failed = [unit for unit in units if unit["exit"] != 0]
    lines.append("translation units checked: %d, failing: %d" % (len(units), len(failed)))
    for unit in sorted(units, key=lambda u: u["source"]):
        lines.append("  %-4s %-46s errors=%d warnings=%d   [%s]" % (
            "FAIL" if unit["exit"] else "ok", unit["source"], unit["errors"], unit["warnings"], unit["flags"]))
    for where in ("project", "outside", "vendor", "sysroot", "bundle", "clang"):
        for level in ("error", "warning"):
            chosen = [d for d in ordered if d["where"] == where and d["level"] == level]
            if not chosen:
                continue
            lines += ["", "== %s %ss: %d ==" % (where, level, len(chosen))]
            if where != "project" and level == "warning":
                tally = {}
                for d in chosen:
                    tally[d["flag"] or "(no flag)"] = tally.get(d["flag"] or "(no flag)", 0) + 1
                lines.append("  " + ", ".join("%s x%d" % item for item in sorted(tally.items())))
                continue
            for d in chosen:
                lines.append("%s:%d:%d: %s: %s" % (d["file"], d["line"], d["col"], d["level"], d["message"]))
                lines.append("      units: " + ", ".join(d["units"]))
                for extra in d["context"][:3]:
                    lines.append("      | " + extra)
                for note in d["notes"][:4]:
                    lines.append("      note: " + note)
    for item in unparsed:
        lines.append("UNPARSED: " + item)
    with open(os.path.join(out, "report.txt"), "w") as handle:
        handle.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
