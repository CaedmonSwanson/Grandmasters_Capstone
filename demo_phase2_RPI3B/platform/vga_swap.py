#!/usr/bin/env python3
"""Which VGA adapter board this Pi's CRT drives (make swap_vga, make vga_board).

The two boards differ in the order of their six resistor weights per channel:
"corrected" (bit 0 on the smallest weight) and "reversed" (the original board).
Each Pi encodes its colours for the board it has; this switches to the other
one. The show applies it at once, and while the cable link is up the other Pi
switches too: the boards trade places, so it gets the board this Pi had.

The setting is kept in config/vga.conf and survives restarts and reboots,
so power the Pis off, move the boards, power on. Run it again to switch back.
Until the boards really are swapped both pictures show scrambled colours.
The CURVES window on the Pi 5 has the same switch (SWAP BOARDS).

On the Pi 5 the earlier demo's colour tests (make color, make color_sweep ... in
~/Desktop/ece453_demo_pi5/chess_engine) keep their own reverse_dac_bits; a swap
sets it too, so their levels stay right for the board now on this Pi.
"""
import configparser
import os
import re
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
CONF = ROOT / "config" / "vga.conf"
REQUEST = Path("/dev/shm/ece453-vga-request")
STATUS = Path("/dev/shm/ece453-vga-status")
BOARDS = ("corrected", "reversed")
LEGACY = Path.home() / "Desktop" / "ece453_demo_pi5" / "chess_engine" / "demo" / "pi5" / "display.ini"
LEGACY_LINE = re.compile(r"^([ \t]*reverse_dac_bits[ \t]*[=:][ \t]*)([^ \t#;\r\n]*)", re.M)


def legacy_setting():
    """reverse_dac_bits of the earlier demo's colour tests, or None (no such demo here)."""
    try:
        match = LEGACY_LINE.search(LEGACY.read_text())
    except OSError:
        return None
    return match.group(2) if match else None


def sync_legacy(board):
    """Sets the colour tests' reverse_dac_bits for this board; the new value if it changed."""
    want = "yes" if board == "reversed" else "no"
    try:
        text = LEGACY.read_text()
    except OSError:
        return None
    match = LEGACY_LINE.search(text)
    if not match or match.group(2) == want:
        return None
    temp = LEGACY.with_name(f"display.ini.tmp{os.getpid()}")
    temp.write_text(text[:match.start(2)] + want + text[match.end(2):])
    temp.replace(LEGACY)
    return want


def default_board():
    cfg = configparser.ConfigParser(inline_comment_prefixes=("#", ";"))
    cfg.read(ROOT / "platform" / "display.ini")
    try:
        return "reversed" if cfg.getboolean("display", "reverse_dac_bits") else "corrected"
    except (configparser.Error, ValueError):
        return "corrected"


def configured():
    if CONF.exists():
        for line in CONF.read_text().splitlines():
            key, _, value = line.partition("=")
            if key.strip() == "board" and value.strip() in BOARDS:
                return value.strip(), "config/vga.conf"
    return default_board(), "platform/display.ini (reverse_dac_bits)"


def write_conf(board):
    text = ("# The adapter board this Pi's CRT is plugged into. make swap_vga switches it, on both\n"
            "# Pis at once while the cable link is up; make vga_board shows it.\n"
            "#   corrected: each channel's bit 0 (lowest GPIO) drives the smallest resistor weight\n"
            "#   reversed:  the original board, the six resistor weights in the opposite order\n"
            "# Without this file the board comes from platform/display.ini (reverse_dac_bits).\n"
            f"board = {board}\n")
    CONF.parent.mkdir(exist_ok=True)
    temp = CONF.with_name(f"vga.conf.tmp{os.getpid()}")
    temp.write_text(text)
    temp.replace(CONF)


def status():
    try:
        return dict(line.split("=", 1) for line in STATUS.read_text().splitlines() if "=" in line)
    except OSError:
        return {}


def show_running():
    s = status()
    try:
        return int(s.get("pid", "0")) > 0 and Path(f"/proc/{int(s['pid'])}").exists()
    except (KeyError, ValueError):
        return False


