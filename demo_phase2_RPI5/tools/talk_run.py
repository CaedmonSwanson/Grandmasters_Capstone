#!/usr/bin/env python3
"""talk_run.py - runs the display programs for a test: hidden, bounded, and shut in one folder.

One command starts build/phase2_primary (the talk with --talk --talk-fresh, or any other mode after
"--") in a hidden window, with a script of steps if one is given, and stops everything it started,
by process group, when the primary ends, the time limit is reached, or the runner gets Ctrl-C,
SIGTERM or SIGHUP. Everything a run writes goes under the folder given with --out: the logs, the
pictures, the statistics, the board and curves files a program would otherwise write into config/,
tree.conf, the live search folders and the talk's recovery files. Nothing of the user's is read or
written: not config/vga.conf, curves.conf, curves_peer.conf or tree.conf, not the Mac show's
/tmp/ece453-mac-show, not ports 45353 or 45363, and no discovery beacon leaves the machine
(platform.md 2.3.1, 2.9; CONTRACT.md 10.3). The tool clears only a folder it made itself (its
marker file .talk_run); any other folder that is not empty is refused.

With --pair the Pi 3B+ project's own second display program (its OpenGL 2.1 build) runs beside the
primary on a loopback port of this run. With --board the chessboard stand-in (control_board_fw's
pty_board) is the input board's serial port and a .board file plays it; with --sim the input board
stand-in tools/board_sim.py is the port instead, the one that can turn the dial (CONTRACT.md 10.8).
A scripted run is a file in tests/talk/: a LAB_TALK_SCRIPT file whose "#!" lines are for this
runner; --all runs every one of them and prints a table. tools/talk_preview.py is built on it.

  tools/talk_run.py --out DIR [--file X.talk | --script 'step; step'] [--pair] [--board X.board]
                    [--sim 'STEPS'] [--seconds N] [-e NAME=VALUE]... [-- PRIMARY ARGUMENTS]
  tools/talk_run.py --all tests/talk --out DIR [--pair] [--seconds N] [-e NAME=VALUE]...

  --out DIR      an absolute folder: new, empty, or one this tool made (it clears its own files)
  --file X.talk  the script, as LAB_TALK_SCRIPT=@X.talk, and its "#!" lines (below)
  --script S     the script's steps on the command line (";" between them)
  --pair         also the second display, linked on 127.0.0.1 (else the primary gets --single)
  --board FILE   the chessboard stand-in, played by FILE: "wait S", "send LINE" (a pty_board
                 command), 'expect "REGEX" [S]' (waits up to S seconds, default 60, for REGEX in
                 what the primary's log wrote after the last match; "\\1" in a later send is its
                 first group)
  --sim STEPS    the input board stand-in, tools/board_sim.py --script STEPS; its steps begin once
                 the primary has asked for the board ("waitfor HELLO" is put in front unless the
                 steps begin with their own waitfor or are an @FILE)
  --seconds N    the longest the run may take (default 120; a file's "#! seconds" when not given);
                 the second display and the dial's stand-in also end by themselves 15 s after it
  -e NAME=VALUE  a variable for every program of the run, set after the runner's own; NAME= with
                 nothing after "=" removes one the runner would set (-e LAB_FONT_BODY= for an old
                 show picture). The runner's safety settings can be changed but never removed, and
                 LAB_HIDDEN_WINDOW stays 1.
  -- ARGS        the primary's arguments in place of --talk --talk-fresh (the old modes); the
                 runner adds --single, or its own --link-config with --pair

  "#!" lines of a .talk file (each is a comment to the script itself):
    #! pair            #! board NAME.board        #! sim STEPS        #! seconds 90
    #! args --talk-auto                           #! env NAME=VALUE
  A board file or an @FILE of sim steps is named relative to the .talk file.

Slow frames: the primary logs every frame interval over LAB_SLOW_FRAME_MS (the runner sets 100, the
after-wave soak's bound, LANES.md 5; -e LAB_SLOW_FRAME_MS=50 changes it, -e LAB_SLOW_FRAME_MS= turns it
off); the second display logs a frame over 15 ms of CPU only with -e LAB_FRAME_TIMING=cpu. run.log's
health line counts them, says how many came right after a saved picture (reading the canvas back and
writing the PNG costs 117-184 ms a picture on this Mac), and says "not logged" for a program that
logged none, so it never reports a measurement that was not made.

What a run leaves in DIR: run.log (this tool's own record: what it started, with which process
ids, port and settings, the stand-ins' traffic, the end), primary.log, secondary.log, board.log or
sim.log, primary.stats and secondary.stats, shots/ (the script's pictures, and the second display's
own with --pair), config/, state/, live/. The status is the primary's (3: a script's step or expect
failed), 124 when the time limit stopped the run, 5 when a board file's expect failed, 6 when the
second display ended by itself during a run that otherwise passed, 2 for a mistake in the
command, a file or the build; --all: 0 when every run passed, else 1. Python 3.9, standard library.
"""
import argparse
import os
from pathlib import Path
import re
import shlex
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time

