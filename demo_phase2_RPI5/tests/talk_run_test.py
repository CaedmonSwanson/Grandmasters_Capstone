#!/usr/bin/env python3
"""make check_talk_runner: the parts of tools/talk_run.py and tools/talk_preview.py that decide
what a run does, checked without starting any program.

The runner: how a .talk file's "#!" lines and a .board file are read (and which mistakes are refused
with the line's number), the steps the dial's stand-in is given, the environment each program gets
(the caller's CRT_* and LAB_* settings left out, every file a program could write pointed into the
run's folder, -e NAME= removing one), the rules that keep a run away from the user's things (the
hidden window, the runner's protections, the projects' config folders, a link of its own, an --out
folder of its own), how the stand-in's traffic is summarized, a free loopback port of its range, and
how a status and a log's slow frames and link errors are reported. The preview tool: the times, the
pictures' names, the deck's lines, the middle of a slide, the steps of a slide's series, which held
picture is kept (a hold or a loop, from the program's log), a sheet title that fits, and the tour's
bookkeeping after its run (with stand-ins for the program and the two drawing tools). Last, every
scripted run in tests/talk is read as the runner reads it, so a mistyped "#!" line fails here, in
make check, and not in the middle of a long run.

Standard library only; no window, no program started; files only in a temporary folder of the
system's (tempfile), removed at the end; one loopback socket is bound and closed to find a port.
Prints one line per failure and a summary; the status is 1 when anything failed.
"""
import contextlib
import io
from pathlib import Path
import re
import socket
import sys
import tempfile

sys.dont_write_bytecode = True               # no __pycache__ beside the tools
PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT / "tools"))
import talk_run  # noqa: E402
import talk_preview  # noqa: E402

FAILED = []
CHECKED = [0]


def check(condition, what):
    CHECKED[0] += 1
    if not condition:
        FAILED.append(what)
        print("FAIL: " + what)


def refused(call, what, needle=""):
    """call() must raise RunError or PreviewError whose text holds needle."""
    try:
        call()
    except (talk_run.RunError, talk_preview.PreviewError) as problem:
        check(needle in str(problem), "%s: refused, but the message %r does not say %r" % (what, str(problem), needle))
        return
    check(False, "%s: not refused" % what)


def test_directives():
    plan = talk_run.read_directives("# a comment\n#! pair\n#! board game.board\n#! sim turn 3; wait 1\n#! seconds 90\n"
                                    "#! args --talk-auto --talk-session '/a b'\n#! args --x\n#! env LAB_A=1\n#! env LAB_B=\n"
                                    "slide title\n# #! not a runner line: it does not start the line\n")
    check(plan["pair"] is True, "#! pair")
    check(plan["board"] == "game.board", "#! board")
    check(plan["sim"] == "turn 3; wait 1", "#! sim keeps the steps")
    check(plan["seconds"] == 90.0, "#! seconds")
    check(plan["args"] == ["--talk-auto", "--talk-session", "/a b", "--x"], "#! args, split as a shell does, added up")
    check(plan["env"] == [("LAB_A", "1"), ("LAB_B", "")], "#! env, an empty value kept (it removes)")
    empty = talk_run.read_directives("slide title\nquit\n")
    check(empty == {"pair": False, "board": None, "sim": None, "seconds": None, "args": [], "env": []}, "no #! lines: the defaults")
    check(talk_run.read_directives("#!pair\n")["pair"], "#!pair without a space")
    refused(lambda: talk_run.read_directives("ok\n#! pairs\n", "x.talk"), "an unknown #! word", "x.talk:2")
    refused(lambda: talk_run.read_directives("#! pair now\n"), "#! pair with words after it", "not a runner line")
    refused(lambda: talk_run.read_directives("#! seconds -3\n"), "negative seconds", "above 0")
    refused(lambda: talk_run.read_directives("#! seconds soon\n"), "seconds that are not a number", "above 0")
    refused(lambda: talk_run.read_directives("#! env NOEQUALS\n"), "#! env without =", "NAME=VALUE")
    refused(lambda: talk_run.read_directives("#! env 9X=1\n"), "#! env with a bad name", "NAME=VALUE")
    refused(lambda: talk_run.read_directives("#! board\n"), "#! board without a file", "not a runner line")


