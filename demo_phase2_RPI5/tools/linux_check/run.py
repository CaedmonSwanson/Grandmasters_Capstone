#!/usr/bin/env python3
"""The Linux check: both projects' C code compiled for the Pis' Linux on this Mac, with no network.

  run.py --sysroot DIR --out DIR [--image IMAGE] [--strict]     (make check_linux runs it)

Code that builds on this Mac can still fail on a Pi: Linux headers declare other things, plain
char is unsigned there, and the Pis' compiler sees other #if branches. This check runs check.py on
both projects with clang for aarch64 Linux against the Pis' own headers (the sysroot that
sysroot.py copies out of an SD card image): this project for `all`, `secondary` and every target
the lanes list in LINUX_CHECK_TARGETS, and ../demo_phase2_RPI3B for `all`, `build/link_test` and,
once it exists, `build/companion_preview`. The compile commands come from each Makefile's own
Linux branch (make -n -B -k UNAME=Linux), so no list is kept here and nothing is built. It prints
the units checked and failing and every error and warning in our code with file and line, and
ends with status 1 on a failing unit, a warning in our code or a make problem.

Then chardiff.py compiles every unit twice (char signed, as on this Mac, and unsigned, as on the
Pis) and the functions whose code differs and that are not in char_baseline.txt are listed for
review: they may treat a byte of 128 or more differently on a Pi. That list is not a failure.
Without a ready sysroot the check makes one from --image; with no image it prints
LINUX CHECK SKIPPED: no OS image and passes, or fails with --strict (the deploy).

The link pre-flight is a later step, by hand (it replaced recheck.sh's last part): check.py with
--emit-obj on the Pi 3B+ project, and on its vendor/raylib/src with --project-is-vendor and raylib's
own arguments (UNAMEOS=Linux PLATFORM=PLATFORM_DESKTOP RAYLIB_LIBTYPE=STATIC
GRAPHICS=GRAPHICS_API_OPENGL_21 "CUSTOM_CFLAGS=-idirafter <the bundle>"), then linkcheck.py on the two
reports with build/linux_sysroot/usr/lib/aarch64-linux-gnu. On 2026-12-06 it resolved the X11 line
but for libgcc's seven long-double helpers (gcc adds them); the direct-to-display lines need raylib's
DRM copy, which only a Pi builds.
"""
import argparse
import concurrent.futures
import json
import os
import shutil
import subprocess
import sys
import time

sys.dont_write_bytecode = True          # no __pycache__ beside the tools
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import sysroot as sysroot_tool  # noqa: E402  (sysroot.py beside this file)

PI5 = os.path.dirname(os.path.dirname(HERE))
PI3B = os.path.join(os.path.dirname(PI5), "demo_phase2_RPI3B")
BASELINE = os.path.join(HERE, "char_baseline.txt")
OURS = ("project", "outside")           # check.py's names for diagnostics in our own files


# ---- the sysroot ----------------------------------------------------------------------------
def ready(folder):
    """READY's "key value" lines as a dict; None while the folder is not ready."""
    try:
        with open(os.path.join(folder, "READY")) as handle:
            lines = [line.rstrip("\n") for line in handle if not line.startswith("#")]
    except OSError:
        return None
    return dict(line.split(" ", 1) for line in lines if " " in line)


def prepare(folder, image):
    """(READY's fields, "") with the sysroot made now from IMAGE when needed, or (None, why) when the
    check must be skipped. A sysroot made from another image than IMAGE is made again (or the check is
    skipped when IMAGE is missing); one copied from a Pi (sysroot.py --from-host) is used as it is."""
    fields = ready(folder)
    if fields and ("host" in fields or not image or fields.get("image") == os.path.abspath(image)):
        return fields, ""
    if not image or not os.path.isfile(image):
        if fields:
            return None, "the sysroot in %s was made from %s" % (folder, fields.get("image", "another image"))
        return None, "no sysroot ready in " + folder
    started = time.time()
    sysroot_tool.build(folder, lambda copy: sysroot_tool.from_image(image, copy, True))
    print("made the sysroot %s from %s in %.1f s" % (folder, image, time.time() - started))
    return ready(folder), ""


