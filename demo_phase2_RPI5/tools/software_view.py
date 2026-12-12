#!/usr/bin/env python3
"""The source viewer's copy tool (design code.md 2.5): it turns the folder plan into what the
SOURCE CODE window reads.

It reads visual_lab/software/plan.tsv (the trees, the folders and the rules that put every file
in a folder) and summaries.tsv (every word the viewer shows that is not code), walks the four
source trees, copies the files of the trees that are not in this repository under
visual_lab/software/<copy folder>/, and writes manifest.tsv (version 2) and SOURCES.lock (the
hash of every copy and the commit of every outside tree). The check proves that what is listed
is what is there, and on a development machine that the copies are as new as their sources.

  python3 tools/software_view.py             sync, then check                     (make software_view)
  python3 tools/software_view.py --check     check only; exit 1 on a problem       (make check_software_view)
  python3 tools/software_view.py --plan      print the folder plan with counts; writes nothing
  python3 tools/software_view.py --selftest  this tool's own tests
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent           # demo_phase2_RPI5
SOFT = "visual_lab/software"
SKIP_DIRS = {"build", "vendor", ".git", "__pycache__", "generated", "captures", "mtb_shared", ".cache"}
MAX_BYTES = 4 * 1024 * 1024                              # the window's limit (code_view.c)
TEXT_LIMIT = 330
MARKS = ("ours", "hand", "team", "lib")


class Problem(Exception):
    pass


# ---- the plan and the words ---------------------------------------------------------------------
def read_tsv(path):
    for number, line in enumerate(Path(path).read_text(encoding="utf-8").split("\n"), 1):
        if line.strip() and not line.startswith("#"):
            yield number, line.split("\t")


def load_plan(root):
    plan = {"trees": [], "folders": [], "rules": []}
    for number, f in read_tsv(root / SOFT / "plan.tsv"):
        if f[0] == "T" and len(f) >= 5:
            plan["trees"].append({"key": f[1], "label": f[2], "copy": None if f[3] == "-" else f[3], "where": f[4:]})
        elif f[0] == "D" and len(f) == 3:
            plan["folders"].append((f[1], f[2]))
        elif f[0] == "R" and len(f) == 5:
            folder = None if f[2] == "-" else f[2]
            if folder and f[3] not in MARKS:
                raise Problem("plan.tsv:%d: unknown mark %s" % (number, f[3]))
            plan["rules"].append((f[1], folder, f[3], f[4].split()))
        else:
            raise Problem("plan.tsv:%d: not a T, D or R line" % number)
    return plan


def load_words(root):
    words = {"scenes": [], "folders": {}, "files": {}}
    path = root / SOFT / "summaries.tsv"
    if not path.exists():
        return words
    for number, f in read_tsv(path):
        if f[0] == "S" and len(f) == 4:
            words["scenes"].append((f[1], f[2], f[3]))
        elif f[0] == "D" and len(f) == 3:
            words["folders"][f[1]] = f[2]
        elif f[0] == "W" and len(f) == 3:
            words["files"][f[1]] = f[2]
        else:
            raise Problem("summaries.tsv:%d: not an S, D or W line" % number)
    return words


def match(pattern, path):
    """'*' stays inside one folder, '?' is one character, '**' crosses folders."""
    rx = ""
    i = 0
    while i < len(pattern):
        if pattern.startswith("**", i):
            rx, i = rx + ".*", i + 2
        elif pattern[i] == "*":
            rx, i = rx + "[^/]*", i + 1
        elif pattern[i] == "?":
            rx, i = rx + "[^/]", i + 1
        else:
            rx, i = rx + re.escape(pattern[i]), i + 1
    return re.fullmatch(rx, path) is not None


def classify(plan, tree, rel):
    """(rule index, folder or None, mark or why), or None when no rule matches."""
    for index, (t, folder, mark, patterns) in enumerate(plan["rules"]):
        if t == tree and any(match(p, rel) for p in patterns):
            return index, folder, mark
    return None


def find_tree(root, tree):
    for where in tree["where"]:
        if where.startswith("$"):
            value = os.environ.get(where[1:])
            if value and Path(value).is_dir():
                return Path(value).resolve()
            continue
        path = (root / where).resolve()
        if path.is_dir():
            return path
    return None


def walk(base):
    out = []
    for dirpath, dirnames, filenames in os.walk(base):
        rel_dir = os.path.relpath(dirpath, base)
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS and not d.endswith(".dSYM")
                             and not os.path.islink(os.path.join(dirpath, d)))
        for name in sorted(filenames):
            if name == ".DS_Store" or name.endswith(("~", ".swp", ".orig")):
                continue
            if os.path.islink(os.path.join(dirpath, name)):
                continue
            out.append(name if rel_dir == "." else rel_dir + "/" + name)
    return out


def git(base, *args):
    try:
        return subprocess.run(["git", "-C", str(base)] + list(args), capture_output=True, text=True,
                              check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def line_count(text):
    """As the window counts: a last line without a newline counts; an empty file has none."""
    if not text:
        return 0
    return text.count("\n") + (0 if text.endswith("\n") else 1)


# ---- a file's own header comment (the program never parses comments) ----------------------------
def clean(text, limit=TEXT_LIMIT):
    text = re.sub(r"\s+", " ", text).strip()
    text = re.sub(r"[@\\](file|version)\s+\S+\s*", "", text)
    text = re.sub(r"[@\\]brief\s*", "", text)
    text = re.sub(r"[@\\](author|date)\b.*?(?=[@\\]|$)", "", text)
    text = re.sub(r"[@\\]copyright.*$", "", text).strip()
    if len(text) <= limit:
        return text
    cut = text[:limit]
    end = max(cut.rfind(". "), cut.rfind(".) "), cut.rfind(".\" "))
    if end > limit // 3:
        return cut[:end + 1]
    return cut[:cut.rfind(" ")] + " ..."


def first_paragraph(parts):
    out = []
    for p in parts:
        if not p and len(" ".join(out)) >= 60:
            break
        out.append(p)
    return clean(" ".join(out))


def hash_comment(lines, i):
    parts = []
    while i < len(lines) and lines[i].lstrip().startswith("#"):
        body = lines[i].lstrip().lstrip("#").strip()
        i += 1
        if body and set(body) <= set("#=-*_ "):
            continue
        parts.append(body)
    return first_paragraph(parts)


def header_comment(name, text):
    """The first comment at the top of a file, as one paragraph; '' when there is none."""
    lines = text.split("\n")
    ext = os.path.splitext(name)[1]
    n = len(lines)
    i = 0
    if ext in (".py", ".sh", ".bash", ".conf", ".ini", ".mk", ".in", ".talk", ".board", ".tsv") \
            or name == "Makefile" or (lines and lines[0].startswith("#!")):
        if lines and lines[0].startswith("#!"):
            i = 1
        while i < n and not lines[i].strip():
            i += 1
        if ext == ".py" and i < n and lines[i].lstrip().startswith(('"""', "'''")):
            quote = lines[i].lstrip()[:3]
            body = lines[i].lstrip()[3:]
            if quote in body:
                return clean(body[:body.index(quote)])
            parts = [body.strip()]
            i += 1
            while i < n and quote not in lines[i]:
                parts.append(lines[i].strip())
                i += 1
            if i < n:
                parts.append(lines[i][:lines[i].index(quote)].strip())
            return first_paragraph(parts)
        return hash_comment(lines, i)
    if ext in (".c", ".h", ".inc", ".m", ".cpp", ".hpp", ".ld", ".S", ".s"):
        skipped = 0
        while i < n and skipped < 12:
            s = lines[i].strip()
            if s.startswith("#define"):
                words = s.split()
                if len(words) > 2 and not words[1].startswith("_"):
                    return ""                    # code has begun: a later comment is not the header
            if not s or s.startswith("#"):
                i, skipped = i + 1, skipped + 1
                continue
            break
        if i >= n:
            return ""
        s = lines[i].lstrip()
        if s.startswith("/*"):
            parts, body = [], s[2:]
            while True:
                if "*/" in body:
                    parts.append(body[:body.index("*/")])
                    break
                parts.append(body)
                i += 1
                if i >= n:
                    break
                body = lines[i]
            cleaned = []
            for p in parts:
                p = re.sub(r"^\*+\s?", "", p.strip())
                if set(p) <= set("*=-_/ "):
                    p = ""
                if re.match(r"[@\\](author|version|date)\b", p):
                    continue
                cleaned.append(p)
            return first_paragraph(cleaned)
        if s.startswith("//"):
            parts = []
            while i < n and lines[i].lstrip().startswith("//"):
                parts.append(lines[i].lstrip()[2:].strip())
                i += 1
            return first_paragraph(parts)
        return ""
    if ext in (".txt", ".md"):
        parts = []
        while i < n and not lines[i].strip():
            i += 1
        while i < n and lines[i].strip():
            parts.append(lines[i].strip().lstrip("# "))
            i += 1
        if len(" ".join(parts)) < 60:            # a title line: take the next paragraph too
            while i < n and not lines[i].strip():
                i += 1
            while i < n and lines[i].strip():
                parts.append(lines[i].strip())
                i += 1
        return clean(" ".join(parts))
    return ""