ROOT = Path(__file__).resolve().parents[1]            # demo_phase2_RPI5
RPI3B = ROOT.parent / "demo_phase2_RPI3B"
FIRMWARE = ROOT.parent / "control_board_fw"
PRIMARY = ROOT / "build" / "phase2_primary"
SECONDARY = RPI3B / "build" / "phase2_secondary"       # the Pi 3B+'s own build: OpenGL 2.1
PTY_BOARD = FIRMWARE / "build" / "host" / "pty_board"
BOARD_SIM = ROOT / "tools" / "board_sim.py"
FONT = "visual_lab/assets/fonts/LiberationSans-Regular.ttf"   # the Pis' body font, in both projects
TALK_ARGS = ["--talk", "--talk-fresh"]
DEFAULT_SECONDS = 120.0
PORTS = (48100, 800)            # this runner's loopback ports: 48100 to 48899 (platform.md 2.9)
SLOW_FRAME_MS = "100"           # the primary's LAB_SLOW_FRAME_MS by default: the after-wave soak's bound (LANES.md 5)
STOP_GRACE = 5.0                # seconds between SIGTERM and SIGKILL
BACKSTOP = 15.0                 # a program that could outlive a killed runner ends itself this long after the limit
MARKER = ".talk_run"            # in every folder these tools made: the only folders they ever clear
STATUS_TIMEOUT, STATUS_BOARD, STATUS_SECOND, STATUS_USAGE = 124, 5, 6, 2

# What keeps a run away from the user's things. These may be pointed elsewhere with -e but never
# removed; LAB_HIDDEN_WINDOW may not change at all (no window may ever appear on this Mac).
PROTECTED = ("LAB_HIDDEN_WINDOW", "LAB_DISPLAY_CONFIG_DIR", "LAB_STATS_FILE", "LAB_TREE_CONF", "LAB_LIVE_DIR",
             "LAB_TALK_CAPTURE", "LAB_PLAY_CAPTURE", "LAB_BOARD_PORT")
# Arguments the runner owns: the link is its loopback pair or none at all.
REFUSED_ARGS = ("--link-config", "--port")
NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]*$")


class RunError(Exception):
    """A mistake in the command, a .talk or .board file, or a missing build: status 2."""


# ---- pure parts (tests/talk_run_test.py reaches them without starting anything) ----------------

def read_directives(text, where="script"):
    """The "#!" lines of a .talk file as a dict: pair, board, sim, seconds, args, env."""
    plan = {"pair": False, "board": None, "sim": None, "seconds": None, "args": [], "env": []}
    for number, line in enumerate(text.splitlines(), 1):
        if not line.startswith("#!"):
            continue
        word, _, rest = line[2:].strip().partition(" ")
        rest = rest.strip()
        place = "%s:%d" % (where, number)
        if word == "pair" and not rest:
            plan["pair"] = True
        elif word in ("board", "sim") and rest:
            plan[word] = rest
        elif word == "seconds":
            plan["seconds"] = positive_seconds(rest, place)
        elif word == "args" and rest:
            plan["args"] += shlex.split(rest)
        elif word == "env" and rest:
            plan["env"].append(split_setting(rest, place))
        else:
            raise RunError("%s: not a runner line: %r (pair, board FILE, sim STEPS, seconds N, args ..., env NAME=VALUE)"
                           % (place, line))
    return plan


def positive_seconds(text, place):
    try:
        seconds = float(text)
    except ValueError:
        seconds = -1.0
    if not 0 < seconds < 86400:
        raise RunError("%s: seconds must be a number above 0, not %r" % (place, text))
    return seconds


def split_setting(text, place="-e"):
    """NAME=VALUE as (NAME, VALUE); an empty VALUE means: remove NAME."""
    name, equals, value = text.partition("=")
    if not equals or not NAME.match(name):
        raise RunError("%s: expected NAME=VALUE, not %r" % (place, text))
    return name, value


def read_board(text, where="board"):
    """A .board file as a list of steps: ("wait", seconds), ("send", line), ("expect", regex, seconds)."""
    steps = []
    for number, raw in enumerate(text.splitlines(), 1):
        place = "%s:%d" % (where, number)
        line = raw.strip()
        if line.startswith("expect "):                       # the regex may hold a "#"
            try:
                words = shlex.split(line[len("expect "):], comments=True)
            except ValueError as problem:
                raise RunError("%s: %s" % (place, problem))
            if not 1 <= len(words) <= 2:
                raise RunError('%s: expect "REGEX" [SECONDS]' % place)
            try:
                pattern = re.compile(words[0])
            except re.error as problem:
                raise RunError("%s: bad regular expression: %s" % (place, problem))
            limit = positive_seconds(words[1], place) if len(words) == 2 else 60.0
            steps.append(("expect", pattern, limit))
            continue
        line = line.split("#", 1)[0].strip()
        if not line:
            continue
        command, _, rest = line.partition(" ")
        rest = rest.strip()
        if command == "wait":
            try:
                seconds = float(rest)
            except ValueError:
                seconds = -1.0
            if not 0 <= seconds < 86400:
                raise RunError("%s: wait SECONDS, not %r" % (place, rest))
            steps.append(("wait", seconds))
        elif command == "send" and rest:
            steps.append(("send", rest))
        else:
            raise RunError("%s: not a board step: %r (wait S, send LINE, expect \"REGEX\" [S])" % (place, raw))
    return steps


