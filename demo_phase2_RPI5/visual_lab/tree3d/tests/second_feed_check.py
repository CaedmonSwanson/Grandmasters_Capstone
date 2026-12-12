#!/usr/bin/env python3
"""second_feed_check.py - make check_second_talk: the real second display program in talk mode, fed by
the test master, its pictures and its log checked (lane second-main; second.md section 4, test 5).

Five runs at the same time, each on a free port of this machine's loopback: build/second_feed with the
takeover, held, paused and nogame scripts, and refusing the display, each feeding the Pi 3B+ project's
phase2_secondary (OpenGL 2.1, as that Pi draws) in a hidden window with LAB_SECOND_SHOTS (a picture 0.5 s
and 3.5 s after every change of what it shows) and, where the master stops, one capture of the canvas
afterwards (the offline notice). Then:

  - the pictures are exactly the expected ones, in order: second_NNN_<slide>_<view>_tS.png;
  - each shows what its name says, at pixels whose colours the views promise: the visitor's game in talk
    mode (the status band and the how-to-play steps), GAME RESUMED with the clock's line (the card's gold
    frame, 116 px tall) only where the game came back after a take-over with the clock running again,
    never while the clock is still held, and gone after its three seconds; the test card (its corner
    marks, the header's rule, the RUNNING chip); the old view of the live input board; YOUR GAME IS PAUSED
    on its panel over every window slide's old view while the visitor's clock is held, and never without a
    game; the offline band;
    the talk with no game at all: the no-game card, online and offline; the link screen of a display the
    master refuses because it is not on the Ethernet cable;
  - the display tells the master what it shows within 250 ms of each change (its STATUS, read in the
    feed's log), and its own log names each GAME RESUMED, with the clock's words, or the refusal.
Processes are stopped by their pid only; each run's /tmp/ece453-secondary-<pid> folder is removed.
Pictures and logs stay in --out. Standard library only; the PNG reader handles what raylib writes.
"""
import argparse
import os
import re
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time
import zlib

FONT = "visual_lab/assets/fonts/LiberationSans-Regular.ttf"   # inside the Pi 3B+ project, as on the Pis
TIMES = "0.5,3.5"                                              # the card is up at 0.5 s and gone at 3.5 s
REPORT_MS = 250                                                # a view's STATUS after its change, at most

# Colours the views promise (secondary_player.c; comp_testcard.c and the kit; secondary_sensor.c; the
# link screen of secondary_main.c).
BAND, OFFLINE_BAND, GOLD, LINE = (5, 18, 13), (37, 23, 9), (255, 209, 115), (36, 73, 53)
MUTED, RULE, CHIP_RUNNING, BLACK, EDGE = (104, 148, 127), (36, 73, 53), (19, 46, 34), (0, 0, 0), (31, 67, 47)
KIT_BG, LINK_FRAME, PANEL = (4, 13, 11), (94, 152, 112), (4, 15, 10)


def player(card):
    """The visitor's game in talk mode; card: False, or True (GAME RESUMED with the clock's line)."""
    checks = [((5, 5), BAND, "the status band"), ((704, 50), LINE, "the rule before the how-to-play steps (talk mode)")]
    if card:   # the card is 440 x 116 at (156, 354) over the board: its gold frame
        checks += [((156, 362), GOLD, "GAME RESUMED's frame, left edge (its clock line makes it 116 px tall)"),
                   ((156, 462), GOLD, "GAME RESUMED's frame, low on its left edge"), ((300, 354), GOLD, "GAME RESUMED's top edge")]
    else:
        checks += [((156, 400), "not", GOLD, "no GAME RESUMED card")]
    return checks


GAME, RESUMED = player(False), player(True)
TESTCARD = [((8, 1), MUTED, "the test card's corner mark"), ((500, 86), RULE, "the house header's rule"),
            ((900, 140), CHIP_RUNNING, "the RUNNING chip")]
INPUT = [((5, 5), BLACK, "the live input board view's background"), ((900, 86), EDGE, "its header's rule")]
# A take-over that holds the visitor's clock: YOUR GAME IS PAUSED on a kit panel at the top right of the old
# view (secondary_main.c paused_panel: its right edge always at x 1004, y 6 to 40).
PAUSED = [((1003, 23), RULE, "YOUR GAME IS PAUSED's panel, its right edge"), ((998, 37), PANEL, "the panel's fill below the words")]
NOT_PAUSED = [((1003, 23), "not", RULE, "no YOUR GAME IS PAUSED panel without a game")]
INPUT_HELD = INPUT + PAUSED
OFFLINE = [((5, 5), OFFLINE_BAND, "the offline band"), ((5, 99), GOLD, "the offline band's gold rule")]
# The talk with no game: the card in the companions' house style (secondary_main.c no_game_card), its panel
# 210 px tall in the middle (y 295 to 505); offline 264 px (y 268 to 532). No player view (no steps rule).
NO_GAME = [((5, 5), KIT_BG, "the card's background"), ((500, 86), RULE, "the house header's rule"),
           ((704, 50), KIT_BG, "no player view (no steps rule)"), ((112, 300), RULE, "the panel's left edge"),
           ((112, 280), KIT_BG, "above the panel (210 px tall)")]