def test_board():
    steps = talk_run.read_board('# a game\nwait 0.5\nsend start\nsend move e2e4   # a comment\n'
                                'expect "the bot plays (\\S+)" 60\nexpect "#1 found"\nsend move \\1\n\n')
    check([s[0] for s in steps] == ["wait", "send", "send", "expect", "expect", "send"], "board steps in order")
    check(steps[0] == ("wait", 0.5), "wait")
    check(steps[2] == ("send", "move e2e4"), "send without its comment")
    check(steps[3][1].pattern == "the bot plays (\\S+)" and steps[3][2] == 60.0, "expect with a group and seconds")
    check(steps[4][1].pattern == "#1 found" and steps[4][2] == 60.0, "expect keeps a # inside its quotes; 60 s by default")
    check(steps[5] == ("send", "move \\1"), "send keeps \\1 for the run")
    refused(lambda: talk_run.read_board("jump e2\n", "g.board"), "an unknown board step", "g.board:1")
    refused(lambda: talk_run.read_board("wait soon\n"), "wait without seconds", "wait SECONDS")
    refused(lambda: talk_run.read_board('expect "(" 5\n'), "a bad regular expression", "bad regular expression")
    refused(lambda: talk_run.read_board('expect "a" 5 6\n'), "expect with three words", "expect")
    refused(lambda: talk_run.read_board("send\n"), "send with nothing", "not a board step")


def test_sim_script():
    check(talk_run.sim_script("turn 3; wait 1; click S400") == "waitfor HELLO; turn 3; wait 1; click S400",
          "the dial's steps wait for the program first")
    check(talk_run.sim_script(" waitfor P; turn 1") == "waitfor P; turn 1", "steps that begin with a waitfor keep theirs")
    check(talk_run.sim_script("WAITFOR hello; turn 1") == "WAITFOR hello; turn 1", "waitfor in capitals counts too")
    check(talk_run.sim_script("@steps.txt") == "@steps.txt", "an @FILE says for itself when to begin")


def test_environment():
    out = Path("/scratch/run")
    caller = {"PATH": "/bin", "HOME": "/h", "LAB_FONT_BODY": "/caller/font.ttf", "LAB_QUALITY": "x", "CRT_RENDER_FPS": "30",
              "LAB_TALK_SCRIPT": "quit", "OTHER": "kept"}
    primary = talk_run.environment(caller, out, "primary")
    check(primary["PATH"] == "/bin" and primary["OTHER"] == "kept", "the caller's other variables pass")
    check("LAB_QUALITY" not in primary and "CRT_RENDER_FPS" not in primary and "LAB_TALK_SCRIPT" not in primary,
          "the caller's LAB_* and CRT_* settings are left out")
    want = {"LAB_HIDDEN_WINDOW": "1", "LAB_DISPLAY_CONFIG_DIR": "/scratch/run/config/primary",
            "LAB_STATS_FILE": "/scratch/run/primary.stats", "LAB_FONT_BODY": "visual_lab/assets/fonts/LiberationSans-Regular.ttf",
            "LAB_BOARD_PORT": "none", "LAB_TREE_CONF": "/scratch/run/config/tree.conf", "LAB_LIVE_DIR": "/scratch/run/live",
            "LAB_LIVE_CLEANUP": "1", "LAB_TALK_STATE_DIR": "/scratch/run/state", "LAB_TALK_CAPTURE": "/scratch/run/shots",
            "LAB_PLAY_CAPTURE": "/scratch/run/shots", "LAB_SLOW_FRAME_MS": "100"}
    for name, value in want.items():
        check(primary.get(name) == value, "primary: %s=%s (got %r)" % (name, value, primary.get(name)))
    second = talk_run.environment(caller, out, "secondary")
    check(second["LAB_DISPLAY_CONFIG_DIR"] == "/scratch/run/config/secondary" and second["LAB_STATS_FILE"] == "/scratch/run/secondary.stats",
          "secondary: its own config folder and statistics file")
    check(second["LAB_SECOND_SHOTS"] == "/scratch/run/shots" and "LAB_TALK_STATE_DIR" not in second,
          "secondary: its pictures into shots/, none of the primary's own settings")
    changed = talk_run.environment(caller, out, "primary", [("LAB_FONT_BODY", ""), ("LAB_TALK_TEXT", "/s/text.conf"),
                                                            ("LAB_STATS_FILE", "off")])
    check("LAB_FONT_BODY" not in changed, "-e LAB_FONT_BODY= removes it (the old show's Arial)")
    check(changed["LAB_TALK_TEXT"] == "/s/text.conf", "-e LAB_TALK_TEXT passes like any LAB_* setting")
    check(changed["LAB_STATS_FILE"] == "off", "-e changes a setting of the runner")
    quiet = talk_run.environment(caller, out, "primary", [("LAB_SLOW_FRAME_MS", "")])
    check("LAB_SLOW_FRAME_MS" not in quiet and "LAB_SLOW_FRAME_MS" not in second, "-e LAB_SLOW_FRAME_MS= turns it off; the second display has none")
    bare = talk_run.bare(caller)
    check(set(bare) == {"PATH", "HOME", "OTHER"}, "a stand-in gets the caller's environment without LAB_* and CRT_*")