def sim_script(steps):
    """board_sim's script for a run: its steps start once the primary has asked for the board.

    board_sim plays its script from the moment it starts, but the primary opens the port only in its
    first frame and then drops what arrives for half a second; a turn before that would be lost. So
    "waitfor HELLO" (until the primary's "?" was answered) comes first, unless the steps already
    begin with a waitfor or are an @FILE (which then says for itself when to begin)."""
    steps = steps.strip()
    first = steps.split(";", 1)[0].split("#", 1)[0].strip().lower()
    if steps.startswith("@") or first.startswith("waitfor"):
        return steps
    return "waitfor HELLO; " + steps


def bare(base):
    """The caller's environment without its CRT_* and LAB_* settings (a stand-in's)."""
    return {k: v for k, v in base.items() if not k.startswith(("CRT_", "LAB_"))}


def environment(base, out, role, overrides=()):
    """The environment of one program of a run: base without the caller's CRT_* and LAB_* settings,
    then every file the program could write pointed into out, then the overrides (an empty value
    removes the variable). role: "primary" or "secondary"."""
    env = bare(base)
    env.update(LAB_HIDDEN_WINDOW="1",
               LAB_DISPLAY_CONFIG_DIR=str(out / "config" / role),   # vga.conf, curves.conf, curves_peer.conf
               LAB_STATS_FILE=str(out / (role + ".stats")),         # not /tmp/ece453-crt-<role>.stats
               LAB_FONT_BODY=FONT,
               LAB_BOARD_PORT="none")
    if role == "primary":
        env.update(LAB_SLOW_FRAME_MS=SLOW_FRAME_MS,                  # a log line for every frame over 100 ms
                   LAB_TREE_CONF=str(out / "config" / "tree.conf"),
                   LAB_LIVE_DIR=str(out / "live"), LAB_LIVE_CLEANUP="1",
                   LAB_TALK_STATE_DIR=str(out / "state"),
                   LAB_TALK_CAPTURE=str(out / "shots"), LAB_PLAY_CAPTURE=str(out / "shots"))
    else:
        env["LAB_SECOND_SHOTS"] = str(out / "shots")
    for name, value in overrides:
        if value:
            env[name] = value
        else:
            env.pop(name, None)
    return env


def check_overrides(overrides):
    """Refuses a setting that would let a run touch the user's things: a window, the project's config
    folders, or one of the runner's protections removed."""
    configs = {(ROOT / "config").resolve(), (RPI3B / "config").resolve()}
    for name, value in overrides:
        if name == "LAB_HIDDEN_WINDOW" and value != "1":
            raise RunError("-e %s=%s: the window stays hidden (LAB_HIDDEN_WINDOW=1)" % (name, value))
        if name in PROTECTED and not value:
            raise RunError("-e %s=: the runner's protection cannot be removed (give another value)" % name)
        if name in ("LAB_DISPLAY_CONFIG_DIR", "LAB_TREE_CONF") and value:
            path = Path(value) if Path(value).is_absolute() else ROOT / value
            folder = path.resolve() if name == "LAB_DISPLAY_CONFIG_DIR" else path.resolve().parent
            if folder in configs:
                raise RunError("-e %s=%s: that is a project's own config folder" % (name, value))


def check_out(out):
    """--out is an absolute folder of the run's own: never a project folder, its parent, the home
    folder or /, and inside a project only under its build/ (make's default, build/captures)."""
    if not out.is_absolute():
        raise RunError("--out must be an absolute path: %s" % out)
    folder = out.resolve()
    for project in (ROOT.resolve(), RPI3B.resolve(), FIRMWARE.resolve()):
        if project.is_relative_to(folder) or (folder.is_relative_to(project) and not folder.is_relative_to(project / "build")):
            raise RunError("--out must be a folder of its own (inside a project only under build/), not %s" % out)
    if folder in (Path.home().resolve(), Path("/").resolve()):
        raise RunError("--out must be a folder of its own, not %s" % out)


def claim(folder):
    """A folder this tool may clear: a new one, an empty one, or one it made before (its marker file).
    A folder that holds anything else is refused, so a mistyped --out never costs anyone a file (the
    user's live copies and their config/ folders among them)."""
    if folder.exists() and not folder.is_dir():
        raise RunError("%s is a file, not a folder" % folder)
    if folder.is_dir() and not (folder / MARKER).exists() and any(folder.iterdir()):
        raise RunError("%s holds files these tools did not make: give a new or an empty folder" % folder)
    folder.mkdir(parents=True, exist_ok=True)
    (folder / MARKER).write_text("made by tools/talk_run.py or tools/talk_preview.py, which clear their own files here\n")


def check_arguments(arguments):
    for word in arguments:
        if word in REFUSED_ARGS or word.startswith(tuple(a + "=" for a in REFUSED_ARGS)):
            raise RunError("%s: the runner owns the link (use --pair, or nothing for --single)" % word)


