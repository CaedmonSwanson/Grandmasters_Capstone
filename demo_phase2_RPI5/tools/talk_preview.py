#!/usr/bin/env python3
"""talk_preview.py - slides and second-display companions as PNG series and contact sheets.

A slide's pictures come from the real program (a page's data and an overlay's scene live in
main.c's translation unit, so no tool of its own could draw them): this reads the deck with
build/phase2_primary --talk-list, writes a script that goes to the slide, stops the talk timer at
0:00, lets the change of slide settle, and for each time seeks the slide's clock there (paused) and
saves the whole 1600 x 1200 canvas, GUI included; tools/talk_run.py runs it hidden. "held" is
the slide's own held frame: the clock is sent past the end and the slide plays on, so a slide that
ends in a hold stops there (play=held, the GUI as the presenter sees it). A looping slide has no
held frame; for it "held" gives the end of one pass instead, a fiftieth of a second before it
starts again, named by that time. A companion's pictures come from the Pi 3B+ project's
build/companion_preview (OpenGL 2.1, the Pi 3B+'s own path), where "held" is t = 3600. Each series
ends on one contact sheet (build/talk_sheet), first picture first (platform.md 2.3.4).

  tools/talk_preview.py --out DIR --slide ID [--times "0 3.6 held"] [--pair] [--no-sheet]
                        [-e NAME=VALUE]... [-- PROGRAM ARGUMENTS]
        DIR/ID/ID_t0003.60.png ... ID_held.png and ID_sheet.png; the run's files in DIR/ID/run
  tools/talk_preview.py --out DIR --companion NAME [--times "0 2.5 held"] [--slide ID] [--held]
        DIR/NAME/NAME_t0002.50.png ... (NAME_ID_... with --slide, NAME_paused_... with --held)
  tools/talk_preview.py --out DIR --tour [--pair] [-e NAME=VALUE]...
        every slide at its middle and held, from one start of the program, in DIR/slides with a
        contact sheet a section (DIR/tour_s<N>_sheet.png); every page companion the deck uses, at
        its slide's middle and held, in DIR/companions (tour_companions_sheet.png); with --pair the
        second display's own pictures of every companion, taken over slide by slide
        (DIR/second, every picture it saved; tour_second_sheet.png: the visitor's view once, then
        each take-over). DIR/tour.txt lists what was made.

The middle of a slide is half its length from --talk-list, or half its planned time when the
length is known only once its data is loaded (the tree slides). -e and the program arguments go to
tools/talk_run.py (and -e to --talk-list too, so -e LAB_TALK_DECK_ALL=1 previews a row that is off).
Like the runner, this clears only folders it made (DIR/ID, DIR/NAME, the tour's DIR). Status 0 when
every picture was made, else the run's status, 1, or 2 for a mistake. Python 3.9, standard library.
"""
import argparse
import os
from pathlib import Path
import re
import signal
import subprocess
import sys

sys.dont_write_bytecode = True                  # no __pycache__ beside the tools
sys.path.insert(0, str(Path(__file__).resolve().parent))
import talk_run  # noqa: E402

ROOT = talk_run.ROOT
SHEET = ROOT / "build" / "talk_sheet"
COMPANION_PREVIEW = talk_run.RPI3B / "build" / "companion_preview"   # OpenGL 2.1
HELD_CLOCK = 1000000            # seconds: past the end of every slide; a hold stops the clock at its end
LOOP_END = 0.02                 # a looping slide's "held": this long before its pass ends
SETTLE = 0.5                    # wall seconds after a change of slide: its dissolve and fades end
COMPANION_HELD = 3600.0         # a companion's held frame: a large t (second.md 2.5)
LINK_WAIT = 5.0                 # a pair's second display connects in about 2 s on this Mac
SECOND_WAIT = 1.5               # a take-over: the second display draws and saves its picture
PAGE_COMPANIONS_ONLY = ("none", "timeline", "video")   # not Companion objects (no companion_preview)
# After every change of slide: the talk timer stopped at 0:00, so a picture does not carry the
# seconds this machine took to get there. (The timer counts true seconds, and the engine starts it by
# itself the first time the deck leaves the opening, talk_engine.c change_slide: so it is stopped
# after each slide step, not once at the start.)
TIMER_AT_ZERO = ["timer stop", "timer reset"]
SHEET_CHAR_PX = 16.8            # talk_sheet's title: JetBrains Mono 28 px, 0.6 em a character, one line