def test_safety():
    refused(lambda: talk_run.check_overrides([("LAB_HIDDEN_WINDOW", "0")]), "a window that shows", "hidden")
    refused(lambda: talk_run.check_overrides([("LAB_HIDDEN_WINDOW", "")]), "the hidden window removed", "hidden")
    # the settings that keep a run away from the user's things (CONTRACT.md 10.3, platform.md 2.9), named here
    for name in ("LAB_DISPLAY_CONFIG_DIR", "LAB_STATS_FILE", "LAB_TREE_CONF", "LAB_LIVE_DIR", "LAB_TALK_CAPTURE",
                 "LAB_PLAY_CAPTURE", "LAB_BOARD_PORT"):
        refused(lambda name=name: talk_run.check_overrides([(name, "")]), "%s removed" % name, "cannot be removed")
    refused(lambda: talk_run.check_overrides([("LAB_DISPLAY_CONFIG_DIR", str(talk_run.ROOT / "config"))]),
            "the Pi 5 project's config folder", "config folder")
    refused(lambda: talk_run.check_overrides([("LAB_DISPLAY_CONFIG_DIR", "config")]), "config, relative", "config folder")
    refused(lambda: talk_run.check_overrides([("LAB_DISPLAY_CONFIG_DIR", str(talk_run.RPI3B / "config"))]),
            "the Pi 3B+ project's config folder", "config folder")
    refused(lambda: talk_run.check_overrides([("LAB_TREE_CONF", "config/tree.conf")]), "the project's tree.conf", "config folder")
    try:
        talk_run.check_overrides([("LAB_DISPLAY_CONFIG_DIR", "/scratch/cfg"), ("LAB_FONT_BODY", ""), ("LAB_STATS_FILE", "off"),
                                  ("LAB_HIDDEN_WINDOW", "1"), ("LAB_TALK_DECK_ALL", "1")])
        check(True, "")
    except talk_run.RunError as problem:
        check(False, "harmless settings refused: %s" % problem)
    refused(lambda: talk_run.check_arguments(["--recorded", "--link-config", "config/link.conf"]), "--link-config", "owns the link")
    refused(lambda: talk_run.check_arguments(["--port=45353"]), "--port=", "owns the link")
    talk_run.check_arguments(["--talk", "--talk-fresh", "--talk-session", "/s"])
    refused(lambda: talk_run.check_out(Path("relative/out")), "a relative --out", "absolute")
    refused(lambda: talk_run.check_out(talk_run.ROOT), "the project as --out", "folder of its own")
    refused(lambda: talk_run.check_out(talk_run.ROOT / "tests"), "a project folder as --out", "folder of its own")
    refused(lambda: talk_run.check_out(talk_run.ROOT.parent), "the projects' parent as --out", "folder of its own")
    refused(lambda: talk_run.check_out(talk_run.RPI3B / "config"), "the Pi 3B+ config folder as --out", "folder of its own")
    refused(lambda: talk_run.check_out(Path.home()), "the home folder as --out", "folder of its own")
    refused(lambda: talk_run.check_out(Path("/")), "/ as --out", "folder of its own")
    talk_run.check_out(talk_run.ROOT / "build" / "captures" / "script")
    talk_run.check_out(Path("/private/tmp/somewhere/run"))
    check(True, "")