def summarize_sim(lines):
    """What the dial stand-in sent and received, from its --log lines ("SECONDS > TEXT": sent to the
    primary, "SECONDS < TEXT": received from it). Heartbeats and expander writes are left out."""
    asked, turns, presses, received, value = None, [], [], [], None
    for line in lines:
        parts = line.split(" ", 2)
        if len(parts) < 3 or parts[1] not in ("<", ">"):
            continue
        try:
            when = float(parts[0])
        except ValueError:
            continue
        way, text = parts[1], parts[2].strip()
        words = text.split()
        if way == "<":
            received.append(text)
            if text == "?" and asked is None:
                asked = when
        elif words[:1] == ["@DET"] and len(words) >= 4:
            turns.append(when)
            value = words[3]
        elif words[:1] == ["@BTN"] and len(words) >= 4:
            presses.append((when, words[2], words[3] == "1"))
    return {"asked": asked, "turns": turns, "value": value, "presses": presses, "received": received}


def sim_report(summary):
    """summarize_sim's result as lines for run.log."""
    lines = []
    asked = summary["asked"]
    if asked is None:
        lines.append("sim: the primary never asked for the board (no \"?\" received): nothing it sent was read")
    else:
        lines.append("sim: the primary opened the port and asked for the board (\"?\") at %.2f s" % asked)
    turns = summary["turns"]
    if turns:
        late = all(asked is not None and t >= asked for t in turns)
        lines.append("sim: %d turn%s of the dial sent at %.2f to %.2f s, the dial's number then %s%s"
                     % (len(turns), "" if len(turns) == 1 else "s", turns[0], turns[-1], summary["value"],
                        ", all after the primary asked" if late else ", SOME BEFORE THE PRIMARY ASKED (lost)"))
    for when, name, down in summary["presses"]:
        lines.append("sim: %s %s at %.2f s%s" % (name, "pressed" if down else "released", when,
                                                  "" if asked is not None and when >= asked else " (BEFORE THE PRIMARY ASKED)"))
    if summary["received"]:
        lines.append("sim: lines from the primary: " + ", ".join(summary["received"][:12])
                     + (" ..." if len(summary["received"]) > 12 else ""))
    return lines


def log_health(text):
    """What the after-wave soak looks for in a program's log (LANES.md 5): slow frames (the primary's
    "Slow frame: N ms since the previous frame", the second display's "SLOW FRAME <view>: cpu N ms")
    and link errors (a STATE too large to send: "STATE does not fit", which the GUI shows as LINK
    ERROR). Returns (slow frames, worst ms, link errors)."""
    slow = [float(m.group(1)) for m in re.finditer(r"^(?:Slow frame: |SLOW FRAME \S+: cpu )([0-9.]+) ms", text, re.M)]
    errors = len(re.findall(r"LINK ERROR|STATE does not fit", text))
    return len(slow), max(slow) if slow else 0.0, errors


SLOW_LINE = re.compile(r"^(?:Slow frame: |SLOW FRAME \S+: cpu )([0-9.]+) ms")
SAVED_LINE = re.compile(r"^(?:Talk script: saved |Talk: captured |Second shot: )")


def slow_after_shots(text):
    """How many of a log's slow frames came right after a saved picture, and the worst of the others.

    A picture reads the canvas back and writes a PNG (117-184 ms on this Mac), so the frame that pays for
    it is slow because of the test. The second display saves and logs its shot in the frame it measures;
    the primary logs the shot's frame one frame later. So the first slow-frame line after a "Talk script:
    saved", "Talk: captured" or "Second shot:" line counts as the shot's (when the primary's own frame
    before it was slow too, the count is still right but the two are swapped). Returns (count, worst ms)."""
    after, worst, pending = 0, 0.0, False
    for line in text.splitlines():
        if SAVED_LINE.match(line):
            pending = True
            continue
        slow = SLOW_LINE.match(line)
        if not slow:
            continue
        if pending:
            after += 1
            pending = False
        else:
            worst = max(worst, float(slow.group(1)))
    return after, worst


def slow_logging(role, env):
    """What a program of the run logs as a slow frame ("over 100 ms"), or None when it logs none: the
    primary with LAB_SLOW_FRAME_MS above 0 (main.c slowlog_frame), the second display with
    LAB_FRAME_TIMING on (secondary_main.c timing_frame: render-thread CPU over 15 ms)."""
    if role == "primary":
        try:
            limit = float(env.get("LAB_SLOW_FRAME_MS") or 0)
        except ValueError:
            limit = 0
        return "over %g ms" % limit if limit > 0 else None
    timing = env.get("LAB_FRAME_TIMING") or ""
    return "over 15 ms of CPU" if timing not in ("", "0") else None


def unlogged(role):
    """The note for a program that logged no slow frame at all."""
    return "LAB_SLOW_FRAME_MS unset" if role == "primary" else "LAB_FRAME_TIMING unset"


def troubled(text, logged=True):
    """A log the run's summary should show: a link error, or a slow frame that no saved picture explains."""
    slow, _, errors = log_health(text)
    return bool(errors or (logged and slow > slow_after_shots(text)[0]))