NO_GAME_OFFLINE = [((5, 5), KIT_BG, "the card's background"), ((112, 280), RULE, "the offline panel's left edge (264 px tall)"),
                   ((112, 520), RULE, "low on the offline panel's left edge")]
REFUSED = [((5, 5), KIT_BG, "the link screen's background"), ((20, 320), LINK_FRAME, "the link screen's panel")]

# feed: the test master's arguments; seconds: the display's own limit (None: it ends with its capture);
# capture: seconds after its first state (None: none); resumed: GAME RESUMED lines in its log; views: the
# STATUS views the feed hears, in order; log: words the display's log must hold.
RUNS = {
    "takeover": dict(feed=["--script", "takeover"], seconds=None, capture=23, resumed=2,
                     views=["player", "page", "player", "timeline", "player"], log=None, pictures=[
        ("second_001_feed_game_player_t0.5.png", GAME), ("second_001_feed_game_player_t3.5.png", GAME),
        ("second_002_feed_testcard_testcard_t0.5.png", TESTCARD), ("second_002_feed_testcard_testcard_t3.5.png", TESTCARD),
        ("second_003_feed_game_player_t0.5.png", RESUMED), ("second_003_feed_game_player_t3.5.png", GAME),
        ("second_004_feed_input_timeline_t0.5.png", INPUT_HELD), ("second_004_feed_input_timeline_t3.5.png", INPUT_HELD),
        ("second_005_feed_after_player_t0.5.png", RESUMED), ("second_005_feed_after_player_t3.5.png", GAME),
        ("second_006_feed_after_offline_t0.5.png", OFFLINE), ("offline.png", OFFLINE)]),
    "held": dict(feed=["--script", "held"], seconds=None, capture=21, resumed=1,
                 views=["player", "timeline", "player"], log=None, pictures=[
        ("second_001_feed_game_player_t0.5.png", GAME), ("second_001_feed_game_player_t3.5.png", GAME),
        ("second_002_feed_input_timeline_t0.5.png", INPUT_HELD), ("second_002_feed_input_timeline_t3.5.png", INPUT_HELD),
        ("second_003_feed_input_player_t0.5.png", GAME),     # back while the clock is still held: no card
        ("second_003_feed_input_player_t3.5.png", GAME),
        ("second_004_feed_after_player_t0.5.png", RESUMED),  # the clock runs again: the card
        ("second_004_feed_after_player_t3.5.png", GAME),
        ("second_005_feed_after_offline_t0.5.png", OFFLINE), ("offline.png", OFFLINE)]),
    # every window slide's old view, 3 s each (so only the t0.5 picture), the visitor's clock held; then no game
    "paused": dict(feed=["--script", "paused"], seconds=None, capture=25, resumed=0, views=["timeline"], log=None, pictures=[
        ("second_001_feed_ctrl_board_timeline_t0.5.png", PAUSED), ("second_002_feed_input_live_timeline_t0.5.png", INPUT_HELD),
        ("second_003_feed_power_board_timeline_t0.5.png", PAUSED), ("second_004_feed_vga_adapter_timeline_t0.5.png", PAUSED),
        ("second_005_feed_ctrl_scan_timeline_t0.5.png", PAUSED), ("second_006_feed_rfid_board_timeline_t0.5.png", PAUSED),
        ("second_007_feed_no_game_timeline_t0.5.png", NOT_PAUSED), ("second_007_feed_no_game_timeline_t3.5.png", NOT_PAUSED),
        ("second_008_feed_no_game_offline_t0.5.png", NO_GAME_OFFLINE), ("offline.png", NO_GAME_OFFLINE)]),
    "nogame": dict(feed=["--script", "nogame"], seconds=None, capture=7, resumed=0, views=["player"], log=None, pictures=[
        ("second_001_feed_nogame_player_t0.5.png", NO_GAME), ("second_001_feed_nogame_player_t3.5.png", NO_GAME),
        ("second_002_feed_nogame_offline_t0.5.png", NO_GAME_OFFLINE), ("offline.png", NO_GAME_OFFLINE)]),
    "refuse": dict(feed=["--refuse", "--seconds", "12"], seconds=5, capture=None, resumed=0, views=[],
                   log="is not on the Ethernet cable", pictures=[("second_001_none_refused_t0.5.png", REFUSED),
                                                                 ("second_001_none_refused_t3.5.png", REFUSED)]),
}