# ---- the walk: every file of every tree, in the explorer's order --------------------------------
def survey(root, plan, words, notes):
    """The listed files as dicts, in explorer order, and the trees found. Raises Problem."""
    trees, files, unruled = {}, [], []
    for tree in plan["trees"]:
        base = find_tree(root, tree)
        trees[tree["key"]] = base
        if base is None:
            if tree["copy"] is None:
                raise Problem("tree %s not found" % tree["key"])
            continue
        for rel in walk(base):
            rule = classify(plan, tree["key"], rel)
            if rule is None:
                unruled.append("%s:%s" % (tree["key"], rel))
            elif rule[1] is not None:
                files.append({"tree": tree["key"], "rel": rel, "rule": rule[0], "folder": rule[1], "mark": rule[2],
                              "path": base / rel, "copy": tree["copy"]})
    if unruled:
        raise Problem("\n".join("no rule for %s (add an R line to %s/plan.tsv)" % (u, SOFT) for u in unruled))
    order = {fid: i for i, (fid, _) in enumerate(plan["folders"])}
    for f in files:
        if f["folder"] not in order:
            raise Problem("folder %s (rule of %s:%s) has no D line in plan.tsv" % (f["folder"], f["tree"], f["rel"]))
    files.sort(key=lambda f: (order[f["folder"]], f["rule"], os.path.basename(f["rel"])))
    heads = {}
    for f in files:
        data = f["path"].read_bytes()
        if len(data) > MAX_BYTES:
            raise Problem("%s:%s is over 4 MB" % (f["tree"], f["rel"]))
        try:
            text = data.decode("utf-8")
        except UnicodeDecodeError:
            raise Problem("%s:%s is not UTF-8 text (leave it out with an R line)" % (f["tree"], f["rel"]))
        if "\0" in text:
            raise Problem("%s:%s holds a NUL byte (leave it out with an R line)" % (f["tree"], f["rel"]))
        f["data"], f["lines"] = data, line_count(text)
        f["source"] = f["rel"] if f["copy"] is None else "%s/%s/%s" % (SOFT, f["copy"], f["rel"])
        f["id"] = f["folder"] + "/" + os.path.basename(f["rel"])
        heads[(f["tree"], f["rel"])] = header_comment(os.path.basename(f["rel"]), text)
    pending = (root / SOFT / "WORDS_PENDING").exists()
    for f in files:
        own = heads[(f["tree"], f["rel"])]
        stem, ext = os.path.splitext(f["rel"])
        beside = heads.get((f["tree"], stem + ".h"), "") if ext in (".c", ".inc", ".m") else ""
        written = words["files"].get("%s:%s" % (f["tree"], f["rel"]))
        if written:
            f["kind"], f["text"] = "w", written
        elif len(own) >= 60:
            f["kind"], f["text"] = "h", own
        elif len(beside) >= 60:
            f["kind"], f["text"] = "s", beside
        elif own:
            f["kind"], f["text"] = "h", own
        else:
            f["kind"], f["text"] = "h", "-"
            message = "needs a W line: %s" % f["id"]
            if not pending:
                raise Problem(message)
            notes.append("warning (WORDS_PENDING): " + message)
    return trees, files