def health_note(name, text, logged="", why=""):
    """One program's line of run.log's health line. logged: what that program logs as a slow frame ("over
    100 ms"), None when it logs none (why: the variable that is unset), "" for any slow frame of the log."""
    slow, worst, errors = log_health(text)
    link = "no link error" if not errors else "%d link error%s" % (errors, "" if errors == 1 else "s")
    if logged is None:
        return "%s: slow frames not logged (%s), %s" % (name, why or "not measured", link)
    limit = " " + logged if logged else ""
    if not slow:
        return "%s: no slow frame%s, %s" % (name, limit, link)
    shots, others = slow_after_shots(text)
    how = "worst %.1f ms" % worst
    if shots == slow:
        how += "; %s right after a saved picture" % ("it came" if slow == 1 else "all came")
    elif shots:
        how += "; %d right after a saved picture, the others' worst %.1f ms" % (shots, others)
    return "%s: %d slow frame%s%s (%s), %s" % (name, slow, "" if slow == 1 else "s", limit, how, link)


def free_port(seed):
    """A loopback TCP port of this runner's range that nothing holds now (the master binds once and
    never retries, link_net.c), starting at the one the seed picks."""
    first, count = PORTS
    for k in range(count):
        port = first + (seed + k) % count
        probe = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            probe.bind(("127.0.0.1", port))
            return port
        except OSError:
            continue
        finally:
            probe.close()
    raise RunError("no free loopback port in %d..%d" % (first, first + count - 1))


# ---- one run ---------------------------------------------------------------------------------

class Record:
    """run.log: this tool's own lines, with the seconds since the run began; also printed when loud."""

    def __init__(self, path, loud):
        self.began = time.monotonic()
        self.file = open(path, "w")
        self.loud = loud
        self.lock = threading.Lock()

    def __call__(self, text, loud=None):
        with self.lock:
            self.file.write("%7.2f  %s\n" % (time.monotonic() - self.began, text))
            self.file.flush()
        if self.loud if loud is None else loud:
            print("talk_run: " + text, flush=True)

    def close(self):
        self.file.close()


def start(argv, cwd, env, log_path, stdin=subprocess.DEVNULL):
    """A program of the run in a process group of its own, so that whatever it starts in turn (the
    bot's search worker) stops with it; its output to log_path."""
    with open(log_path, "w") as log:
        return subprocess.Popen([str(a) for a in argv], cwd=str(cwd), env=env, stdin=stdin, stdout=log,
                                stderr=subprocess.STDOUT, start_new_session=True)


def group_alive(pid):
    try:
        os.killpg(pid, 0)
        return True
    except (ProcessLookupError, PermissionError):
        return False


def stop(process):
    """Ends a program this run started and everything in its process group: SIGTERM, then SIGKILL
    after STOP_GRACE seconds. By process id only, never by name. True when nothing of it is left."""
    if process is None:
        return True
    for sig in (signal.SIGTERM, signal.SIGKILL):
        try:
            os.killpg(process.pid, sig)
        except (ProcessLookupError, PermissionError):
            pass
        until = time.monotonic() + STOP_GRACE
        while time.monotonic() < until:
            if process.poll() is not None and not group_alive(process.pid):
                return True
            time.sleep(0.05)
    process.poll()
    return not group_alive(process.pid)


def exit_status(code):
    """A program's status as a shell shows it (128 + the signal that ended it)."""
    return 128 - code if code is not None and code < 0 else code


def clear(out):
    """What an earlier run of this tool left in out (only its own names)."""
    for name in ("shots", "state", "live", "config"):
        if (out / name).is_dir() and not (out / name).is_symlink():
            shutil.rmtree(out / name)
    for name in ("run.log", "primary.log", "secondary.log", "board.log", "sim.log", "sim_out.log", "primary.stats",
                 "secondary.stats", "primary_link.conf", "secondary_link.conf", "sim.path", "board.link"):
        path = out / name
        if path.is_file() or path.is_symlink():
            path.unlink()


class BoardPlayer(threading.Thread):
    """Plays a .board file to the chessboard stand-in while the primary runs."""

    def __init__(self, steps, board, log_path, deadline, record):
        super().__init__(daemon=True)
        self.steps, self.board, self.log_path, self.deadline, self.record = steps, board, log_path, deadline, record
        self.stopping = threading.Event()
        self.failed = None          # why the board file failed, or None
        self.finished = False
        self.at = "its first step"  # the step it is playing, for a run that ends before the file does

    def run(self):
        group, cursor = "", 0
        for number, step in enumerate(self.steps, 1):
            if self.stopping.is_set():
                return
            self.at = "step %d of %d (%s %s)" % (number, len(self.steps), step[0],
                                                 step[1].pattern if step[0] == "expect" else step[1])
            if step[0] == "wait":
                self.stopping.wait(max(0.0, min(step[1], self.deadline - time.monotonic())))
            elif step[0] == "send":
                text = step[1].replace("\\1", group)
                try:
                    self.board.stdin.write((text + "\n").encode())
                    self.board.stdin.flush()
                except (BrokenPipeError, OSError):
                    self.failed = "the stand-in is gone; could not send %r" % text
                    return
                self.record("board < %s" % text, loud=False)
            else:
                pattern, limit = step[1], step[2]
                until = min(self.deadline, time.monotonic() + limit)
                while True:
                    text = self.log_path.read_text(errors="replace") if self.log_path.exists() else ""
                    found = pattern.search(text, cursor)
                    if found:
                        cursor = found.end()
                        group = found.group(1) if pattern.groups else found.group(0)
                        self.record("board: found %r: %s" % (pattern.pattern, found.group(0).strip()), loud=False)
                        break
                    if time.monotonic() > until or self.stopping.is_set():
                        self.failed = "no %r in the primary's log within %g s" % (pattern.pattern, limit)
                        return
                    self.stopping.wait(0.1)
        self.finished = True


