#!/usr/bin/env python3
"""second_warm_check.py - make check_second_warm: the second display warmed, held and fitted to its board
(lane second-warm; second.md 2.5, 2.6, section 4 test 6 as far as this Mac goes; deck_hw.md 2.9).

Eight runs at the same time, each on a free port of this machine's loopback, each with the Pi 3B+ project's
phase2_secondary (OpenGL 2.1, as that Pi draws) in a hidden window. The masters are build/second_feed (a
test master, no window) or this project's phase2_primary running the old show paused (hidden, --recorded
--at T). Then:

  warm      the test card taken over at once with secondary.warm_views on and LAB_FRAME_TIMING: the
            warm-up's line names every picture of the list below, in order, and its companions line every
            companion of visual_lab/talk/companions; no SLOW FRAME line; the display reports the page.
  cold      the same with the knob off: nothing is warmed (the knob's original).
  first     the visitor's game as the first picture after the warm-up: the game, without the GAME RESUMED
            card the warm-up drew (secondary_player_reset).
  hold      the old show paused on the RFID phase (the Pi 5 then sends its field's section once and no
            more, as a held talk slide does): the display says the field came from the master, then that it
            keeps the master's last section; it never computes the field itself (without the fix it did,
            5.5 s in); its picture after 8 s is the picture after 1 s, byte for byte.
  skip      the visitor's game, then the master stops (offline), with secondary.player_skip_idle on: the
  noskip    log and the statistics count skipped canvas passes (none without the knob); every picture is
            the knob-off run's, byte for byte, outside the status band's right column (the breathing step
            badge, whose phase is the clock's, and the link text, which names each run's own port).
  banner0   the old show paused on the power screen (SYSTEM 44 s) with secondary.power_review_banner 0 and
  banner1   1: the amber BOM REVIEW band is there with 1 and gone with 0; nothing else differs.
Processes are stopped by their pid only; each display's /tmp/ece453-secondary-<pid> folder is removed.
Pictures and logs stay in --out. Standard library only.
"""
import argparse
import os
import re
import shutil
import signal
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from second_feed_check import clean_env, free_ports, load_png  # noqa: E402  (lane second-main's helpers)

FONT = "visual_lab/assets/fonts/LiberationSans-Regular.ttf"   # inside the Pi 3B+ project, as on the Pis

# The warm-up's pictures, in the order secondary_main.c warm_views draws them; the old views by the timing
# names LAB_FRAME_TIMING uses (a change of the SYSTEM timeline that moves a picture shows here).
WARMED = ["player setup", "player thinking", "player over", "player offline", "player resumed", "no game",
          "no game offline", "presentation card", "search", "scan", "inspector", "inspector evaluation", "sys_control", "sys_sensor",
          "sys_power", "sys_host", "scope red", "scope green", "scope blue", "scope rgb", "scope waiting", "rfid",
          "companions"]
RFID_AT = 60      # the old show's time on the RFID phase: 64 s long, after a tree of 0 to 40 s (the fixture's is 15)
POWER_AT = 146    # the power screen: SYSTEM 44 s after the fixture's tree of 15 s, RFID 64 s and SCAN 23 s
BAND = (20, 674, 1004, 724)                 # the BOM REVIEW band (secondary_system.c), x0 y0 x1 y1
BAND_FILL = (37, 23, 9)
PLAYER_BAND, GOLD = (5, 18, 13), (255, 209, 115)   # the player view's status band; GAME RESUMED's frame
CARD = (156, 354, 596, 470)                         # where GAME RESUMED shows, x0 y0 x1 y1
STATUS_RIGHT = (704, 0, 1024, 100)          # the player view's status band, right of its rule: steps or link text

RUNS = {
    "warm": dict(feed=["--hold", "testcard"], quality="secondary.warm_views=1", seconds=5, timing=True),
    "cold": dict(feed=["--hold", "testcard"], quality="secondary.warm_views=0", seconds=5, timing=True),
    "first": dict(feed=["--hold", "your_move"], quality="secondary.warm_views=1", seconds=4, shots="0"),
    "hold": dict(primary=RFID_AT, quality="secondary.warm_views=1", seconds=14, shots="1,8"),
    "skip": dict(feed=["--script", "offline"], quality="secondary.player_skip_idle=1", seconds=12, shots="0.5,2.5", stats=True),
    "noskip": dict(feed=["--script", "offline"], quality="secondary.player_skip_idle=0", seconds=12, shots="0.5,2.5", stats=True),
    "banner0": dict(primary=POWER_AT, quality="secondary.power_review_banner=0", seconds=10, shots="2.5"),
    "banner1": dict(primary=POWER_AT, quality="secondary.power_review_banner=1", seconds=10, shots="2.5"),
}