class PreviewError(Exception):
    pass


# ---- pure parts ---------------------------------------------------------------------------------

def parse_times(text, allow_held=True):
    """ "0 3.6 held" (spaces or commas) as a sorted list of seconds, with "held" last."""
    times, held = [], False
    for word in re.split(r"[\s,]+", text.strip()):
        if not word:
            continue
        if word == "held" and allow_held:
            held = True
            continue
        try:
            value = float(word)
        except ValueError:
            raise PreviewError("not a time: %r (seconds%s)" % (word, ' or "held"' if allow_held else ""))
        if not 0 <= value < 100000:
            raise PreviewError("a time must be 0 or more: %r" % word)
        if value not in times:
            times.append(value)
    if not times and not held:
        raise PreviewError("no times given")
    return sorted(times) + (["held"] if held else [])


def stamp(seconds):
    """The time in a picture's name, as companion_preview writes it: 3.6 -> t0003.60."""
    return "t%07.2f" % seconds


def parse_deck(text):
    """--talk-list's lines (index id kind section planned_s length_s companion) as dicts."""
    slides = []
    for line in text.splitlines():
        parts = line.split("\t")
        if len(parts) != 7:
            continue
        slides.append({"index": int(parts[0]), "id": parts[1], "kind": parts[2], "section": int(parts[3]),
                       "planned": float(parts[4]), "length": float(parts[5]), "companion": parts[6]})
    return slides


def middle(slide):
    if slide["length"] > 0:
        return round(slide["length"] / 2, 2)
    return round(slide["planned"] / 2, 2) if slide["planned"] > 0 else 0.0


def loop_end(slide):
    """Where a looping slide's "held" picture is taken: just before its pass ends (None: unknown)."""
    return round(slide["length"] - LOOP_END, 2) if slide["length"] > 2 * LOOP_END else None


def slide_steps(slide, times, folder, take_over=False):
    """The script's steps for one slide, and the pictures they save: [(kind, seconds, path)] with
    kind "time", "end" (a looping slide's held, kept only if the slide does not hold) or "held"."""
    sid = slide["id"]
    steps = ["slide " + sid] + TIMER_AT_ZERO + ["until ready", "pause", "wait %g" % SETTLE]
    pictures = []
    numbers = [t for t in times if t != "held"]
    for seconds in numbers:
        path = folder / ("%s_%s.png" % (sid, stamp(seconds)))
        steps += ["seek %g" % seconds, "frames 3", "shot " + str(path)]
        pictures.append(("time", seconds, path))
    if "held" in times:
        end = loop_end(slide)
        if end is not None and end not in numbers:
            path = folder / ("%s_%s.png" % (sid, stamp(end)))
            steps += ["seek %g" % end, "frames 3", "shot " + str(path)]
            pictures.append(("end", end, path))
        path = folder / ("%s_held.png" % sid)
        steps += ["seek %d" % HELD_CLOCK, "resume", "frames 3", "shot " + str(path), "log"]
        pictures.append(("held", None, path))
    if take_over and slide["companion"] != "none":
        steps += ["takeover on", "frames 2", "expect second=slide", "wait %g" % SECOND_WAIT, "takeover off", "frames 2"]
    return steps, pictures


def held_slides(log_text):
    """Which slides were held when their held picture was saved: {path: True/False}, from the
    primary's log ("Talk script: saved PATH" and the "TALK STATE ... play=..." line after it)."""
    result, pending = {}, None
    for line in log_text.splitlines():
        if line.startswith("Talk script: saved "):
            path = line[len("Talk script: saved "):].strip()
            pending = path if path.endswith("_held.png") else None
        elif line.startswith("TALK STATE ") and pending:
            play = re.search(r"\bplay=(\S+)", line)
            result[pending] = bool(play) and play.group(1) == "held"
            pending = None
    return result