def tree_lines(root, plan, trees):
    """The T lines of the manifest and the lock: another repository shows its branch and commit."""
    own_top = git(root, "rev-parse", "--show-toplevel")
    out = []
    for tree in plan["trees"]:
        base = trees.get(tree["key"])
        fields = ["-", "-", "-", "0"]
        if base is not None and git(base, "rev-parse", "--show-toplevel") not in ("", own_top):
            dirty = git(base, "status", "--porcelain", "--", ".")
            fields = [git(base, "rev-parse", "--abbrev-ref", "HEAD") or "-", git(base, "rev-parse", "--short", "HEAD") or "-",
                      git(base, "log", "-1", "--format=%cs") or "-", "1" if dirty else "0"]
        out.append((tree["key"], tree["label"], fields))
    return out


def privacy_notes(files):
    """Every e-mail address shown (design K6), so whoever syncs sees what goes on screen."""
    seen = {}
    for f in files:
        for m in re.finditer(rb"[\w.+-]+@[\w-]+(\.[\w-]+)+", f["data"]):
            seen.setdefault(m.group(0).decode("utf-8", "replace"), f["id"])
    return ["privacy: %s shown in %s" % (k, v) for k, v in sorted(seen.items())]


# ---- sync ---------------------------------------------------------------------------------------
def write_if_changed(path, data):
    if path.exists() and path.read_bytes() == data:
        return False
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