def name():
    host = socket.gethostname()
    cfg = configparser.ConfigParser(inline_comment_prefixes=("#", ";"))
    cfg.read(ROOT / "platform" / "display.ini")
    model = "Pi 5" if cfg.get("hardware", "target", fallback="") == "pi5" else "Pi 3B+"
    return f"{model} ({host})"


def report_status():
    board, source = configured()
    print(f"This {name()}: set for the {board.upper()} board (from {source}).")
    s = status()
    if show_running():
        if s.get("board") != board:
            print(f"  The running show uses the {s.get('board', '?').upper()} board (it changes at the next request or start).")
        if s.get("linked") == "1":
            print(f"  Other Pi ({s.get('peer', '?')}): {s.get('peer_board', 'unknown').upper()} board (linked over the cable).")
        else:
            print("  Other Pi: not linked over the cable right now.")
    else:
        print("  The show is not running on this Pi.")
    legacy = legacy_setting()
    if legacy is not None:
        want = "yes" if board == "reversed" else "no"
        note = "" if legacy == want else f"  - does NOT match this board (should be {want})"
        print(f"  make color tests (earlier demo): reverse_dac_bits = {legacy}{note}")
    return 0


def swap():
    old, source = configured()
    new = BOARDS[1 - BOARDS.index(old)]
    write_conf(new)
    print(f"This {name()}: {old.upper()} board -> {new.upper()} board (saved in config/vga.conf).")
    legacy = sync_legacy(new)
    if legacy:
        print(f"  The earlier demo's colour tests (make color ...) now use reverse_dac_bits = {legacy}.")
    if not show_running():
        print("  The show is not running here: the new setting applies when it starts.")
        print("  The other Pi was NOT changed. Run make swap_vga there too.")
        return 0
    rid = f"{int(time.time() * 1000) % 1000000000}-{os.getpid()}"
    temp = REQUEST.with_name(f"ece453-vga-request.tmp{os.getpid()}")
    temp.write_text(f"id={rid}\nboard={new}\npeer={old}\n")
    temp.replace(REQUEST)
    deadline = time.time() + 2.5
    s = {}
    while time.time() < deadline:
        s = status()
        if s.get("id") == rid and s.get("request", "none") != "none":
            break
        time.sleep(0.05)
    else:
        REQUEST.unlink(missing_ok=True)
        print("  The running show did not pick the change up within 2.5 s: restart it (make restart) to apply it.")
        print("  The other Pi was NOT changed.")
        return 1
    print(f"  Applied live: this CRT now encodes for the {new.upper()} board.")
    if s.get("request") == "sent":
        deadline = time.time() + 4
        while time.time() < deadline and s.get("request") == "sent":
            time.sleep(0.05)
            s = status()
    state = s.get("request")
    peer = s.get("peer", "the other Pi")
    if state == "confirmed":
        print(f"  Other Pi ({peer}): switched to the {old.upper()} board at the same time - confirmed over the cable.")
        print("  Don't run make swap_vga on the other Pi as well: that would switch both back.")
    elif state == "sent":
        print(f"  Other Pi ({peer}): the change was sent over the cable but not confirmed within 4 s.")
        print("  Check it with make vga_board there.")
    elif state == "mismatch":
        print(f"  Other Pi ({peer}): answered with a different board ({s.get('peer_board', '?')}). Check it with make vga_board there.")
    else:
        print("  Other Pi: NOT changed (no cable link right now). Run make swap_vga there too.")
    print("  Until the boards are physically swapped, both pictures show scrambled colours.")
    print("  Power the Pis off before moving the boards; the setting survives the restart.")
    print("  To switch back: make swap_vga again (on one Pi; it switches both).")
    return 0


if __name__ == "__main__":
    command = sys.argv[1] if len(sys.argv) > 1 else "swap"
    if command not in ("swap", "status"):
        print("usage: vga_swap.py swap|status", file=sys.stderr)
        sys.exit(2)
    sys.exit(swap() if command == "swap" else report_status())
