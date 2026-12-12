#!/usr/bin/env python3
"""talk_restart_check.py - make check_talk_restart: the talk comes back after a crash (lane loop-d; spine.md
2.10 and its test T5, LANES.md loop-d's checks).

On the Pis the launcher starts the program again two seconds after a crash, a kill or the watchdog, so the
talk must come back on the slide it was on, its talk timer counted on through the restart, from the state
file it keeps in LAB_TALK_STATE_DIR (talk.state). Eight runs of this project's phase2_primary --talk, one after
the other, each hidden, --single, bounded, with CONTRACT.md 10.3's environment, every folder inside --out:

  crash     a script goes to bot_tt and starts the talk timer; once the state file says so, 3 s more, then
            the process is killed by its pid (SIGKILL: no clean exit, as a crash)
  restart   the same folder, no --talk-fresh: the talk is on bot_tt with the timer at 3 s or more, the log
            names the restart, the loading card's picture is saved (LAB_TALK_LOADING_SHOT)
  fast      the same again with --talk-fast: on bot_tt, and the log has none of the warm-up's steps
  loop      a third start within seconds, the slide never changed in between (restart and fast came back
            quickly): a slide that keeps bringing the talk down is stepped past, the talk is on bot_deepening
  fresh     --talk-fresh with that state file: the title, and the file then says title
  quit      Ctrl+Q, then Enter (the presenter's quit): the state file is gone
  stopped   talk.warming left by a start that stopped inside its warm-up: this start leaves the warm-up
            out and removes the file
  nofolder  no LAB_TALK_STATE_DIR: nothing named talk.state is written anywhere in --out or /tmp
One line a run, then the summary; status 0 when every run passed. The pictures and logs stay in --out.
Processes are stopped by their pid only. Standard library only.
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import time

FONT = "visual_lab/assets/fonts/LiberationSans-Regular.ttf"   # the Pis' body font
LIMIT = 90                                                      # seconds a run may take on a loaded Mac


def environment(out, name, state=True, extra=None):
    """CONTRACT.md 10.3's environment for one run, every folder under out/name."""
    folder = os.path.join(out, name)
    env = dict(os.environ)
    env.update(LAB_HIDDEN_WINDOW="1", LAB_DISPLAY_CONFIG_DIR=os.path.join(folder, "cfg"), LAB_STATS_FILE="off",
               LAB_BOARD_PORT="none", LAB_TALK_CAPTURE=os.path.join(folder, "shots"),
               LAB_TREE_CONF=os.path.join(folder, "cfg", "tree.conf"), LAB_LIVE_DIR=os.path.join(folder, "live"),
               LAB_FONT_BODY=FONT)
    env.pop("LAB_TALK_STATE_DIR", None)
    if state:
        env["LAB_TALK_STATE_DIR"] = os.path.join(out, "state")
    env.update(extra or {})
    return env


def start(primary, out, name, script, args, state=True, extra=None):
    folder = os.path.join(out, name)
    os.makedirs(folder, exist_ok=True)
    env = environment(out, name, state, dict(extra or {}, LAB_TALK_SCRIPT=script))
    log = open(os.path.join(folder, "primary.log"), "w")
    process = subprocess.Popen([primary, "--talk", "--single"] + args, env=env, stdout=log, stderr=subprocess.STDOUT)
    return process, log


def finish(process, log, seconds=LIMIT):
    """The run's status; a run past its limit is killed by its pid (status None)."""
    try:
        status = process.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        status = None
    log.close()
    return status


def run(primary, out, name, script, args, state=True, extra=None):
    process, log = start(primary, out, name, script, args, state, extra)
    status = finish(process, log)
    with open(os.path.join(out, name, "primary.log"), errors="replace") as f:
        return status, f.read()


def state_line(text):
    """The script's last log line: key=value words."""
    lines = [line for line in text.splitlines() if line.startswith("TALK STATE ")]
    return dict(word.split("=", 1) for word in lines[-1].split()[2:] if "=" in word) if lines else {}