# ---- one project ----------------------------------------------------------------------------
def make_list(project, name):
    """A list variable of the project's Makefile as the Linux branch sees it (make print-NAME)."""
    result = subprocess.run(["make", "-s", "--no-print-directory", "UNAME=Linux", "print-" + name], cwd=project,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if result.returncode != 0:
        raise SystemExit("make print-%s failed in %s:\n%s" % (name, project, result.stderr))
    return result.stdout.split()


def check(label, project, targets, sysroot, out):
    """check.py on one project, then chardiff.py when every unit compiled. Returns the results."""
    folder = os.path.join(out, label)
    command = [sys.executable, "-I", os.path.join(HERE, "check.py"), "--cwd", project, "--out", folder,
               "--sysroot", sysroot, "--root", "bundle=" + os.path.join(project, "vendor/linux_headers/include"),
               "--make-arg", "UNAME=Linux", "--label", label]
    for target in targets:
        command += ["--target", target]
    started = time.time()
    with open(os.path.join(out, label + ".txt"), "w") as log:
        status = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT).returncode
    seconds = time.time() - started
    try:
        with open(os.path.join(folder, "report.json")) as handle:
            report = json.load(handle)
    except (OSError, ValueError):
        report = None
    chars, char_log, char_seconds = None, os.path.join(out, "char_" + label + ".txt"), 0.0
    if report and report["units"] and not any(unit["exit"] for unit in report["units"]):
        char_folder = os.path.join(out, "char_" + label)
        started = time.time()
        with open(char_log, "w") as log:     # the cache stays between runs: unchanged units are not compiled again
            subprocess.run([sys.executable, "-I", os.path.join(HERE, "chardiff.py"), os.path.join(folder, "report.json"),
                            char_folder, os.path.join(out, "char_cache_" + label + ".json")],
                           stdout=log, stderr=subprocess.STDOUT)
        char_seconds = time.time() - started
        try:
            with open(os.path.join(char_folder, "chardiff.json")) as handle:
                chars = json.load(handle)
        except (OSError, ValueError):
            chars = None
    return {"label": label, "project": project, "status": status, "report": report, "chars": chars,
            "seconds": seconds, "char_seconds": char_seconds, "log": os.path.join(out, label + ".txt"),
            "char_log": char_log}


def summary(result):
    """Prints one project's result. Returns the reasons it failed (an empty list: it passed)."""
    name, report = os.path.basename(result["project"]), result["report"]
    if report is None:
        print("%s: check.py ended with status %d and no report (see %s)" % (name, result["status"], result["log"]))
        return ["%s: no report" % name]
    failing = [unit for unit in report["units"] if unit["exit"]]
    ours = [d for d in report["diagnostics"] if d["where"] in OURS]
    shown = [d for d in report["diagnostics"] if d["where"] in OURS or d["level"] == "error"]
    print("%s: %d units checked, %d failing, %d errors and %d warnings in our code (%.1f s; char %.1f s)" % (
        name, len(report["units"]), len(failing), sum(d["level"] == "error" for d in ours),
        sum(d["level"] == "warning" for d in ours), result["seconds"], result["char_seconds"]))
    for unit in sorted(failing, key=lambda u: u["source"]):
        written = not os.path.exists(os.path.join(result["project"], unit["source"]))
        print("  FAIL " + unit["source"] + ("  (missing: a file the build writes; make it first)" if written else ""))
    for d in shown:                     # every error, wherever it is, and our own warnings
        print("  %s:%d:%d: %s: %s" % (d["file"], d["line"], d["col"], d["level"], d["message"]))
        if d["units"] != [d["file"]]:
            print("      in " + ", ".join(d["units"]))
    quiet = len(report["diagnostics"]) - len(shown)
    if quiet:
        print("  (%d warnings in vendor or system headers, not counted: %s)" % (quiet, result["log"]))
    if report["units"] and not failing and result["chars"] is None:
        print("  (the plain char comparison did not finish: %s)" % result["char_log"])
    reasons = []
    if not report["units"]:
        reasons.append("%s: no unit found" % name)
    if failing:
        reasons.append("%s: %d failing unit%s" % (name, len(failing), "" if len(failing) == 1 else "s"))
    if any(d["level"] == "warning" for d in ours):
        reasons.append("%s: warnings in our code" % name)
    for problem in report["make_problems"] + report["unparsed"]:
        print("  MAKE: " + problem)
        reasons.append("%s: %s" % (name, problem))
    return reasons