def wait_for_file(path, seconds, process):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if path.exists() and (path.is_symlink() or path.stat().st_size > 0):
            return True
        if process.poll() is not None:
            return False
        time.sleep(0.05)
    return False


def tmp_entries():
    return set(Path("/tmp").glob("ece453-*"))


def run(out, script=None, script_file=None, pair=False, board=None, sim=None, seconds=None, arguments=None,
        overrides=(), loud=True, name=None):
    """One run. out: an absolute Path. script: steps as text; script_file: a .talk file (its "#!"
    lines are read here and added to the rest). Returns (status, seconds taken, pictures)."""
    directives = {"pair": False, "board": None, "sim": None, "seconds": None, "args": [], "env": []}
    if script and script_file:
        raise RunError("give --file or --script, not both")
    if script_file:
        script_file = Path(script_file).resolve()
        if not script_file.is_file():
            raise RunError("no script file %s" % script_file)
        directives = read_directives(script_file.read_text(), script_file.name)
    base_folder = script_file.parent if script_file else Path.cwd()
    pair = pair or directives["pair"]
    board = board or directives["board"]
    sim = sim or directives["sim"]
    if board and sim:
        raise RunError("--board and --sim are two stand-ins for one serial port: give one")
    limit = seconds or directives["seconds"] or DEFAULT_SECONDS
    arguments = (list(arguments) if arguments else list(TALK_ARGS)) + directives["args"]
    settings = directives["env"] + list(overrides)
    check_arguments(arguments)
    check_overrides(settings)
    board_steps = None
    if board:
        board_path = Path(board) if Path(board).is_absolute() else base_folder / board
        if not board_path.is_file():
            raise RunError("no board file %s" % board_path)
        board_steps = read_board(board_path.read_text(), board_path.name)
    if sim and sim.strip().startswith("@"):
        sim_file = Path(sim.strip()[1:])
        sim = "@" + str(sim_file if sim_file.is_absolute() else base_folder / sim_file)
    needed = [PRIMARY] + ([SECONDARY] if pair else []) + ([PTY_BOARD] if board else [])
    for program in needed:
        if not os.access(str(program), os.X_OK):
            raise RunError("%s is not built (make all; make -C ../demo_phase2_RPI3B all; make -C ../control_board_fw pty-board)"
                           % program)
    check_out(out)

    claim(out)
    clear(out)
    for sub in ("config/primary", "config/secondary", "live", "state", "shots"):
        (out / sub).mkdir(parents=True, exist_ok=True)
    record = Record(out / "run.log", loud)
    title = name or (script_file.stem if script_file else "run")
    record("%s: %s" % (title, " ".join(shlex.quote(a) for a in sys.argv)), loud=False)
    load = os.getloadavg()
    record("load average %.1f %.1f %.1f; time limit %g s" % (load[0], load[1], load[2], limit), loud=False)

    primary_env = environment(os.environ, out, "primary", settings)
    if script_file:
        primary_env["LAB_TALK_SCRIPT"] = "@" + str(script_file)
    elif script:
        primary_env["LAB_TALK_SCRIPT"] = script
    started = time.monotonic()
    deadline = started + limit
    before_tmp = tmp_entries()
    processes = []              # (label, Popen), in the order they started
    player = None
    status = None
    second = None
    second_env = {}
    second_captures = False     # with LAB_CAPTURE_AFTER the second display saves one picture and ends
    try:
        if board:
            chessboard = start([PTY_BOARD, "--link", out / "board.link", "--chessboard"], out, bare(os.environ), out / "board.log",
                               stdin=subprocess.PIPE)
            processes.append(("board", chessboard))
            if not wait_for_file(out / "board.link", 5.0, chessboard):
                raise RunError("the chessboard stand-in did not make %s (board.log)" % (out / "board.link"))
            primary_env["LAB_BOARD_PORT"] = str(out / "board.link")
            record("chessboard stand-in: pty_board pid %d on %s" % (chessboard.pid, out / "board.link"), loud=False)
        if sim:
            steps = sim_script(sim)
            if not steps.startswith("@"):                  # it ends itself even if this runner is killed
                steps += "; wait %g; quit" % (limit + BACKSTOP)
            stand_in = start([sys.executable, "-I", BOARD_SIM, "--path-file", out / "sim.path", "--log", out / "sim.log",
                              "--script", steps], out, bare(os.environ), out / "sim_out.log")
            processes.append(("sim", stand_in))
            if not wait_for_file(out / "sim.path", 5.0, stand_in):
                raise RunError("the input board stand-in did not start (sim_out.log)")
            primary_env["LAB_BOARD_PORT"] = (out / "sim.path").read_text().strip()
            record("input board stand-in: board_sim pid %d on %s, steps: %s" % (stand_in.pid, primary_env["LAB_BOARD_PORT"], steps),
                   loud=False)
        if pair:
            port = free_port(os.getpid())
            (out / "primary_link.conf").write_text("# talk_run.py: this run's primary, loopback only, no beacons\n"
                                                   "bind = 127.0.0.1\nallow = 127.0.0.0/8\ndiscovery = no\nport = %d\n" % port)
            (out / "secondary_link.conf").write_text("# talk_run.py: this run's second display, loopback only, no beacons\n"
                                                     "master = 127.0.0.1\ndiscovery = no\nport = %d\n" % port)
            second_argv = [SECONDARY, "--link-config", out / "secondary_link.conf"]
            second_env = environment(os.environ, out, "secondary", settings)
            if second_env.get("LAB_CAPTURE_AFTER"):
                second_argv += ["--capture", out / "shots" / "secondary.png"]
                second_captures = True
            else:                                          # it ends itself even if this runner is killed
                second_argv += ["--seconds", "%g" % (limit + BACKSTOP)]
            second = start(second_argv, out, second_env, out / "secondary.log")
            processes.append(("secondary", second))
            record("second display: %s %s, pid %d; master 127.0.0.1:%d, no discovery" % (
                SECONDARY.relative_to(ROOT.parent), " ".join(str(a) for a in second_argv[1:]), second.pid, port), loud=False)
            arguments = ["--link-config", str(out / "primary_link.conf")] + arguments
        else:
            arguments = ["--single"] + arguments
        primary = start([PRIMARY] + arguments, out, primary_env, out / "primary.log")
        processes.append(("primary", primary))
        record("primary: build/phase2_primary %s, pid %d" % (" ".join(arguments), primary.pid), loud=False)
        settings_given = sorted("%s=%s" % (k, v) for k, v in primary_env.items() if k.startswith(("LAB_", "CRT_")))
        removed = sorted(k for k in os.environ if k.startswith(("LAB_", "CRT_")) and k not in primary_env)
        record("primary's settings: " + " ".join(settings_given), loud=False)
        if removed:
            record("left out of every program: " + " ".join(removed), loud=False)
        if board_steps is not None:
            player = BoardPlayer(board_steps, chessboard, out / "primary.log", deadline, record)
            player.start()

        second_gone = None
        while True:
            if primary.poll() is not None:
                status = exit_status(primary.returncode)
                break
            if time.monotonic() >= deadline:
                status = STATUS_TIMEOUT
                record("the time limit of %g s was reached: every program is stopped" % limit)
                break
            if player and player.failed:
                status = STATUS_BOARD
                record("the board file failed: %s" % player.failed)
                break
            if second and second_gone is None and second.poll() is not None:
                second_gone = exit_status(second.returncode)
                if second_captures and second_gone == 0:
                    record("the second display saved its picture and ended (LAB_CAPTURE_AFTER)", loud=False)
                else:
                    record("the second display ended by itself (status %s) while the primary ran" % second_gone)
            time.sleep(0.05)
        if status == 0 and second_gone is not None and not (second_captures and second_gone == 0):
            status = STATUS_SECOND
        if player and status == 0 and not player.finished:
            status = STATUS_BOARD
            record("the board file failed: %s" % (player.failed or "the primary ended at its %s" % player.at))
    except RunError as problem:
        status = STATUS_USAGE
        record(str(problem))
    except KeyboardInterrupt:
        status = 130
        record("interrupted: every program is stopped")
    finally:
        # nothing may cut the clean-up short: a second Ctrl-C or SIGTERM waits until it is done
        signals = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP)
        kept_handlers = [signal.signal(sig, signal.SIG_IGN) for sig in signals]
        if player:
            player.stopping.set()
        for label, process in reversed(processes):        # the primary first
            ended = process.poll() is not None
            gone = stop(process)
            how = "ended by itself" if ended else "stopped"
            record("%s pid %d %s, status %s%s" % (label, process.pid, how, exit_status(process.returncode),
                                                   "" if gone else ", STILL RUNNING"), loud=not gone)
            if not gone and status in (None, 0):
                status = STATUS_USAGE
        if second:                                        # every second display leaves its cache folder behind
            cache = Path("/tmp/ece453-secondary-%d" % second.pid)
            if cache.is_dir() and not cache.is_symlink():
                shutil.rmtree(cache, ignore_errors=True)
                record("removed %s" % cache, loud=False)
        if (out / "sim.log").exists():
            for line in sim_report(summarize_sim((out / "sim.log").read_text(errors="replace").splitlines())):
                record(line)
        new_tmp = sorted(str(p) for p in tmp_entries() - before_tmp)
        if new_tmp:
            record("/tmp gained during the run (not this run's; left alone): " + " ".join(new_tmp), loud=False)
        for sig, handler in zip(signals, kept_handlers):
            signal.signal(sig, handler)

    taken = time.monotonic() - started
    pictures = sorted(p.name for p in (out / "shots").glob("*.png"))
    log = (out / "primary.log").read_text(errors="replace") if (out / "primary.log").exists() else ""
    for line in log.splitlines():
        if line.startswith("TALK SCRIPT FAIL"):
            record("primary: " + line)
    logs = [("primary", log, slow_logging("primary", primary_env))]
    if (out / "secondary.log").exists():
        logs.append(("secondary", (out / "secondary.log").read_text(errors="replace"), slow_logging("secondary", second_env)))
    record("; ".join(health_note(role, text, logged, unlogged(role)) for role, text, logged in logs),
           loud=any(troubled(text, logged is not None) for _, text, logged in logs))
    if status != 0:
        tail = [line for line in log.splitlines() if line.strip()][-6:]
        record("the primary's log ends:" + "".join("\n    " + line for line in tail), loud=loud)
    record("%s: status %s after %.1f s; %d picture%s in %s%s" % (title, status, taken, len(pictures),
                                                                 "" if len(pictures) == 1 else "s", out / "shots",
                                                                 (": " + " ".join(pictures[:8]) + (" ..." if len(pictures) > 8 else ""))
                                                                 if pictures else ""))
    record.close()
    return status, taken, pictures