def test_claim():
    """The tools clear only folders they made: a new one, an empty one, or one with their marker."""
    with tempfile.TemporaryDirectory() as scratch:
        base = Path(scratch)
        talk_run.claim(base / "new" / "run")
        check((base / "new" / "run" / talk_run.MARKER).is_file(), "a new folder is made and marked")
        (base / "empty").mkdir()
        talk_run.claim(base / "empty")
        check((base / "empty" / talk_run.MARKER).is_file(), "an empty folder is marked")
        (base / "new" / "run" / "shots").mkdir()
        talk_run.claim(base / "new" / "run")
        check(True, "")
        (base / "someone").mkdir()
        (base / "someone" / "config").mkdir()
        (base / "someone" / "config" / "settings.txt").write_text("theirs")
        refused(lambda: talk_run.claim(base / "someone"), "a folder with someone's files", "did not make")
        check((base / "someone" / "config" / "settings.txt").read_text() == "theirs", "someone's files stay as they were")
        (base / "a_file").write_text("x")
        refused(lambda: talk_run.claim(base / "a_file"), "a file as a folder", "is a file")


def test_sim_summary():
    log = ["0.500 > @HB 500 0 00 00 3 0 0", "1.777 < ?", "1.777 > @HELLO ece453-ctl 1 F1 0", "1.795 < V 0",
           "1.850 > @ENC 1849622 1", "2.043 > @DET 2043261 +1 1", "2.303 > @DET 2303243 +1 2", "2.557 > @DET 2557296 +1 3",
           "3.558 > @BTN 3557665 S400 1", "3.716 > @BTN 3716164 S400 0", "not a log line"]
    summary = talk_run.summarize_sim(log)
    check(summary["asked"] == 1.777, "the program's first ? is when it asked")
    check(summary["turns"] == [2.043, 2.303, 2.557] and summary["value"] == "3", "three turns, the dial then at 3")
    check(summary["presses"] == [(3.558, "S400", True), (3.716, "S400", False)], "SW400 down, then up")
    check(summary["received"] == ["?", "V 0"], "the lines the program sent")
    report = "\n".join(talk_run.sim_report(summary))
    check("asked for the board" in report and "3 turns" in report and "all after the primary asked" in report
          and "S400 pressed at 3.56 s" in report and "?, V 0" in report, "the record says it all:\n" + report)
    early = talk_run.sim_report(talk_run.summarize_sim(["0.200 > @DET 200 +1 1"]))
    check(any("never asked" in line for line in early) and any("BEFORE THE PRIMARY ASKED" in line for line in early),
          "a turn before the program listened is called lost")


def test_port_and_status():
    port = talk_run.free_port(12345)
    first, count = talk_run.PORTS
    check(first <= port < first + count, "a port of the runner's range (%d)" % port)
    probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        probe.bind(("127.0.0.1", port))
        check(True, "")
    except OSError:
        check(False, "the port it gave (%d) is held" % port)
    finally:
        probe.close()
    check(port not in (45353, 45363), "never the Pis' or the Mac show's port")
    check(talk_run.exit_status(0) == 0 and talk_run.exit_status(3) == 3, "a program's own status")
    check(talk_run.exit_status(-15) == 143 and talk_run.exit_status(-11) == 139, "a signal as 128 + its number")


def test_health():
    log = ("Talk: slide 1/26 title (window)\nSlow frame: 120.5 ms since the previous frame (its work 3.0 ms)\n"
           "SLOW FRAME player: cpu 17.2 ms = blobs 0.1, vga 0.2\nlink: ERROR: STATE does not fit LINK_STATE_MAX_BYTES (9500)\n")
    check(talk_run.log_health(log) == (2, 120.5, 1), "slow frames of both programs and a link error are counted")
    check(talk_run.health_note("primary", "quiet\n") == "primary: no slow frame, no link error", "a clean log says so")
    check("2 slow frames (worst 120.5 ms), 1 link error" in talk_run.health_note("primary", log), "a troubled log says how")
    # What was measured: never "no slow frame" from a program that logged none (the wave 3 check's item 5).
    check(talk_run.slow_logging("primary", {"LAB_SLOW_FRAME_MS": "100"}) == "over 100 ms" and talk_run.slow_logging("primary", {}) is None
          and talk_run.slow_logging("secondary", {"LAB_FRAME_TIMING": "cpu"}) == "over 15 ms of CPU"
          and talk_run.slow_logging("secondary", {"LAB_FRAME_TIMING": "0"}) is None, "which program logs which slow frames")
    check(talk_run.health_note("primary", "quiet\n", None, "LAB_SLOW_FRAME_MS unset")
          == "primary: slow frames not logged (LAB_SLOW_FRAME_MS unset), no link error", "a program that logged none says so")
    check(talk_run.health_note("primary", "quiet\n", "over 100 ms") == "primary: no slow frame over 100 ms, no link error",
          "a clean log names the limit it was measured against")
    shots = ("Talk script: saved /s/a.png\nSlow frame: 150.0 ms since the previous frame\n"
             "Slow frame: 120.5 ms since the previous frame\nTalk: captured /s/b.png\nSlow frame: 130.0 ms since\n")
    check(talk_run.slow_after_shots(shots) == (2, 120.5), "the first slow frame after each saved picture is the picture's")
    check("3 slow frames over 100 ms (worst 150.0 ms; 2 right after a saved picture, the others' worst 120.5 ms)"
          in talk_run.health_note("primary", shots, "over 100 ms"), "the note tells the pictures' frames from the others")
    check(talk_run.troubled(shots) and not talk_run.troubled("Second shot: /s/c.png (90 ms)\nSLOW FRAME player: cpu 95.0 ms\n")
          and not talk_run.troubled("Slow frame: 150.0 ms\n", logged=False), "only a slow frame no picture explains is shown loud")