def read(path):
    try:
        with open(path) as f:
            return f.read()
    except OSError:
        return ""


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--primary", default="build/phase2_primary")
    parser.add_argument("--out", required=True, help="an absolute folder for the runs' logs, pictures and state")
    a = parser.parse_args()
    primary, out = os.path.abspath(a.primary), os.path.abspath(a.out)
    if os.path.isdir(out):
        shutil.rmtree(out)
    os.makedirs(out)
    state_file = os.path.join(out, "state", "talk.state")
    results = []

    def check(name, ok, words):
        results.append(ok)
        print("%-9s %s  %s" % (name, "pass" if ok else "FAIL", words), flush=True)

    # crash: bot_tt, the timer started, killed 3 s after the state file says so
    process, log = start(primary, out, "crash", "slide bot_tt; timer start; wait 60", ["--talk-fresh"])
    began, said = time.time(), None
    while process.poll() is None and time.time() - began < LIMIT:
        text = read(state_file)
        if said is None and "slide bot_tt" in text and "running 1" in text:
            said = time.time()
        if said is not None and time.time() - said >= 3:
            break
        time.sleep(0.05)
    alive = process.poll() is None
    if alive:
        os.kill(process.pid, signal.SIGKILL)
    finish(process, log, 10)
    check("crash", alive and said is not None, "state file written at the timer's start; killed by pid %d" % process.pid)

    # restart: the same slide, the timer counted on
    shot = os.path.join(out, "restart", "loading_resume.png")
    status, text = run(primary, out, "restart", "expect slide=bot_tt; log; quit", [],
                       extra={"LAB_TALK_LOADING_SHOT": shot})
    timer = int(state_line(text).get("timer", "-1"))
    check("restart", status == 0 and timer >= 3 and "Talk: restored to slide" in text and os.path.isfile(shot),
          "status %s, slide %s, talk timer %d s, loading card %s" % (status, state_line(text).get("slide"), timer,
                                                                    "saved" if os.path.isfile(shot) else "missing"))

    # fast: the same slide without the warm-up
    status, text = run(primary, out, "fast", "expect slide=bot_tt; log; quit", ["--talk-fast"])
    warmed = re.findall(r"start-up: WARM-UP", text)
    check("fast", status == 0 and not warmed and "Talk: restored to slide" in text,
          "status %s, %d warm-up steps in the log" % (status, len(warmed)))

    # loop: the third quick return in a row to bot_tt (restart and fast came back within seconds): the next slide
    status, text = run(primary, out, "loop", "expect slide=bot_deepening; log; quit", [])
    check("loop", status == 0 and "brought the talk down 3 times in a row" in text,
          "status %s, slide %s after three quick returns to bot_tt" % (status, state_line(text).get("slide")))

    # fresh: the title, whatever the file said
    status, text = run(primary, out, "fresh", "expect slide=title; frames 3; quit", ["--talk-fresh"])
    check("fresh", status == 0 and "slide title" in read(state_file), "status %s, the file now says %s" % (
        status, (re.search(r"slide (\S+)", read(state_file)) or [None, "nothing"])[1]))

    # quit: Ctrl+Q, Enter removes the file
    status, text = run(primary, out, "quit", "slide rfid_smith; frames 3; key CTRL+Q; frames 2; key ENTER; frames 30",
                       ["--talk-fresh"])
    check("quit", status == 0 and "quit by the presenter" in text and not os.path.exists(state_file),
          "status %s, talk.state %s" % (status, "still there" if os.path.exists(state_file) else "gone"))

    # stopped: a start that finds talk.warming (the last one stopped inside the warm-up) leaves the warm-up out
    marker = os.path.join(out, "state", "talk.warming")
    os.makedirs(os.path.dirname(marker), exist_ok=True)
    open(marker, "w").close()
    status, text = run(primary, out, "stopped", "expect slide=title; frames 3; quit", ["--talk-fresh"])
    warmed = re.findall(r"start-up: WARM-UP", text)
    check("stopped", status == 0 and not warmed and "stopped during its warm-up" in text and not os.path.exists(marker),
          "status %s, %d warm-up steps in the log, talk.warming %s" % (status, len(warmed),
                                                                       "still there" if os.path.exists(marker) else "gone"))

    # nofolder: no LAB_TALK_STATE_DIR, nothing written (the earlier runs' folder is emptied first)
    shutil.rmtree(os.path.join(out, "state"), ignore_errors=True)
    tmp_before = set(os.listdir("/tmp"))
    status, text = run(primary, out, "nofolder", "slide bot_tt; timer start; frames 5; quit", [], state=False)
    written = [os.path.join(d, f) for d, _, files in os.walk(out) for f in files if f.startswith("talk.state")]
    new_tmp = [n for n in set(os.listdir("/tmp")) - tmp_before if n.startswith("ece453-talk")]
    check("nofolder", status == 0 and not written and not new_tmp,
          "status %s, talk.state files: %s" % (status, ", ".join(written + new_tmp) or "none"))

    passed = sum(results)
    print("talk_restart_check: %d of %d runs passed; logs and pictures in %s" % (passed, len(results), out))
    return 0 if passed == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