def settle_pictures(pictures, log_text):
    """After the run: a slide that held keeps its held picture and drops the end-of-pass one; a
    looping slide the other way round. When the run ended before the held picture was saved, nothing
    is known and nothing is removed. Returns (kept paths, notes)."""
    held = held_slides(log_text)
    kept, notes = [], []
    states = [held.get(str(p)) for kind, _, p in pictures if kind == "held"]   # True, False, or None: not saved
    holds = None if not states or None in states else all(states)
    for kind, seconds, path in pictures:
        if kind == "end" and holds:
            remove(path)
            continue
        if kind == "held" and holds is False:
            remove(path)
            notes.append("%s does not end in a hold (it loops): no held frame%s" % (
                path.name[:-len("_held.png")],
                "; the end of one pass instead" if any(k == "end" for k, _, _ in pictures) else ""))
            continue
        kept.append(path)
    return kept, notes


def second_views(paths, slide_ids):
    """The second display's own pictures (second_NNN_<slide>_<view>_tS.png, lane second-main) as
    (path, slide, view); slide ids and view names both hold "_", so the deck's ids split them."""
    ids = sorted(slide_ids, key=len, reverse=True)
    views = []
    for path in paths:
        found = re.match(r"second_\d+_(.+)_t[0-9.]+\.png$", path.name)
        if not found:
            continue
        rest = found.group(1)
        slide = next((sid for sid in ids if rest.startswith(sid + "_")), None)
        views.append((path, slide, rest[len(slide) + 1:] if slide else rest))
    return views


def take_over_pictures(views):
    """For the sheet: the visitor's view once (the first), then every other view in order."""
    chosen, player_seen = [], False
    for path, _, view in views:
        if view == "player":
            if player_seen:
                continue
            player_seen = True
        chosen.append(path)
    return chosen


def fit_title(variants, pictures):
    """The longest of the title variants (longest first) that fits one line of a sheet of this many
    pictures: talk_sheet makes the sheet 16 + 496 px a picture wide, up to four across."""
    width = 16 + min(max(pictures, 1), 4) * 496 - 32
    for title in variants:
        if len(title) * SHEET_CHAR_PX <= width:
            return title
    return variants[-1][:max(8, int(width / SHEET_CHAR_PX))]


def remove(path):
    try:
        path.unlink()
    except FileNotFoundError:
        pass


# ---- the tools ----------------------------------------------------------------------------------

def commit():
    """This copy's branch and commit for a sheet's title ("+" when it has changes)."""
    try:
        head = subprocess.run(["git", "-C", str(ROOT), "log", "-1", "--format=%h"], capture_output=True, text=True).stdout.strip()
        branch = subprocess.run(["git", "-C", str(ROOT), "rev-parse", "--abbrev-ref", "HEAD"], capture_output=True, text=True).stdout.strip()
        dirty = subprocess.run(["git", "-C", str(ROOT), "status", "--porcelain", "--untracked-files=no"], capture_output=True,
                               text=True).stdout.strip()
        return "%s %s%s" % (branch, head, "+" if dirty else "") if head else "no git"
    except OSError:
        return "no git"


def deck(overrides):
    """The deck as the run will see it (-e LAB_TALK_DECK_ALL=1 lists every row)."""
    if not os.access(str(talk_run.PRIMARY), os.X_OK):
        raise PreviewError("build/phase2_primary is not built (make all)")
    env = talk_run.environment(os.environ, Path("/nonexistent"), "primary", overrides)
    listed = subprocess.run([str(talk_run.PRIMARY), "--talk-list"], cwd=str(ROOT), env=env, capture_output=True, text=True)
    slides = parse_deck(listed.stdout)
    if listed.returncode != 0 or not slides:
        raise PreviewError("build/phase2_primary --talk-list failed: %s" % (listed.stderr.strip() or listed.stdout.strip()))
    return slides


def sheet(path, title, pictures):
    if not pictures:
        return False
    if not os.access(str(SHEET), os.X_OK):
        raise PreviewError("build/talk_sheet is not built (make build/talk_sheet)")
    made = subprocess.run([str(SHEET), str(path), title] + [str(p) for p in pictures], capture_output=True, text=True)
    if made.returncode != 0:
        raise PreviewError("talk_sheet: %s" % (made.stderr.strip() or made.stdout.strip()))
    print("talk_preview: %s (%d pictures)" % (path, len(pictures)), flush=True)
    return True