def sync(root):
    plan, words = load_plan(root), load_words(root)
    notes = []
    trees, files = survey(root, plan, words, notes)
    tlines = tree_lines(root, plan, trees)
    for tree in plan["trees"]:
        if tree["copy"] and trees.get(tree["key"]) is None:
            raise Problem("tree %s not found (where: %s)" % (tree["key"], " ".join(tree["where"])))
    if any(t["key"] == "pi3b" for t in plan["trees"]):
        own = pi3b_own(root)
        listed = {f["rel"] for f in files if f["tree"] == "pi3b"}
        if listed - own:
            raise Problem("the R pi3b line lists files that are not the Pi 3B+ project's own: %s" % sorted(listed - own))
    changed = 0
    wanted = set()
    for f in files:
        if f["copy"]:
            target = root / f["source"]
            wanted.add(target)
            changed += write_if_changed(target, f["data"])
    for copy in {t["copy"] for t in plan["trees"] if t["copy"]}:
        folder = root / SOFT / copy
        for path in sorted(folder.rglob("*")) if folder.exists() else []:
            if path.is_file() and path not in wanted:
                path.unlink()
                changed += 1
        for path in sorted(folder.rglob("*"), reverse=True) if folder.exists() else []:
            if path.is_dir() and not any(path.iterdir()):
                path.rmdir()
    lock = ["# The copies of the source viewer and where they came from. GENERATED by tools/software_view.py.",
            "# T tree branch commit date dirty; C tree path sha256 bytes."]
    lock += ["T\t%s\t%s" % (key, "\t".join(fields)) for key, _, fields in tlines]
    lock += ["C\t%s\t%s\t%s\t%d" % (f["tree"], f["rel"], hashlib.sha256(f["data"]).hexdigest(), len(f["data"]))
             for f in files if f["copy"]]
    used = set()
    for f in files:
        parts = f["folder"].split("/")
        used.update("/".join(parts[:i]) for i in range(1, len(parts) + 1))
    manifest = ["# The source viewer's content. GENERATED by tools/software_view.py from plan.tsv and summaries.tsv:",
                "# do not edit. Format: README.txt in this folder."]
    manifest.append("V\t2\t%s\t%d\t%d" % (sync_date(root), len(files), sum(f["lines"] for f in files)))
    manifest += ["T\t%s\t%s\t%s" % (key, label, "\t".join(fields)) for key, label, fields in tlines]
    manifest += ["S\t%s\t%s\t%s" % s for s in words["scenes"]]
    manifest.append("D\t.\tALL SOFTWARE\t%s" % words["folders"].get(".", "-"))
    for fid, label in plan["folders"]:
        if fid in used:
            manifest.append("D\t%s\t%s\t%s" % (fid, label, words["folders"].get(fid, "-")))
    manifest += ["F\t%s\t%s\t%s\t%s:%s\t%d\t%s\t%s" % (f["id"], f["mark"], f["source"], f["tree"], f["rel"], f["lines"],
                                                     f["kind"], f["text"]) for f in files]
    old = root / SOFT / "manifest.tsv"
    old_body = old.read_text(encoding="utf-8").split("\n") if old.exists() else []
    new_body = manifest + [""]
    if [l for l in old_body if not l.startswith("V\t")] == [l for l in new_body if not l.startswith("V\t")]:
        new_body = old_body                      # nothing but the date would change: keep the file
    changed += write_if_changed(old, "\n".join(new_body).encode("utf-8"))
    changed += write_if_changed(root / SOFT / "SOURCES.lock", ("\n".join(lock) + "\n").encode("utf-8"))
    for note in notes + privacy_notes(files):
        print(note)
    print("software_view: %d files, %d lines, %d copies; %d paths written or removed"
          % (len(files), sum(f["lines"] for f in files), sum(1 for f in files if f["copy"]), changed))