def run_all(folder, out, pair=False, seconds=None, overrides=()):
    """Every *.talk in folder, each in out/<its name>; a table; 0 when every run passed, else 1."""
    files = sorted(Path(folder).glob("*.talk"))
    if not files:
        raise RunError("no .talk files in %s" % folder)
    load = os.getloadavg()
    print("talk_run --all: %d scripted runs from %s (load average %.1f %.1f %.1f)" % (len(files), folder, *load), flush=True)
    rows = []
    for path in files:
        ran = True
        try:
            status, taken, pictures = run(out / path.stem, script_file=path, pair=pair, seconds=seconds, overrides=overrides,
                                          loud=False, name=path.stem)
        except RunError as problem:
            print("talk_run: %s: %s" % (path.name, problem), flush=True)
            status, taken, pictures, ran = STATUS_USAGE, 0.0, [], False
        rows.append((path.stem, status, taken, len(pictures)))
        if status == 130:
            print("talk_run --all: interrupted", flush=True)
            return 130
        print("  %-28s %s  status %-3s %6.1f s  %3d pictures  %s" % (path.stem, "pass" if status == 0 else "FAIL", status, taken,
                                                                     len(pictures), out / path.stem / "run.log" if ran else "(not run)"),
              flush=True)
    failed = [r for r in rows if r[1] != 0]
    load = os.getloadavg()
    print("talk_run --all: %d runs, %d passed, %d failed, %.0f s in all (load average %.1f %.1f %.1f)"
          % (len(rows), len(rows) - len(failed), len(failed), sum(r[2] for r in rows), *load), flush=True)
    return 1 if failed else 0