def find_slide(slides, sid):
    for slide in slides:
        if slide["id"] == sid:
            return slide
    raise PreviewError("no slide %s in the deck (build/phase2_primary --talk-list lists them; a row that is off needs "
                       "-e LAB_TALK_DECK_ALL=1)" % sid)


def describe(slide):
    plays = ("plays %g s" % slide["length"]) if slide["length"] > 0 else "its length comes with its data"
    return "%s: %s, section %d, planned %g s, %s" % (slide["id"], slide["kind"], slide["section"], slide["planned"], plays)


def preview_slide(out, sid, times, pair, overrides, arguments, make_sheet=True):
    slides = deck(overrides)
    slide = find_slide(slides, sid)
    folder = out / sid
    talk_run.claim(folder)
    for old in folder.glob(sid + "_*.png"):
        remove(old)
    steps, pictures = slide_steps(slide, times, folder)
    seconds = 90 + 3 * len(times) + max(slide["length"], 0)
    status, _, _ = talk_run.run(folder / "run", script="\n".join(steps + ["quit"]), pair=pair, seconds=seconds,
                                arguments=arguments, overrides=overrides, name="preview " + sid)
    log = (folder / "run" / "primary.log").read_text(errors="replace")
    kept, notes = settle_pictures(pictures, log)
    for note in notes:
        print("talk_preview: " + note, flush=True)
    missing = [p for p in kept if not p.exists()]
    for path in kept:
        print("talk_preview: %s %s" % (path, "MISSING" if path in missing else ""), flush=True)
    made = [p for p in kept if p.exists()]
    if make_sheet and made:
        words = " ".join("held" if t == "held" else "%g" % t for t in times)
        sheet(folder / (sid + "_sheet.png"), fit_title(["%s / t %s / %s" % (describe(slide), words, commit()),
                                                        "%s / %s" % (describe(slide), commit()), describe(slide),
                                                        "%s / %s" % (sid, commit()), sid], len(made)), made)
    return status if status != 0 else (1 if missing else 0)


def companion_tool_ready():
    return os.access(str(COMPANION_PREVIEW), os.X_OK)


def companion_names():
    if not companion_tool_ready():
        raise PreviewError("%s is not built (make -C ../demo_phase2_RPI3B build/companion_preview)" % COMPANION_PREVIEW)
    listed = subprocess.run([str(COMPANION_PREVIEW), "--list"], capture_output=True, text=True)
    return [line.split()[1] for line in listed.stdout.splitlines() if len(line.split()) == 2]


def draw_companion(folder, name, seconds, slide=None, held=False):
    """companion_preview's pictures of one companion (OpenGL 2.1); returns their paths."""
    folder.mkdir(parents=True, exist_ok=True)
    env = talk_run.bare(os.environ)
    env.update(LAB_HIDDEN_WINDOW="1", LAB_FONT_BODY=talk_run.FONT)
    argv = [str(COMPANION_PREVIEW), str(folder), name, "--times", ",".join("%g" % s for s in seconds)]
    if slide:
        argv += ["--slide", slide]
    if held:
        argv.append("--held")
    made = subprocess.run(argv, env=env, capture_output=True, text=True)
    if made.returncode != 0:
        raise PreviewError("companion_preview %s: %s" % (name, (made.stderr.strip() or made.stdout.strip())))
    middle_name = name + ("_" + slide if slide else "") + ("_paused" if held else "")
    return [folder / ("%s_%s.png" % (middle_name, stamp(s))) for s in seconds]