# ---- plain char ----------------------------------------------------------------------------
def baseline():
    """(source, function) pairs already reviewed: char_baseline.txt, one "source function" a line."""
    known = set()
    with open(BASELINE) as handle:
        for line in handle:
            words = line.split("#", 1)[0].split()
            if len(words) >= 2:
                known.add((words[0], words[1]))
    return known


def char_review(results):
    """Prints the functions whose code depends on char's sign and that nobody has reviewed yet."""
    known, seen, failed, compared = baseline(), set(), [], []
    for result in results:
        if result["chars"] is None:
            continue
        compared.append(os.path.basename(result["project"]))
        for unit in result["chars"]:
            if unit["identical"] is None:
                failed.append(unit["source"])
            for function in unit["functions"]:
                seen.add((unit["source"], function))
    if not compared:
        print("plain char: not compared (a unit failed)")
        return
    new = sorted(seen - known)
    print("plain char (signed on this Mac, unsigned on the Pis) in %s: %d functions differ, %d of them reviewed "
          "(tools/linux_check/char_baseline.txt)" % (" and ".join(compared), len(seen), len(seen & known)))
    for source, function in new:
        print("  TO REVIEW %s: %s" % (source, function))
    for source in sorted(set(failed)):
        print("  (not compared: %s did not compile to assembly)" % source)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--sysroot", required=True, help="the sysroot folder (made by sysroot.py)")
    parser.add_argument("--out", required=True, help="where the reports go (e.g. build/linux_check)")
    parser.add_argument("--image", help="the OS image to make the sysroot from when it is not ready")
    parser.add_argument("--strict", action="store_true", help="a skip (no sysroot, no image) fails")
    args = parser.parse_args()
    for name in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL", "MAKEOVERRIDES"):
        os.environ.pop(name, None)      # the dry runs must not see the calling make's jobs or variables

    fields, why = prepare(args.sysroot, args.image)
    if fields is None:
        print("LINUX CHECK SKIPPED: no OS image (%s); %s" % (args.image, why))
        if args.strict:
            print("LINUX CHECK FAILED: a skip is not allowed here (STRICT)")
            return 1
        return 0
    source = fields.get("image") or "host " + fields.get("host", "?")
    print("LINUX CHECK against %s (%s; sysroot %s)" % (fields.get("release", "unknown release"), source, args.sysroot))

    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    for label in ("rpi5", "rpi3b"):         # this check's own results only: a fresh run each time
        for name in (label, "char_" + label):
            shutil.rmtree(os.path.join(out, name), ignore_errors=True)
    pi3b_targets = ["all", "build/link_test"]
    if os.path.isfile(os.path.join(PI3B, "tools/companion_preview.c")):
        pi3b_targets.append("build/companion_preview")
    jobs = [("rpi5", PI5, ["all", "secondary"] + make_list(PI5, "LINUX_CHECK_TARGETS")),
            ("rpi3b", PI3B, pi3b_targets)]
    sysroot = os.path.abspath(args.sysroot)
    with concurrent.futures.ThreadPoolExecutor(max_workers=2) as pool:
        results = list(pool.map(lambda job: check(job[0], job[1], job[2], sysroot, out), jobs))

    reasons = []
    for result in results:
        reasons += summary(result)
    char_review(results)
    if reasons:
        print("LINUX CHECK FAILED: " + "; ".join(reasons))
        print("(reports: %s/rpi5/report.txt and %s/rpi3b/report.txt)" % (args.out, args.out))
        return 1
    print("LINUX CHECK PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