def load_png(path, rows):
    """The first `rows` rows of an 8-bit RGB or RGBA PNG, as bytes per row, the bytes per pixel and the size."""
    data = open(path, "rb").read()
    i, idat, width, height, kind = 8, [], 0, 0, 0
    while i < len(data):
        length, tag = struct.unpack(">I4s", data[i:i + 8])
        chunk = data[i + 8:i + 8 + length]
        i += 12 + length
        if tag == b"IHDR":
            width, height, depth, kind = struct.unpack(">IIBB", chunk[:10])
        elif tag == b"IDAT":
            idat.append(chunk)
    raw = zlib.decompress(b"".join(idat))
    bpp = {2: 3, 6: 4}[kind]
    stride = width * bpp
    out, prev = [], bytearray(stride)
    for y in range(min(rows, height)):
        start = y * (stride + 1)
        kind_of_filter, line = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        if kind_of_filter == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif kind_of_filter == 2:
            line = bytearray((a + b) & 255 for a, b in zip(line, prev))
        elif kind_of_filter == 3:
            for x in range(stride):
                line[x] = (line[x] + (((line[x - bpp] if x >= bpp else 0) + prev[x]) >> 1)) & 255
        elif kind_of_filter == 4:
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b, c = prev[x], prev[x - bpp] if x >= bpp else 0
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        out.append(bytes(line))
        prev = line
    return out, bpp, (width, height)


def free_ports(count):
    """Ports no one listens on, all different: each socket is held until every port is chosen."""
    sockets = []
    for _ in range(count):
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.bind(("127.0.0.1", 0))
        sockets.append(s)
    ports = [s.getsockname()[1] for s in sockets]
    for s in sockets:
        s.close()
    return ports


def clean_env(extra):
    env = {k: v for k, v in os.environ.items() if not k.startswith(("LAB_", "CRT_"))}
    env.update(extra)
    return env


def start_feed(name, args, port):
    """The test master of one run; it is still running (it listens) after a short wait, or None."""
    run = RUNS[name]
    folder = os.path.join(args.out_abs, name)
    feed = subprocess.Popen([os.path.abspath(args.feed), "--port", str(port)] + run["feed"],
                            stdout=open(os.path.join(folder, "feed.log"), "w"), stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL)
    time.sleep(0.3)
    if feed.poll() is not None:   # it could not listen on that port: another try on another
        return None
    return feed


def start_run(name, args, port):
    run = RUNS[name]
    folder = os.path.join(args.out_abs, name)
    shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(os.path.join(folder, "shots"))
    feed = None
    for _ in range(3):
        feed = start_feed(name, args, port)
        if feed:
            break
        port = free_ports(1)[0]
    if not feed:
        return {"name": name, "folder": folder, "feed": None, "secondary": None, "port": port, "deadline": time.time()}
    link = os.path.join(folder, "link.conf")
    with open(link, "w") as f:
        f.write("master = 127.0.0.1\ndiscovery = no\nport = %d\n" % port)
    return {"name": name, "folder": folder, "feed": feed, "secondary": None, "port": port, "link": link}