def preview_companion(out, name, times, slide=None, held=False, make_sheet=True):
    names = companion_names()
    if name not in names:
        raise PreviewError("no companion %s in the Pi 3B+ build (it has: %s)" % (name, " ".join(names)))
    seconds = [COMPANION_HELD if t == "held" else t for t in times]
    seconds = sorted(set(seconds))
    folder = out / name
    talk_run.claim(folder)
    pictures = draw_companion(folder, name, seconds, slide, held)
    missing = [p for p in pictures if not p.exists()]
    for path in pictures:
        print("talk_preview: %s %s" % (path, "MISSING" if path in missing else ""), flush=True)
    if make_sheet and not missing:
        where = (", taken over on " + slide if slide else "") + (", a visitor's clock held" if held else "")
        words = " ".join("%g" % s for s in seconds)
        title = fit_title(["%s on the second display (OpenGL 2.1)%s / t %s / %s" % (name, where, words, commit()),
                           "%s, second display, OpenGL 2.1%s / %s" % (name, where, commit()),
                           "%s, OpenGL 2.1 / %s" % (name, commit()), name], len(pictures))
        sheet(folder / ("%s%s_sheet.png" % (name, "_" + slide if slide else "")), title, pictures)
    return 1 if missing else 0


def tour(out, pair, overrides, arguments):
    """Every slide at its middle and held from one start of the program; every page companion; with
    pair the second display's own pictures."""
    slides = deck(overrides)
    talk_run.claim(out)
    shots = out / "slides"
    shots.mkdir(parents=True, exist_ok=True)
    for old in list(shots.glob("*.png")) + list(out.glob("tour_*_sheet.png")):
        remove(old)
    steps = ["wait %g" % LINK_WAIT] if pair else []
    planned = []                                 # (slide, its pictures)
    for slide in slides:
        mid = middle(slide)
        slide_part, pictures = slide_steps(slide, [mid, "held"], shots, take_over=pair)
        steps += slide_part
        planned.append((slide, pictures))
    seconds = 120 + 10 * len(slides) + (4 * len(slides) if pair else 0)
    print("talk_preview: the tour, %d slides%s, one start of the program (at most %d s)" % (
        len(slides), " with the second display" if pair else "", seconds), flush=True)
    status, _, _ = talk_run.run(out / "run", script="\n".join(steps + ["quit"]), pair=pair, seconds=seconds,
                                arguments=arguments, overrides=overrides, name="tour")
    log = (out / "run" / "primary.log").read_text(errors="replace") if (out / "run" / "primary.log").exists() else ""
    lines, by_section, missing = [], {}, 0
    for slide, pictures in planned:
        kept, notes = settle_pictures(pictures, log)
        made = [p for p in kept if p.exists()]
        missing += len(kept) - len(made)
        by_section.setdefault(slide["section"], []).extend(made)
        lines.append("%-16s %-6s s%d  middle %6.2f s  %s%s" % (slide["id"], slide["kind"], slide["section"], middle(slide),
                                                               " ".join(p.name for p in made) or "NO PICTURE",
                                                               "".join("  (" + n.split(": ", 1)[-1] + ")" for n in notes)))
    stamp_text = commit()
    for section in sorted(by_section):
        count = sum(1 for s in slides if s["section"] == section)
        pictures = by_section[section]
        sheet(out / ("tour_s%d_sheet.png" % section), fit_title([
            "talk tour, section %d (%d slide%s): each at its middle, then held / %s" % (section, count, "" if count == 1 else "s", stamp_text),
            "tour, section %d: middle, held / %s" % (section, stamp_text), "tour s%d / %s" % (section, stamp_text),
            "tour s%d" % section], len(pictures)), pictures)

    # every page companion the deck uses, at its slide's middle and held (OpenGL 2.1)
    companions = []
    if companion_tool_ready():
        folder = out / "companions"
        for old in folder.glob("*.png"):
            remove(old)
        known = companion_names()
        for slide in slides:
            name = slide["companion"]
            if name in PAGE_COMPANIONS_ONLY:
                continue
            if name not in known:
                lines.append("%-16s companion %s: NOT IN THE PI 3B+ BUILD" % (slide["id"], name))
                missing += 1
                continue
            made = draw_companion(folder, name, [middle(slide), COMPANION_HELD], slide["id"])
            companions += [p for p in made if p.exists()]
            lines.append("%-16s companion %s: %s" % (slide["id"], name, " ".join(p.name for p in made)))
        sheet(out / "tour_companions_sheet.png", fit_title([
            "talk tour: the page companions (second display, OpenGL 2.1), at their slide's middle and held / %s" % stamp_text,
            "tour: page companions, OpenGL 2.1 / %s" % stamp_text, "tour: companions"], len(companions)), companions)
    else:
        lines.append("companions: %s is not built" % COMPANION_PREVIEW)

    # the second display's own pictures of the take-overs (its LAB_SECOND_SHOTS)
    if pair:
        folder = out / "second"
        folder.mkdir(exist_ok=True)
        for old in folder.glob("*.png"):
            remove(old)
        taken = sorted((out / "run" / "shots").glob("second_*.png"))
        for path in taken:
            path.replace(folder / path.name)
        taken = sorted(folder.glob("second_*.png"))
        if taken:
            shown = take_over_pictures(second_views(taken, [s["id"] for s in slides]))
            sheet(out / "tour_second_sheet.png", fit_title([
                "talk tour: the second display (Pi 3B+ build, OpenGL 2.1): the visitor's view, then each take-over / %s"
                % stamp_text, "tour: the second display, the take-overs / %s" % stamp_text, "tour: second display"],
                len(shown)), shown)
            lines.append("second display: %d pictures in %s (%d on the sheet: the visitor's view once, then each take-over)"
                         % (len(taken), folder, len(shown)))
        else:
            lines.append("second display: no pictures (it saves them with LAB_SECOND_SHOTS, lane second-main)")
    (out / "tour.txt").write_text("talk tour from %s; status %s\n%s\n" % (stamp_text, status, "\n".join(lines)))
    for line in lines:
        print("talk_preview: " + line, flush=True)
    print("talk_preview: the tour: status %s, %d pictures missing; %s" % (status, missing, out / "tour.txt"), flush=True)
    return status if status != 0 else (1 if missing else 0)


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    signal.signal(signal.SIGTERM, talk_run.interrupted)
    signal.signal(signal.SIGHUP, talk_run.interrupted)
    arguments = None
    if "--" in argv:
        cut = argv.index("--")
        argv, arguments = argv[:cut], argv[cut + 1:]
    parser = argparse.ArgumentParser(prog="talk_preview.py", description=__doc__.split("\n")[0])
    parser.add_argument("--out", required=True, help="an absolute folder")
    parser.add_argument("--slide", help="a slide's id (with --companion: the take-over's slide)")
    parser.add_argument("--companion", help="a second-display companion's name")
    parser.add_argument("--tour", action="store_true", help="every slide at its middle and held")
    parser.add_argument("--times", default="0 held", help='seconds and "held", e.g. "0 3.6 held"')
    parser.add_argument("--held", action="store_true", help="companion: a visitor's game whose clock the talk holds")
    parser.add_argument("--pair", action="store_true", help="also the second display (slides and the tour)")
    parser.add_argument("--no-sheet", action="store_true", help="the pictures only")
    parser.add_argument("-e", dest="env", action="append", default=[], metavar="NAME=VALUE")
    options = parser.parse_args(argv)
    try:
        out = Path(options.out)
        talk_run.check_out(out)
        overrides = [talk_run.split_setting(item) for item in options.env]
        talk_run.check_overrides(overrides)
        if options.tour:
            if options.slide or options.companion:
                raise PreviewError("--tour takes no --slide or --companion")
            return tour(out, options.pair, overrides, arguments)
        if options.companion:
            if options.pair or arguments or overrides:
                raise PreviewError("a companion is drawn by companion_preview: no --pair, -e or program arguments")
            return preview_companion(out, options.companion, parse_times(options.times), options.slide, options.held,
                                     not options.no_sheet)
        if options.slide:
            if options.held:
                raise PreviewError("--held is for a companion")
            return preview_slide(out, options.slide, parse_times(options.times), options.pair, overrides, arguments,
                                 not options.no_sheet)
        raise PreviewError("say what to draw: --slide ID, --companion NAME or --tour")
    except (PreviewError, talk_run.RunError) as problem:
        print("talk_preview: %s" % problem, file=sys.stderr, flush=True)
        return 2
    except KeyboardInterrupt:
        print("talk_preview: interrupted", file=sys.stderr, flush=True)
        return 130


if __name__ == "__main__":
    sys.exit(main())
