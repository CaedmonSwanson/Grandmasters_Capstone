#!/usr/bin/env python3
"""check_talk_facts.py: every hardware fact the talk shows is still in the file it comes from.

  python3 -B tools/check_talk_facts.py [--chessboard DIR] [--list | --self-test]   (make check_talk_hw)

The hardware slides' captions take their claims from visual_lab/talk/hw_facts.h: rows of
{id, text, file, needle} (deck_hw.md 2.13), one row for each file a fact comes from. This opens each
row's file and fails when its needle is not there, so a change in the firmware or in the design files
cannot leave a false caption on the CRT. A needle is looked for with every run of white space taken
as one space, and where it starts or ends with a letter or a digit it must stand as a whole word there.

Files: chessboard_play/... is the chessboard's firmware, the team's repository: --chessboard DIR, else
the variable LAB_CHESSBOARD_FW, else the first of ../../../chessboard_play and ../chessboard_play
that exists (the places the source viewer looks, code.md 2.9); control_board_fw/... and
demo_phase2_RPI3B/... are the folders beside this project; every other path is in demo_phase2_RPI5.
The table must also be well formed: ids F01 to F31 and F33 present (deck_hw.md's), one text for one
id, every field filled. --list prints the table; --self-test runs the check on made-up tables in a
temporary folder and makes sure it fails where it should. Exit status 0 when every needle is found,
1 when one is not, a file is missing or the table is malformed, 2 for a wrong command line. Standard
library only.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]                  # demo_phase2_RPI5
TABLE = ROOT / "visual_lab" / "talk" / "hw_facts.h"
REQUIRED = ["F%02d" % n for n in range(1, 34) if n != 32]   # deck_hw.md 2.13's facts
STRING = r'"(?:[^"\\]|\\.)*"'
ROW = re.compile(r'^\s*\{\s*(%s)\s*,\s*(%s|[A-Z_][A-Z0-9_]*)\s*,\s*(%s)\s*,\s*(%s)\s*\},?\s*$' % (STRING, STRING, STRING, STRING))
DEFINE = re.compile(r'^\s*#define\s+([A-Z_][A-Z0-9_]*)\s+(%s)\s*$' % STRING)
ID = re.compile(r'^F\d\d(-[A-Z0-9]+)?$')


def c_string(literal):
    """The text of a C string literal (the escapes the table may use: \\" \\\\ \\n \\t)."""
    body, out, i = literal[1:-1], [], 0
    while i < len(body):
        if body[i] == "\\" and i + 1 < len(body):
            out.append({"n": "\n", "t": "\t"}.get(body[i + 1], body[i + 1]))
            i += 2
        else:
            out.append(body[i])
            i += 1
    return "".join(out)


def read_table(path):
    """(rows, problems): rows as dicts with the header's line numbers, from the hw_facts[] initializer."""
    rows, problems, macros, inside = [], [], {}, False
    for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        define = DEFINE.match(line)
        if define:
            macros[define.group(1)] = c_string(define.group(2))
        if "hw_facts[]" in line and "=" in line:
            inside = True
            continue
        if not inside:
            continue
        if line.strip().startswith("};"):
            inside = False
            continue
        if not line.strip().startswith("{"):
            continue                                        # comments and blank lines between the rows
        match = ROW.match(line)
        if not match:
            problems.append("hw_facts.h:%d: a row this tool cannot read" % number)
            continue
        text = match.group(2)
        if text.startswith('"'):
            text = c_string(text)
        elif text in macros:
            text = macros[text]
        else:
            problems.append("hw_facts.h:%d: %s is not a #define of a string in the header" % (number, text))
            continue
        rows.append({"line": number, "id": c_string(match.group(1)), "text": text,
                     "file": c_string(match.group(3)), "needle": c_string(match.group(4))})
    return rows, problems


def chessboard_tree(given):
    """The chessboard firmware's folder, or None: the one given (it must exist), else the first of
    LAB_CHESSBOARD_FW and the two usual places that exists."""
    if given:
        if not Path(given).is_dir():
            print("check_talk_facts.py: --chessboard %s is not a folder" % given, file=sys.stderr)
            sys.exit(2)
        return Path(given).resolve()
    places = [os.environ.get("LAB_CHESSBOARD_FW", ""), str(ROOT / "../../../chessboard_play"), str(ROOT / "../chessboard_play")]
    for place in places:
        if place and Path(place).is_dir():
            return Path(place).resolve()
    return None


def where(file, chessboard, root):
    """The real path of a table file name (see the header comment for the four kinds)."""
    head, _, rest = file.partition("/")
    if head == "chessboard_play":
        return chessboard / rest if chessboard else None
    if head in ("control_board_fw", "demo_phase2_RPI3B"):
        return root.parent / file
    return root / file


def flat(text):
    """Every run of white space (line ends too) as one space."""
    return " ".join(text.split())


def found(needle, text):
    """The needle is in the text, standing as a whole word where it begins or ends with a letter or digit."""
    start = text.find(needle)
    while start >= 0:
        end = start + len(needle)
        open_ok = not needle[0].isalnum() or start == 0 or not text[start - 1].isalnum()
        close_ok = not needle[-1].isalnum() or end == len(text) or not text[end].isalnum()
        if open_ok and close_ok:
            return True
        start = text.find(needle, start + 1)
    return False


def head_of(folder):
    """The short commit a git folder is at, for the log; "" when it cannot be had."""
    try:
        done = subprocess.run(["git", "-C", str(folder), "rev-parse", "--short", "HEAD"],
                              stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, timeout=10)
        return done.stdout.strip() if done.returncode == 0 else ""
    except (OSError, subprocess.SubprocessError):
        return ""


def check(table, chessboard, root):
    """(lines to print, status): the table's own rules, then every needle in its file."""
    rows, problems = read_table(table)
    texts = {}
    for row in rows:
        for field in ("id", "text", "file", "needle"):
            if not row[field].strip():
                problems.append("hw_facts.h:%d: an empty %s" % (row["line"], field))
        if not ID.match(row["id"]):
            problems.append("hw_facts.h:%d: the id %r is not F, two digits and maybe -WORD" % (row["line"], row["id"]))
        if texts.setdefault(row["id"], row["text"]) != row["text"]:
            problems.append("hw_facts.h:%d: %s has another text than its first row" % (row["line"], row["id"]))
    for fact in REQUIRED:
        if fact not in texts:
            problems.append("hw_facts.h: no row for %s (deck_hw.md 2.13)" % fact)
    cache, missing, sources = {}, [], {}
    for row in rows:
        if not row["needle"].strip():
            continue
        path = where(row["file"], chessboard, root)
        if path is None:
            missing.append("%s: %s: the chessboard firmware was not found (give --chessboard DIR or LAB_CHESSBOARD_FW)"
                           % (row["id"], row["file"]))
            continue
        if path not in cache:
            try:
                cache[path] = flat(path.read_text(encoding="utf-8", errors="replace"))
            except OSError as error:
                cache[path] = None
                missing.append("%s: cannot read %s (%s)" % (row["id"], path, error.strerror))
        if cache[path] is None:
            continue
        if found(flat(row["needle"]), cache[path]):
            sources[row["id"]] = sources.get(row["id"], 0) + 1
        else:
            missing.append("%s (hw_facts.h:%d): %r is no longer in %s" % (row["id"], row["line"], row["needle"], row["file"]))
    lines = []
    if chessboard:
        commit = head_of(chessboard)
        lines.append("chessboard firmware: %s%s" % (chessboard, " at " + commit if commit else ""))
    for fact in sorted(texts, key=lambda f: (int(f[1:3]) if f[1:3].isdigit() else 99, f)):
        count = sources.get(fact, 0)
        lines.append("  %-7s %d source%s  %s" % (fact, count, "" if count == 1 else "s", texts[fact]))
    lines += ["FACT CHECK: " + problem for problem in problems + missing]
    if problems or missing:
        lines.append("TALK FACTS FAIL: %d of %d rows not found, %d problems in the table" % (len(missing), len(rows), len(problems)))
        return lines, 1
    lines.append("TALK FACTS OK: %d facts, %d sources, every needle in its file" % (len(texts), len(rows)))
    return lines, 0


def self_test():
    """The check itself, on made-up tables and files in a temporary folder: it must fail where it should."""
    import tempfile
    required = "".join('    { "%s", "fact %s", "notes.txt", "fact %s here" },\n' % (f, f, f) for f in REQUIRED)
    notes = "".join("fact %s here\n" % f for f in REQUIRED) + "rate = 700\nwide   spaced\n   words\n"
    cases = [  # (extra rows, the status wanted, what it shows)
        ("", 0, "a good table"),
        ('    { "F40", "wide", "notes.txt", "wide spaced words" },\n', 0, "white space taken as one space"),
        ('    { "F40", "seventy", "notes.txt", "rate = 70" },\n', 1, "70 does not pass for 700"),
        ('    { "F40", "gone", "notes.txt", "not in the file" },\n', 1, "a needle that is gone"),
        ('    { "F40", "lost", "lost.txt", "fact" },\n', 1, "a file that is missing"),
        ('    { "F40", "firmware", "chessboard_play/x.c", "fact" },\n', 1, "no chessboard firmware"),
        ('    { "F01", "another text", "notes.txt", "fact F01 here" },\n', 1, "one id, two texts"),
        ('    { "G40", "bad id", "notes.txt", "fact F01 here" },\n', 1, "an id that is not F and two digits"),
        ('    { "F40", "", "notes.txt", "fact F01 here" },\n', 1, "an empty text"),
        ('    { "F40", "half a row" },\n', 1, "a row the tool cannot read"),
        ('    { "F40", NO_SUCH_MACRO, "notes.txt", "fact F01 here" },\n', 1, "a text macro that is not defined"),
    ]
    failures = 0
    with tempfile.TemporaryDirectory(prefix="talk_facts_") as folder:
        root = Path(folder) / "demo_phase2_RPI5"
        root.mkdir()
        (root / "notes.txt").write_text(notes, encoding="utf-8")
        for extra, wanted, what in cases:
            table = root / "hw_facts.h"
            table.write_text("static const HwFact hw_facts[] = {\n" + required + extra + "};\n", encoding="utf-8")
            status = check(table, None, root)[1]
            print("  %-4s %s (status %d)" % ("ok" if status == wanted else "FAIL", what, status))
            failures += status != wanted
        table.write_text("static const HwFact hw_facts[] = {\n" + required.replace('"F05"', '"F55"') + "};\n", encoding="utf-8")
        status = check(table, None, root)[1]
        print("  %-4s %s (status %d)" % ("ok" if status == 1 else "FAIL", "a fact of deck_hw.md missing", status))
        failures += status != 1
    print("TALK FACTS SELF-TEST %s: %d cases" % ("OK" if not failures else "FAIL", len(cases) + 1))
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--chessboard", help="the chessboard firmware's folder (chessboard_play)")
    parser.add_argument("--list", action="store_true", help="print the table, one row a line")
    parser.add_argument("--self-test", action="store_true", help="check the checker on made-up tables")
    args = parser.parse_args()
    if args.self_test:
        return self_test()
    if args.list:
        for row in read_table(TABLE)[0]:
            print("%-7s %-40s %s: %s" % (row["id"], row["text"][:40], row["file"], row["needle"]))
        return 0
    lines, status = check(TABLE, chessboard_tree(args.chessboard), ROOT)
    print("\n".join(lines))
    return status


if __name__ == "__main__":
    sys.exit(main())