def test_preview():
    check(talk_preview.parse_times("3.6 0, held 3.6") == [0.0, 3.6, "held"], "times sorted, once each, held last")
    check(talk_preview.parse_times("held") == ["held"], "held alone")
    try:
        talk_preview.parse_times("0 soon")
        check(False, "a word that is not a time: not refused")
    except talk_preview.PreviewError:
        check(True, "")
    check(talk_preview.stamp(3.6) == "t0003.60" and talk_preview.stamp(0) == "t0000.00" and talk_preview.stamp(3600) == "t3600.00",
          "a picture's time as companion_preview names it")
    slides = talk_preview.parse_deck("0\ttitle\twindow\t0\t0\t4\tnone\n2\tsys_blocks\tpage\t1\t27\t5\tnone\n"
                                     "24\ttree_real\twindow\t5\t15\t-1\tbot_search\nnot a line\n")
    check([s["id"] for s in slides] == ["title", "sys_blocks", "tree_real"], "the deck's lines")
    check(slides[2]["length"] == -1 and slides[2]["companion"] == "bot_search" and slides[1]["section"] == 1, "the deck's fields")
    check(talk_preview.middle(slides[1]) == 2.5, "the middle: half the length")
    check(talk_preview.middle(slides[2]) == 7.5, "a length known only with its data: half the planned time")
    check(talk_preview.loop_end(slides[0]) == 3.98 and talk_preview.loop_end(slides[2]) is None, "the end of one pass")
    folder = Path("/s/shots")
    steps, pictures = talk_preview.slide_steps(slides[1], [0.0, 3.0, "held"], folder)
    check(steps[:6] == ["slide sys_blocks", "timer stop", "timer reset", "until ready", "pause", "wait 0.5"],
          "a slide is entered, its timer stopped at 0:00 (the engine starts it on leaving the opening), warm, paused, settled")
    check("seek 3" in steps and "shot /s/shots/sys_blocks_t0003.00.png" in steps, "a time: seek, then shot")
    check(steps[-5:] == ["seek 1000000", "resume", "frames 3", "shot /s/shots/sys_blocks_held.png", "log"],
          "held: past the end, playing, then its state")
    check([k for k, _, _ in pictures] == ["time", "time", "end", "held"], "the pictures of a series")
    steps, _ = talk_preview.slide_steps(slides[2], [7.5, "held"], folder, take_over=True)
    check(steps[-6:] == ["takeover on", "frames 2", "expect second=slide", "wait 1.5", "takeover off", "frames 2"],
          "a pair's tour takes over a slide with a companion")
    steps, _ = talk_preview.slide_steps(slides[0], [2.0, "held"], folder, take_over=True)
    check("takeover on" not in steps, "no take-over without a companion")
    saved = "Talk script: saved /s/shots/sys_blocks_held.png\n"
    log_held = saved + "TALK STATE slide=sys_blocks slide_n=3 play=held covered=0\n"
    log_loop = saved + "TALK STATE slide=sys_blocks slide_n=3 play=run covered=0\n"
    check(talk_preview.held_slides(log_held) == {"/s/shots/sys_blocks_held.png": True}, "a held slide is seen in the log")
    check(talk_preview.held_slides(log_loop) == {"/s/shots/sys_blocks_held.png": False}, "a looping slide is seen in the log")
    _, pictures = talk_preview.slide_steps(slides[1], [0.0, "held"], folder)
    removed = []
    keep = talk_preview.remove
    talk_preview.remove = removed.append              # nothing is deleted by this test
    try:
        kept, notes = talk_preview.settle_pictures(pictures, log_held)
        check([p.name for p in kept] == ["sys_blocks_t0000.00.png", "sys_blocks_held.png"] and
              [p.name for p in removed] == ["sys_blocks_t0004.98.png"] and not notes, "a hold keeps its held picture")
        removed.clear()
        kept, notes = talk_preview.settle_pictures(pictures, log_loop)
        check([p.name for p in kept] == ["sys_blocks_t0000.00.png", "sys_blocks_t0004.98.png"] and
              [p.name for p in removed] == ["sys_blocks_held.png"] and len(notes) == 1 and "loops" in notes[0],
              "a loop keeps the end of its pass, and says so")
        removed.clear()
        kept, notes = talk_preview.settle_pictures(pictures, "Talk script: saved /s/shots/sys_blocks_t0000.00.png\n")
        check(len(kept) == 3 and not removed and not notes, "a run that ended before its held picture: nothing removed")
    finally:
        talk_preview.remove = keep
    views = talk_preview.second_views([Path("/s/second_048_rfid_smith_rfid_match_t0.5.png"),
                                       Path("/s/second_009_sys_overview_player_t0.5.png"), Path("/s/other.png")],
                                      ["rfid_smith", "rfid", "sys_overview"])
    check([(v[1], v[2]) for v in views] == [("rfid_smith", "rfid_match"), ("sys_overview", "player")],
          "the second display's picture names split by the deck's ids: %s" % views)
    long_title = "x" * 200
    check(talk_preview.fit_title([long_title, "short"], 4) == "short", "a title too long for the sheet gives way")
    check(talk_preview.fit_title(["fits well", "short"], 1) == "fits well", "a title that fits is kept")
    check(len(talk_preview.fit_title([long_title], 1)) * talk_preview.SHEET_CHAR_PX <= 16 + 496, "the last resort is cut to fit")