def start_master(name, run, args, port, folder):
    if "feed" in run:   # a hold ends with the display's own limit; a script ends by itself
        limit = ["--seconds", str(run["seconds"])] if run["feed"][0] == "--hold" else []
        return subprocess.Popen([os.path.abspath(args.feed), "--port", str(port)] + run["feed"] + limit,
                                stdout=open(os.path.join(folder, "master.log"), "w"), stderr=subprocess.STDOUT,
                                stdin=subprocess.DEVNULL)
    link = os.path.join(folder, "primary_link.conf")
    with open(link, "w") as f:
        f.write("port = %d\nbind = 127.0.0.1\ndiscovery = no\n" % port)
    primary = os.path.abspath(args.primary)
    env = {"LAB_HIDDEN_WINDOW": "1", "LAB_DISPLAY_CONFIG_DIR": os.path.join(folder, "primary_config"), "LAB_STATS_FILE": "off",
           "LAB_BOARD_PORT": "none", "LAB_TREE_CONF": os.path.join(folder, "primary_config", "tree.conf"),
           "LAB_LIVE_DIR": os.path.join(folder, "live"), "LAB_FONT_BODY": FONT}
    # paused at the time; stopped by its pid once the display has ended (its own limit is a safety net)
    return subprocess.Popen([primary, "--recorded", "--at", str(run["primary"]), "--seconds", str(run["seconds"] + 30),
                             "--link-config", link], cwd=os.path.dirname(os.path.dirname(primary)), env=clean_env(env),
                            stdout=open(os.path.join(folder, "master.log"), "w"), stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL)


def start_display(name, run, args, port, folder):
    link = os.path.join(folder, "link.conf")
    with open(link, "w") as f:
        f.write("master = 127.0.0.1\ndiscovery = no\nport = %d\n" % port)
    env = {"LAB_HIDDEN_WINDOW": "1", "LAB_DISPLAY_CONFIG_DIR": os.path.join(folder, "config"), "LAB_FONT_BODY": FONT,
           "LAB_QUALITY": run["quality"],
           "LAB_STATS_FILE": os.path.join(folder, "stats.txt") if run.get("stats") else "off"}
    if run.get("timing"):
        env["LAB_FRAME_TIMING"] = "1"
    if run.get("shots"):   # (a shot reads the canvas back: a slow frame of its own, so never with the timing)
        env["LAB_SECOND_SHOTS"] = os.path.join(folder, "shots")
        env["LAB_SECOND_SHOT_TIMES"] = run["shots"]
    secondary = os.path.abspath(args.secondary)
    return subprocess.Popen([secondary, "--link-config", link, "--seconds", str(run["seconds"])],
                            cwd=os.path.dirname(os.path.dirname(secondary)), env=clean_env(env),
                            stdout=open(os.path.join(folder, "display.log"), "w"), stderr=subprocess.STDOUT,
                            stdin=subprocess.DEVNULL)


def stop(process, deadline):
    """Waits for the process until the deadline, then ends it by its pid. True: it had to be stopped."""
    while process.poll() is None and time.time() < deadline:
        time.sleep(0.2)
    if process.poll() is not None:
        return False
    process.send_signal(signal.SIGTERM)
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
    return True


_decoded = {}


def pixels(path):
    """A picture's rows (decoded once: the reader is plain Python, about half a second a picture)."""
    if path not in _decoded:
        _decoded[path] = load_png(path, 768)
    return _decoded[path]


def differing(a_path, b_path, outside=None):
    """Pixels where two pictures differ (ignoring the rectangle `outside` x0 y0 x1 y1), and their bounding box."""
    if open(a_path, "rb").read() == open(b_path, "rb").read():
        return 0, None
    a, abpp, asize = pixels(a_path)
    b, bbpp, bsize = pixels(b_path)
    if asize != bsize or abpp != bbpp:
        return -1, None
    count, box = 0, None
    for y in range(asize[1]):
        ra, rb = a[y], b[y]
        if ra == rb:
            continue
        if outside and outside[1] <= y < outside[3] and ra[:outside[0] * abpp] == rb[:outside[0] * abpp] and \
                ra[outside[2] * abpp:] == rb[outside[2] * abpp:]:
            continue   # this row differs only inside the rectangle left out
        for x in range(asize[0]):
            if outside and outside[0] <= x < outside[2] and outside[1] <= y < outside[3]:
                continue
            if ra[x * abpp:x * abpp + 3] != rb[x * bbpp:x * bbpp + 3]:
                count += 1
                box = (x, y, x, y) if box is None else (min(box[0], x), min(box[1], y), max(box[2], x), max(box[3], y))
    return count, box