def sync_date(root):
    return subprocess.run(["date", "+%Y-%m-%d"], capture_output=True, text=True).stdout.strip() or "-"


def pi3b_own(root):
    sys.path.insert(0, str(root / "tools"))
    try:
        import sync_rpi3b
        return set(sync_rpi3b.OWN)
    except (ImportError, AttributeError):
        return set()
    finally:
        sys.path.pop(0)


# ---- check --------------------------------------------------------------------------------------
def check(root):
    """Problems as text lines; empty when everything is in step (C1 to C7 of code.md 2.5)."""
    problems = []
    path = root / SOFT / "manifest.tsv"
    if not path.exists():
        return ["%s/manifest.tsv is missing (run make software_view)" % SOFT]
    version, total, records, ids, folders = 0, None, [], set(), set()
    for number, f in read_tsv(path):
        where = "manifest.tsv:%d" % number
        if f[0] == "V" and len(f) == 5:
            version, total = int(f[1]), (int(f[3]), int(f[4]))
        elif f[0] == "D" and len(f) == 4:
            folders.add(f[1])
            if f[3] in ("", "-"):
                problems.append("%s: folder %s has no text" % (where, f[1]))
        elif f[0] == "F" and len(f) == 8:
            if f[1] in ids:
                problems.append("%s: id %s twice" % (where, f[1]))
            ids.add(f[1])
            if f[6] not in ("w", "h", "s"):
                problems.append("%s: kind %s" % (where, f[6]))
            records.append((f[1], f[2], f[3], f[4], int(f[5])))
        elif f[0] in ("T", "S") and len(f) in (7, 4):
            pass
        else:
            problems.append("%s: malformed line" % where)
    if version != 2:
        problems.append("manifest.tsv: version %s, not 2" % version)
    if total and total != (len(records), sum(r[4] for r in records)):
        problems.append("manifest.tsv: V says %d files, %d lines; the F lines hold %d, %d"
                        % (total + (len(records), sum(r[4] for r in records))))
    for fid, mark, source, origin, lines in records:                          # C2
        p = root / source
        if not p.exists():
            problems.append("missing: %s (%s)" % (source, fid))
            continue
        data = p.read_bytes()
        try:
            n = line_count(data.decode("utf-8"))
        except UnicodeDecodeError:
            problems.append("not UTF-8: %s" % source)
            continue
        if n != lines:
            problems.append("stale manifest: %s has %d lines, the manifest says %d (run make software_view)"
                            % (source, n, lines))
    lock = root / SOFT / "SOURCES.lock"                                         # C3
    locked = {}
    if lock.exists():
        for number, f in read_tsv(lock):
            if f[0] == "C" and len(f) == 5:
                locked[(f[1], f[2])] = (f[3], int(f[4]))
    plan = load_plan(root)
    copies = {t["key"]: t["copy"] for t in plan["trees"] if t["copy"]}
    for (tree, rel), (sha, size) in locked.items():
        p = root / SOFT / copies.get(tree, "?") / rel
        if not p.exists() or hashlib.sha256(p.read_bytes()).hexdigest() != sha:
            problems.append("copy changed: %s (run make software_view)" % p.relative_to(root))
    for tree, copy in copies.items():
        folder = root / SOFT / copy
        for p in folder.rglob("*") if folder.exists() else []:
            if p.is_file() and (tree, str(p.relative_to(folder))) not in locked:
                problems.append("not in SOURCES.lock: %s" % p.relative_to(root))
    if (root / "../control_board_fw").is_dir():                                  # C4, C5: a development machine
        words, notes = load_words(root), []
        try:
            trees, files = survey(root, plan, words, notes)
        except Problem as e:
            return problems + str(e).split("\n")
        for tree in plan["trees"]:
            if tree["copy"] and trees.get(tree["key"]) is None:
                problems.append("tree %s not found (where: %s)" % (tree["key"], " ".join(tree["where"])))
        listed = {(f["tree"], f["rel"]): hashlib.sha256(f["data"]).hexdigest() for f in files if f["copy"]}
        for key in sorted(set(listed) | set(locked)):
            if key not in locked:
                problems.append("stale copy: %s:%s is new in its tree (run make software_view)" % key)
            elif key not in listed and trees.get(key[0]) is not None:
                problems.append("stale copy: %s:%s is gone from its tree (run make software_view)" % key)
            elif key in listed and listed[key] != locked[key][0]:
                problems.append("stale copy: %s:%s changed in its tree (run make software_view)" % key)
        own = {f["source"] for f in files if not f["copy"]}
        shown = {r[2] for r in records if not r[2].startswith(SOFT + "/")}
        for source in sorted(own - shown):
            problems.append("not in the manifest: %s (run make software_view)" % source)
        for source in sorted(shown - own):
            problems.append("in the manifest but not in the plan: %s (run make software_view)" % source)
        expected = {f["id"]: f["text"] for f in files}
        for number, f in read_tsv(path):                                          # C6
            if f[0] == "F" and len(f) == 8 and f[1] in expected and expected[f[1]] != f[7]:
                problems.append("stale words: %s (run make software_view)" % f[1])
        for key, text in list(words["folders"].items()) + list(words["files"].items()):
            if len(text) > TEXT_LIMIT:                                          # the length rule of 2.12
                problems.append("summaries.tsv: the text of %s is %d characters (at most %d)" % (key, len(text), TEXT_LIMIT))
        for scene in words["scenes"]:                                             # C7
            if scene[2] not in expected:
                problems.append("summaries.tsv: S %s names %s, which is not listed" % (scene[0], scene[2]))
        for fid in words["folders"]:
            if fid != "." and fid not in {d for d, _ in plan["folders"]}:
                problems.append("summaries.tsv: D %s is not a folder of the plan" % fid)
        origins = {"%s:%s" % (f["tree"], f["rel"]) for f in files}
        for origin in words["files"]:
            if origin not in origins:
                problems.append("summaries.tsv: W %s is not a listed file" % origin)
    else:
        print("software_view: no source trees beside this copy (a Pi): the copies are checked against SOURCES.lock only")
    return problems