def test_tour_bookkeeping():
    """The tour's work after its run, with the program, talk_sheet and companion_preview replaced by
    stand-ins in this test: which held picture each slide keeps, the second display's pictures moved
    into second/, the sheets asked for, tour.txt. Files only in a temporary folder (tempfile)."""
    deck = talk_preview.parse_deck("0\ttitle\twindow\t0\t0\t4\tnone\n1\trfid_board\twindow\t2\t20\t9.9\ttimeline\n"
                                   "2\tbot_tt\tpage\t5\t10\t5\tbot_search\n")
    loops = {"title"}
    runs, sheets, drawn = [], [], []

    def fake_run(out, script=None, **options):
        """The program's part: every shot saved, every log after a held shot with play=held or run."""
        runs.append((out, script, options))
        (out / "shots").mkdir(parents=True, exist_ok=True)
        lines, current = [], None
        for step in script.splitlines():
            if step.startswith("slide "):
                current = step.split()[1]
            elif step.startswith("shot "):
                Path(step[5:]).write_bytes(b"picture")
                lines.append("Talk script: saved " + step[5:])
            elif step == "log":
                lines.append("TALK STATE slide=%s play=%s covered=0" % (current, "run" if current in loops else "held"))
        for name in ("second_001_title_player_t0.5.png", "second_002_rfid_board_player_t0.5.png",
                     "second_003_rfid_board_timeline_t0.5.png"):
            (out / "shots" / name).write_bytes(b"picture")
        (out / "primary.log").write_text("\n".join(lines) + "\n")
        return 0, 1.0, []

    def fake_draw(folder, name, seconds, slide=None, held=False):
        folder.mkdir(parents=True, exist_ok=True)
        drawn.append((name, slide, tuple(seconds)))
        paths = [folder / ("%s_%s_%s.png" % (name, slide, talk_preview.stamp(s))) for s in seconds]
        for path in paths:
            path.write_bytes(b"picture")
        return paths

    saved = (talk_preview.talk_run.run, talk_preview.deck, talk_preview.sheet, talk_preview.companion_tool_ready,
             talk_preview.companion_names, talk_preview.draw_companion, talk_preview.commit)
    talk_preview.talk_run.run = fake_run
    talk_preview.deck = lambda overrides: deck
    talk_preview.sheet = lambda path, title, pictures: sheets.append((path.name, title, [p.name for p in pictures]))
    talk_preview.companion_tool_ready = lambda: True
    talk_preview.companion_names = lambda: ["bot_search", "testcard"]
    talk_preview.draw_companion = fake_draw
    talk_preview.commit = lambda: "branch abc1234"
    try:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder) / "tour"
            with contextlib.redirect_stdout(io.StringIO()):          # the tour's own lines stay out of make check's log
                status = talk_preview.tour(out, True, [], None)
            check(status == 0, "the tour's status (%s)" % status)
            script = runs[0][1].splitlines()
            check(script[:4] == ["wait 5", "slide title", "timer stop", "timer reset"] and script[-1] == "quit",
                  "a pair's tour waits for the link, stops the timer at every slide, and quits at the end")
            check(script.count("takeover on") == 2, "a take-over on each slide with a companion (rfid_board, bot_tt)")
            kept = sorted(p.name for p in (out / "slides").glob("*.png"))
            check(kept == ["bot_tt_held.png", "bot_tt_t0002.50.png", "rfid_board_held.png", "rfid_board_t0004.95.png",
                           "title_t0002.00.png", "title_t0003.98.png"],
                  "holds keep their held picture, the loop the end of its pass: %s" % kept)
            check(len(list((out / "second").glob("second_*.png"))) == 3, "the second display's pictures moved into second/")
            check(drawn == [("bot_search", "bot_tt", (2.5, 3600.0))], "a page companion at its slide's middle and held: %s" % drawn)
            names = [name for name, _, _ in sheets]
            check(names == ["tour_s0_sheet.png", "tour_s2_sheet.png", "tour_s5_sheet.png", "tour_companions_sheet.png",
                            "tour_second_sheet.png"], "a sheet a section, the companions', the second display's: %s" % names)
            check(sheets[-1][2] == ["second_001_title_player_t0.5.png", "second_003_rfid_board_timeline_t0.5.png"],
                  "the second display's sheet: the visitor's view once, then the take-over: %s" % sheets[-1][2])
            check(all("branch abc1234" in title for _, title, pictures in sheets if len(pictures) >= 2),
                  "every sheet of two pictures or more names the commit (one picture leaves no room)")
            listing = (out / "tour.txt").read_text()
            check("title" in listing and "no held frame" in listing and "second display: 3 pictures" in listing,
                  "tour.txt lists the slides, the loop and the second display's pictures")
    finally:
        (talk_preview.talk_run.run, talk_preview.deck, talk_preview.sheet, talk_preview.companion_tool_ready,
         talk_preview.companion_names, talk_preview.draw_companion, talk_preview.commit) = saved