def start_display(run, args):
    want = RUNS[run["name"]]
    folder = run["folder"]
    env = {"LAB_HIDDEN_WINDOW": "1", "LAB_DISPLAY_CONFIG_DIR": os.path.join(folder, "config"), "LAB_STATS_FILE": "off",
           "LAB_FONT_BODY": FONT, "LAB_SECOND_SHOTS": os.path.join(folder, "shots"), "LAB_SECOND_SHOT_TIMES": TIMES}
    command = [os.path.abspath(args.secondary), "--link-config", run["link"]]
    if want["capture"] is not None:   # it ends once this capture is saved
        env["LAB_CAPTURE_AFTER"] = str(want["capture"])
        command += ["--capture", os.path.join(folder, "shots", "offline.png")]
    if want["seconds"] is not None:
        command += ["--seconds", str(want["seconds"])]
    run["secondary"] = subprocess.Popen(command, cwd=os.path.dirname(os.path.dirname(os.path.abspath(args.secondary))),
                                        env=clean_env(env), stdout=open(os.path.join(folder, "secondary.log"), "w"),
                                        stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
    run["deadline"] = time.time() + (want["capture"] or 0) + (want["seconds"] or 0) + 60


def finish(run):
    for key in ("secondary", "feed"):
        process = run[key]
        if process is None:
            continue
        while process.poll() is None and time.time() < run["deadline"]:
            time.sleep(0.2)
        if process.poll() is None:   # by its pid only
            process.send_signal(signal.SIGTERM)
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
            run[key + "_killed"] = True
    if run["secondary"] is not None:   # the display's own scratch folder
        shutil.rmtree("/tmp/ece453-secondary-%d" % run["secondary"].pid, ignore_errors=True)


def check_run(run, failures):
    name, folder, want = run["name"], run["folder"], RUNS[run["name"]]
    shots = os.path.join(folder, "shots")
    got = sorted(f for f in os.listdir(shots) if f.endswith(".png"))
    expected = sorted(p for p, _ in want["pictures"])
    count = 0

    def fail(text):
        failures.append("%s: %s" % (name, text))

    if run["feed"] is None:
        fail("the test master could not listen on a loopback port (three tries); see %s" % os.path.join(folder, "feed.log"))
        return 1, 0, 0

    for key in ("secondary", "feed"):
        if run.get(key + "_killed"):
            fail("the %s did not end by itself (stopped by its pid)" % key)
    count += 1
    if got != expected:
        fail("pictures %s, expected %s" % (", ".join(got) or "none", ", ".join(expected)))
    for picture, checks in want["pictures"]:
        path = os.path.join(shots, picture)
        if not os.path.exists(path):
            continue
        rows, bpp, size = load_png(path, max(c[0][1] for c in checks) + 1)
        count += 1
        if size != (1024, 768):
            fail("%s is %d x %d, not 1024 x 768" % (picture, size[0], size[1]))
            continue
        for check in checks:
            (x, y), negate = check[0], check[1] == "not"
            colour, what = (check[2], check[3]) if negate else (check[1], check[2])
            pixel = tuple(rows[y][x * bpp:x * bpp + 3])
            count += 1
            if (pixel == colour) == negate:
                fail("%s: %s at (%d, %d) is %s, %s %s" % (picture, what, x, y, pixel, "must not be" if negate else "expected", colour))
    log = open(os.path.join(folder, "secondary.log")).read()
    held_words = len(re.findall(r"Second display: GAME RESUMED \(the clock was stopped meanwhile\)", log))
    count += 1
    if held_words != want["resumed"] or len(re.findall(r"Second display: GAME RESUMED", log)) != want["resumed"]:
        fail("the display's log names GAME RESUMED %d times with the clock's words, expected %d" % (held_words, want["resumed"]))
    if want["log"]:
        count += 1
        if want["log"] not in log:
            fail("the display's log does not say \"%s\"" % want["log"])
    feed_log = open(os.path.join(folder, "feed.log")).read()
    reported = re.findall(r"the display reports (\w+), (?:(\d+) ms after the step began|before the script)", feed_log)
    count += 1
    if [v for v, _ in reported] != want["views"]:
        fail("the display reported %s, expected %s" % ([v for v, _ in reported], want["views"]))
    slowest = max([int(ms) for _, ms in reported[1:] if ms] or [0])   # the first comes with the display's start
    count += 1
    if slowest > REPORT_MS:
        fail("a view was reported %d ms after its change (%d at most)" % (slowest, REPORT_MS))
    return count, slowest, len(got)


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--feed", required=True)
    parser.add_argument("--secondary", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    out = args.out_abs = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    for path in (args.feed, args.secondary):
        if not os.access(path, os.X_OK):
            print("second_feed_check: %s is not built" % path)
            return 1
    started = time.time()
    ports = free_ports(len(RUNS))
    runs = [start_run(name, args, port) for name, port in zip(RUNS, ports)]   # the masters listen first,
    for run in runs:                                                          # then the displays connect
        if run["feed"] is not None:
            start_display(run, args)
    for run in runs:
        finish(run)
    failures, total = [], 0
    for run in runs:
        count, slowest, pictures = check_run(run, failures)
        total += count
        print("second_feed_check: %-8s port %5d: %2d pictures, the slowest view report %d ms" % (run["name"], run["port"], pictures, slowest))
    load = os.getloadavg()[0] if hasattr(os, "getloadavg") else 0
    for failure in failures:
        print("FAIL second_feed_check: " + failure)
    print("second_feed_check: %d checks, %d failed, %.0f s (load average %.1f; a view report is allowed %d ms); pictures in %s" %
          (total, len(failures), time.time() - started, load, REPORT_MS, out))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