# ---- the plan, printed --------------------------------------------------------------------------
def print_plan(root):
    plan, words, notes = load_plan(root), load_words(root), []
    trees, files = survey(root, plan, words, notes)
    for fid, label in plan["folders"]:
        mine = [f for f in files if f["folder"] == fid or f["folder"].startswith(fid + "/")]
        indent = "  " * fid.count("/")
        print("%s%-40s %4d files %7d lines" % (indent, label, len(mine), sum(f["lines"] for f in mine)))
    print("total %d files, %d lines" % (len(files), sum(f["lines"] for f in files)))


# ---- self-test ----------------------------------------------------------------------------------
def selftest():
    failures = []

    def expect(name, got, want):
        if got != want:
            failures.append("%s: got %r, want %r" % (name, got, want))

    expect("star stays in a folder", match("source/*", "source/a/b.c"), False)
    expect("star", match("source/*", "source/b.c"), True)
    expect("double star crosses", match("bsps/**", "bsps/a/b/c.h"), True)
    expect("question mark", match("a?.c", "ab.c"), True)
    expect("block after a guard", header_comment("x.h", "#ifndef X_H\n#define X_H\n/* A header comment that is long enough to count as one. */\n"),
           "A header comment that is long enough to count as one.")
    expect("doxygen", header_comment("x.c", "/**\n * @file x.c\n * @brief Reads the reader chip.\n * @author someone\n */\n"),
           "Reads the reader chip.")
    expect("slash run", header_comment("x.c", "// one\n// two\nint x;\n"), "one two")
    expect("docstring", header_comment("x.py", '#!/usr/bin/env python3\n"""Does a thing."""\n'), "Does a thing.")
    expect("hash run", header_comment("x.sh", "#!/bin/sh\n# Builds it.\n# Twice.\nmake\n"), "Builds it. Twice.")
    expect("talk script", header_comment("x.talk", "# Opens the window.\nkey C\n"), "Opens the window.")
    expect("none", header_comment("x.c", "int main(void){return 0;}\n"), "")
    expect("code has begun", header_comment("x.h", "#define PAWN 100\n// Piece values\n"), "")
    expect("line count, no last newline", line_count("a\nb"), 2)
    expect("line count", line_count("a\nb\n"), 2)
    with tempfile.TemporaryDirectory() as tmp:
        failures += staleness_cases(Path(tmp))
    for f in failures:
        print("FAIL", f)
    print("software_view selftest: %d failures" % len(failures))
    return 1 if failures else 0