def shots_of(folder):
    shots = os.path.join(folder, "shots")
    return sorted(f for f in os.listdir(shots) if f.endswith(".png")) if os.path.isdir(shots) else []


def companions(project):
    folder = os.path.join(project, "visual_lab", "talk", "companions")
    return sorted(f[len("comp_"):-2] for f in os.listdir(folder) if f.startswith("comp_") and f.endswith(".c"))


def check(results, args, failures):
    count = 0

    def expect(condition, text):
        nonlocal count
        count += 1
        if not condition:
            failures.append(text)

    logs = {name: open(os.path.join(r["folder"], "display.log")).read() for name, r in results.items()}
    for name, r in results.items():
        expect(not r["display_stopped"], "%s: the display did not end by itself (stopped by its pid)" % name)

    # warm and cold
    line = re.search(r"Second display warmed: (\d+) pictures and the companions in ([\d.]+) ms \((.*) ms\)", logs["warm"])
    expect(line is not None, "warm: no warm-up line in the display's log")
    if line:
        names = [re.sub(r" [\d.]+$", "", item) for item in line.group(3).split(", ")]
        expect(names == WARMED, "warm: the warm-up drew %s, expected %s" % (names, WARMED))
        expect(int(line.group(1)) == len(WARMED) - 1, "warm: %s pictures, expected %d" % (line.group(1), len(WARMED) - 1))
        results["warm"]["warm_ms"] = float(line.group(2))
    comp = re.search(r"Companions warmed: (\d+) in [\d.]+ ms \((.*)\)", logs["warm"])
    want = companions(os.path.dirname(os.path.dirname(os.path.abspath(args.secondary))))
    expect(comp is not None and sorted(re.sub(r" [\d.]+ ms$", "", i) for i in comp.group(2).split(", ")) == want,
           "warm: the companions warmed are not %s" % want)
    expect("SLOW FRAME" not in logs["warm"], "warm: a SLOW FRAME line after the warm-up: %s" %
           (re.search(r"SLOW FRAME.*", logs["warm"]) or ["?"])[0])
    expect("TIMING total  page" in logs["warm"], "warm: the test card (a page companion) was never drawn")
    feed_log = open(os.path.join(results["warm"]["folder"], "master.log")).read()
    expect("the display reports page" in feed_log, "warm: the display never reported the page")
    for name in ("cold",):
        expect("warmed" not in logs[name], "%s: something was warmed with secondary.warm_views 0" % name)
        expect("TIMING total  page" in logs[name], "%s: the test card was never drawn" % name)

    # first
    shots = shots_of(results["first"]["folder"])
    expect(len(shots) == 1, "first: pictures %s, expected the first frame of the game" % shots)
    if shots:
        rows, bpp, _ = pixels(os.path.join(results["first"]["folder"], "shots", shots[0]))
        at = lambda x, y: tuple(rows[y][x * bpp:x * bpp + 3])
        expect(at(5, 5) == PLAYER_BAND, "first: %s is not the visitor's game (its status band)" % shots[0])
        # the card's whole place over the board (secondary_player.c: 440 x 116 at 156, 354), open or closing
        gold = sum(at(x, y) == GOLD for y in range(CARD[1], CARD[3]) for x in range(CARD[0], CARD[2]))
        expect(gold == 0, "first: the warm-up's GAME RESUMED card is on the first frame (%d gold pixels)" % gold)

    # hold
    hold = logs["hold"]
    streamed = hold.find("RF companion slice: field data streamed from the master.")
    held = hold.find("RF companion slice: the master holds its time; its last section stays")
    expect(streamed >= 0, "hold: the field never came from the master")
    expect(held > streamed >= 0, "hold: the display never said it keeps the master's last section")
    expect("computing locally" not in hold, "hold: the display started its own field model during the hold")
    shots = shots_of(results["hold"]["folder"])
    expect(len(shots) == 2, "hold: pictures %s, expected one after 1 s and one after 8 s" % shots)
    if len(shots) == 2:
        n, box = differing(*[os.path.join(results["hold"]["folder"], "shots", s) for s in shots])
        expect(n == 0, "hold: the picture changed during the hold: %d pixels in %s" % (n, box))

    # skip and noskip
    skip_total = re.search(r"the visitor's view skipped (\d+) canvas passes", logs["skip"])
    expect(skip_total is not None and int(skip_total.group(1)) > 0, "skip: no canvas pass was skipped")
    expect("skipped" not in logs["noskip"], "noskip: canvas passes skipped with the knob off")
    stats = open(os.path.join(results["skip"]["folder"], "stats.txt")).read() if os.path.exists(
        os.path.join(results["skip"]["folder"], "stats.txt")) else ""
    noted = [int(n) for n in re.findall(r" skipped=(\d+)", stats)]
    expect(noted and max(noted) > 0, "skip: the statistics note never counted a skipped pass")
    plain = os.path.join(results["noskip"]["folder"], "stats.txt")
    expect(os.path.exists(plain) and "skipped=" not in open(plain).read(), "noskip: the statistics note counts skips")
    a, b = shots_of(results["skip"]["folder"]), shots_of(results["noskip"]["folder"])
    expect(a == b and len(a) == 4, "skip: pictures %s and %s, expected the same four" % (a, b))
    for shot in sorted(set(a) & set(b)):
        n, box = differing(os.path.join(results["skip"]["folder"], "shots", shot),
                           os.path.join(results["noskip"]["folder"], "shots", shot), outside=STATUS_RIGHT)
        expect(n == 0, "skip: %s differs from the knob-off run in %d pixels in %s" % (shot, n, box))
    results["skip"]["skipped"] = int(skip_total.group(1)) if skip_total else 0

    # banner
    p0, p1 = shots_of(results["banner0"]["folder"]), shots_of(results["banner1"]["folder"])
    expect(len(p0) == 1 and len(p1) == 1, "banner: pictures %s and %s, expected one each" % (p0, p1))
    if len(p0) == 1 and len(p1) == 1:
        path0 = os.path.join(results["banner0"]["folder"], "shots", p0[0])
        path1 = os.path.join(results["banner1"]["folder"], "shots", p1[0])
        n, box = differing(path0, path1, outside=BAND)
        expect(n == 0, "banner: the two power screens differ outside the band: %d pixels in %s" % (n, box))
        rows1, bpp1, _ = pixels(path1)
        rows0, bpp0, _ = pixels(path0)
        probe = (BAND[0] + 4, BAND[1] + 4)
        expect(tuple(rows1[probe[1]][probe[0] * bpp1:probe[0] * bpp1 + 3]) == BAND_FILL,
               "banner1: no BOM REVIEW band at %s (is SYSTEM 44 s still the power screen at --at %d?)" % (probe, POWER_AT))
        inside, _ = differing(path0, path1)
        expect(inside > 0, "banner: the band is drawn with the knob at 0 too")
        band0 = [tuple(rows0[y][x * bpp0:x * bpp0 + 3]) for y in range(BAND[1], BAND[3]) for x in range(BAND[0], BAND[2])]
        expect(all(p == (0, 0, 0) for p in band0), "banner0: something is drawn where the band was")
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--feed", required=True)
    parser.add_argument("--primary", required=True)
    parser.add_argument("--secondary", required=True)
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    out = os.path.abspath(args.out)
    os.makedirs(out, exist_ok=True)
    for path in (args.feed, args.primary, args.secondary):
        if not os.access(path, os.X_OK):
            print("second_warm_check: %s is not built" % path)
            return 1
    started = time.time()
    results = {}
    for (name, run), port in zip(RUNS.items(), free_ports(len(RUNS))):
        folder = os.path.join(out, name)
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        results[name] = {"folder": folder, "port": port, "master": start_master(name, run, args, port, folder)}
    time.sleep(0.5)   # the masters listen first, then the displays connect
    for name, run in RUNS.items():
        r = results[name]
        r["display"] = start_display(name, run, args, r["port"], r["folder"])
        r["deadline"] = time.time() + run["seconds"] + 60
    for name, r in results.items():
        r["display_stopped"] = stop(r["display"], r["deadline"])
        shutil.rmtree("/tmp/ece453-secondary-%d" % r["display"].pid, ignore_errors=True)
    for r in results.values():   # every display has ended: a master still running is stopped now
        stop(r["master"], time.time())
    failures = []
    count = check(results, args, failures)
    load = os.getloadavg()[0] if hasattr(os, "getloadavg") else 0
    print("second_warm_check: warm-up %.0f ms (on this Mac, OpenGL 2.1), %d canvas passes skipped in the skip run" %
          (results["warm"].get("warm_ms", -1), results["skip"].get("skipped", 0)))
    for failure in failures:
        print("FAIL second_warm_check: " + failure)
    print("second_warm_check: %d checks, %d failed, %.0f s (load average %.1f); pictures and logs in %s" %
          (count, len(failures), time.time() - started, load, out))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