def interrupted(signum, frame):
    """SIGTERM or SIGHUP (a make or a session that is stopped): the same clean stop as Ctrl-C."""
    raise KeyboardInterrupt


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGHUP, interrupted)
    program_args = None
    if "--" in argv:
        cut = argv.index("--")
        argv, program_args = argv[:cut], argv[cut + 1:]
    parser = argparse.ArgumentParser(prog="talk_run.py", description=__doc__.split("\n")[0])
    parser.add_argument("--out", required=True, help="an absolute folder for everything the run writes")
    parser.add_argument("--file", help="a .talk file: the script and its #! lines")
    parser.add_argument("--script", help="the script's steps (';' between them)")
    parser.add_argument("--all", metavar="FOLDER", help="every .talk file in FOLDER, each in OUT/<name>")
    parser.add_argument("--pair", action="store_true", help="also the second display, on a loopback port")
    parser.add_argument("--board", help="the chessboard stand-in, played by this .board file")
    parser.add_argument("--sim", help="the input board stand-in tools/board_sim.py with these steps")
    parser.add_argument("--seconds", type=float, help="the time limit (default: the file's #! seconds, else 120)")
    parser.add_argument("-e", dest="env", action="append", default=[], metavar="NAME=VALUE",
                        help="a variable for every program (NAME= removes one the runner sets)")
    options = parser.parse_args(argv)
    try:
        overrides = [split_setting(item) for item in options.env]
        if options.seconds is not None and not 0 < options.seconds < 86400:
            raise RunError("--seconds must be above 0")
        out = Path(options.out)
        if not out.is_absolute():
            raise RunError("--out must be an absolute path: %s" % options.out)
        if options.all:
            if options.file or options.script or options.board or options.sim or program_args:
                raise RunError("--all takes no --file, --script, --board, --sim or program arguments")
            return run_all(Path(options.all).resolve(), out, options.pair, options.seconds, overrides)
        status, _, _ = run(out, options.script, options.file, options.pair, options.board, options.sim, options.seconds,
                           program_args, overrides)
        return status
    except RunError as problem:
        print("talk_run: %s" % problem, file=sys.stderr, flush=True)
        return STATUS_USAGE
    except KeyboardInterrupt:
        print("talk_run: interrupted", file=sys.stderr, flush=True)
        return 130


if __name__ == "__main__":
    sys.exit(main())