def test_scripted_runs():
    folder = PROJECT / "tests" / "talk"
    files = sorted(folder.glob("*.talk"))
    check(len(files) >= 2, "tests/talk holds the scripted runs (smoke, sim_dial)")
    for path in files:
        text = path.read_text()
        try:
            plan = talk_run.read_directives(text, path.name)
        except talk_run.RunError as problem:
            check(False, str(problem))
            continue
        check(text.startswith("#"), "%s begins with # lines that say what it tests" % path.name)
        if plan["board"]:
            board = folder / plan["board"]
            check(board.is_file(), "%s: its board file %s exists" % (path.name, plan["board"]))
            if board.is_file():
                try:
                    talk_run.read_board(board.read_text(), board.name)
                except talk_run.RunError as problem:
                    check(False, str(problem))
        if plan["board"] and plan["sim"]:
            check(False, "%s: a board and a sim are two stand-ins for one port" % path.name)
        steps = [line.split("#", 1)[0].strip() for line in re.split(r"[;\n]", text)]
        steps = [s for s in steps if s]
        check(steps and steps[-1] in ("quit", "key ENTER"), "%s ends the talk (quit, or Ctrl+Q then Enter), else it runs "
                                                            "to its time limit" % path.name)


for test in (test_directives, test_board, test_sim_script, test_environment, test_safety, test_sim_summary,
             test_claim, test_port_and_status, test_health, test_preview, test_tour_bookkeeping, test_scripted_runs):
    test()
print("talk runner: %d checks, %d failed" % (CHECKED[0], len(FAILED)))
sys.exit(1 if FAILED else 0)