def staleness_cases(tmp):
    """A tiny project with an outside tree: each kind of staleness fails, and passes after a sync."""
    root, outside = tmp / "proj" / "demo", tmp / "proj" / "control_board_fw"
    (root / SOFT).mkdir(parents=True)
    (root / "tools").mkdir()
    (outside / "source").mkdir(parents=True)
    (root / "main.c").write_text("/* The main program of this test project, long enough for a header. */\nint main;\n")
    (outside / "source" / "a.c").write_text("/* A file of the outside tree, long enough for a header comment. */\n")
    (root / SOFT / "plan.tsv").write_text(
        "T\tpi5\tProject\t-\t.\nT\tinput\tOutside\tcopy\t../control_board_fw\n"
        "D\tp\tP\nD\tq\tQ\n"
        "R\tpi5\t-\tthe viewer's data\tvisual_lab/software/**\nR\tpi5\tp\tours\tmain.c extra.c\n"
        "R\tinput\tq\tours\tsource/*\n")
    (root / SOFT / "summaries.tsv").write_text("D\t.\tHome.\nD\tp\tP.\nD\tq\tQ.\n")
    out = []

    def run(label, want_ok):
        problems = check(root)
        if bool(problems) == want_ok:
            out.append("%s: %s" % (label, problems or "no problem found"))

    import io
    import contextlib
    with contextlib.redirect_stdout(io.StringIO()):
        sync(root)
        run("fresh", True)
        (outside / "source" / "a.c").write_text("/* A file of the outside tree, long enough for a header comment. */\nx\n")
        run("a source changed", False)
        sync(root)
        (outside / "source" / "b.c").write_text("/* A new file of the outside tree, long enough for a header. */\n")
        run("a new source file", False)
        sync(root)
        (root / SOFT / "copy" / "source" / "a.c").write_text("edited\n")
        run("a copy edited", False)
        sync(root)
        (root / "new.c").write_text("/* New, with no rule: the check says so by name and fails. */\n")
        run("a project file with no rule", False)
        (root / "new.c").unlink()
        (root / "extra.c").write_text("/* A file with a rule that the manifest does not list yet. */\n")
        run("a file with a rule but not listed", False)
        sync(root)
        run("after the syncs", True)
        (outside / "source" / "a.c").rename(tmp / "kept.c")
        outside.rename(tmp / "away")
        run("no trees beside it (a Pi)", True)
    return out


def main():
    args = sys.argv[1:]
    try:
        if "--selftest" in args:
            return selftest()
        if "--plan" in args:
            print_plan(ROOT)
            return 0
        if "--check" not in args:
            sync(ROOT)
        problems = check(ROOT)
    except Problem as e:
        print(str(e), file=sys.stderr)
        return 1
    for p in problems:
        print(p, file=sys.stderr)
    if problems:
        print("software_view: %d problems" % len(problems), file=sys.stderr)
        return 1
    print("software_view: the manifest, the copies and the trees are in step")
    return 0


if __name__ == "__main__":
    sys.exit(main())
