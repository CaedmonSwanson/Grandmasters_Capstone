#!/usr/bin/env python3
"""A stand-in for the sensor control board on a pseudo-terminal. FOR TESTS ONLY: the show
never starts it.

It opens a pty, prints the path to give the primary as LAB_BOARD_PORT, and plays the board's
side of visual_lab/board_io/PROTOCOL.txt: the lines the firmware sends, byte for byte as the
protocol defines them (the TCA9534 writes with their register and their bytes as they go on
the wire: display segments active low), answers to "?" (@HELLO), "P n" (D510 beside the dial
lit while the show plays: an @I2C write to U700 at 0x20, then @LED) and "V n" (the displays
show n: @I2C writes to the expanders at 0x24-0x27 whose digit changes, then @DIG), and a
heartbeat every 500 ms. A script drives the inputs.

  python3 tools/board_sim.py [--script STEPS] [--path-file FILE] [--value N] [--clock-start US]
                             [--boot] [--lf] [--log FILE]

  LAB_BOARD_PORT=<printed path> LAB_HIDDEN_WINDOW=1 ./build/phase2_primary --recorded ...

Script steps, separated by ';' (or one per line in a file given as @FILE):
  wait S                 seconds (heartbeats go on)
  waitfor P|HELLO        until the primary sends "P n" / until "?" was answered
  turn N [RATE]          N detents (negative: counter-clockwise) at RATE detents a second (4)
  press NAME | release NAME   NAME: DIAL S400 S900. SW400 / SW900 light their LED while held
  click NAME [HOLD]      press, hold (0.15 s), release
  garbage                one line the primary cannot parse
  silent S               no heartbeat (and no answers) for S seconds: the primary shows PORT
  boot                   the start-up configuration writes, @HELLO and @DIG (as after a reset)
  quit                   close the pty (the board is unplugged)
Python standard library only.
"""
import argparse
import os
import select
import sys
import time
import tty

GLYPH = [0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F]
BUTTONS = {"DIAL": 0, "S400": 1, "S900": 2}
LED_BITS = {"S400": 0, "S900": 1}          # @LED bits: D401 (SW400), D900 (SW900); bit 2 D510 (dial)
U700_PIN = {0: 7, 1: 6, 2: 5}             # @LED bit -> U700 output pin: D401 P7, D900 P6, D510 P5
CW = [1, 0, 2, 3]                          # A<<1|B after each edge, clockwise from 3 (both open)
CCW = [2, 0, 1, 3]


class Board:
    def __init__(self, fd, args):
        self.fd = fd
        self.lf = "\n" if args.lf else "\r\n"
        self.start = time.monotonic()
        self.clock_start = args.clock_start
        self.value = args.value
        self.leds = 0
        self.buttons = 0
        self.ab = 3
        self.writes = 0
        self.errors = 0
        self.playing = None
        self.shown = [None] * 4           # segments now on each display (None: not written yet)
        self.inbox = b""
        self.silent_until = 0.0
        self.got_p = False
        self.answered = False
        self.log = open(args.log, "a") if args.log else None

    def t(self):
        return (int((time.monotonic() - self.start) * 1e6) + self.clock_start) & 0xFFFFFFFF

    def send(self, text):
        data = (text + self.lf).encode()
        try:
            os.write(self.fd, data)
        except OSError:
            pass
        if self.log:
            self.log.write("%.3f > %s\n" % (time.monotonic() - self.start, text))
            self.log.flush()

    def i2c(self, addr, *data):
        us = 20 + 90 * (len(data) + 1)    # address and bytes at 100 kHz, 9 bit times each
        self.writes += 1
        self.send("@I2C %d %02X W %s A %d" % (self.t(), addr, " ".join("%02X" % b for b in data), us))

    # ---- outputs -------------------------------------------------------------------------
    def u700(self):
        byte = 0
        for bit, pin in U700_PIN.items():
            if self.leds & (1 << bit):
                byte |= 1 << pin
        self.i2c(0x20, 0x01, byte)
        self.send("@LED %d %02X" % (self.t(), self.leds))

    def set_leds(self, leds):
        if leds != self.leds:
            self.leds = leds
            self.u700()

    def digits(self, value):
        text = "%4d" % value                # leading zeros blank
        return [0 if c == " " else GLYPH[int(c)] for c in text]

    def show(self, force=False):
        segments = self.digits(self.value)
        for k in range(4):
            if force or segments[k] != self.shown[k]:
                self.i2c(0x24 + k, 0x01, (~segments[k]) & 0xFF)   # active low on the wire
                self.shown[k] = segments[k]
        self.send("@DIG %d %d %s" % (self.t(), self.value, " ".join("%02X" % s for s in segments)))

    def hello(self):
        self.send("@HELLO ece453-ctl 1 F1 %d" % self.value)
        self.answered = True

    def boot(self):
        self.i2c(0x20, 0x01, 0x00)          # outputs low before they are enabled
        self.i2c(0x20, 0x03, 0x1F)          # P5-P7 outputs (LEDs), P0-P4 inputs
        for k in range(4):
            self.i2c(0x24 + k, 0x01, 0xFF)  # every segment off (active low)
            self.i2c(0x24 + k, 0x03, 0x00)  # all outputs
        self.shown = [0] * 4
        self.hello()
        self.show(force=True)

    def heartbeat(self):
        self.send("@HB %d %d %02X %02X %d %d %d" % (self.t(), self.value, self.leds, self.buttons, self.ab, self.writes, self.errors))

    # ---- inputs --------------------------------------------------------------------------
    def edge(self, ab):
        self.ab = ab
        self.send("@ENC %d %d" % (self.t(), ab))

    def detent(self, step):
        self.value = (self.value + step) % 10000
        self.send("@DET %d %s %d" % (self.t(), "+1" if step > 0 else "-1", self.value))
        self.show()

    def button(self, name, down):
        bit = BUTTONS[name]
        if down:
            self.buttons |= 1 << bit
        else:
            self.buttons &= ~(1 << bit)
        self.send("@BTN %d %s %d" % (self.t(), name, 1 if down else 0))
        if name in LED_BITS:
            led = 1 << LED_BITS[name]
            self.set_leds(self.leds | led if down else self.leds & ~led)

    # ---- commands from the primary ---------------------------------------------------------
    def receive(self):
        try:
            data = os.read(self.fd, 4096)
        except OSError:
            return
        self.inbox += data
        while b"\n" in self.inbox:
            line, self.inbox = self.inbox.split(b"\n", 1)
            text = line.decode(errors="replace").strip()
            if self.log:
                self.log.write("%.3f < %s\n" % (time.monotonic() - self.start, text))
                self.log.flush()
            if time.monotonic() < self.silent_until:
                continue
            if text == "?":
                self.hello()
            elif text in ("P 0", "P 1"):
                self.got_p = True
                self.playing = text == "P 1"
                self.set_leds(self.leds | 4 if self.playing else self.leds & ~4)
            elif text.startswith("V "):
                try:
                    n = int(text[2:])
                except ValueError:
                    continue
                if 0 <= n <= 9999:
                    self.value = n
                    self.show()


def steps_of(script):
    if script.startswith("@"):
        with open(script[1:]) as f:
            text = f.read().replace("\n", ";")
    else:
        text = script
    for raw in text.split(";"):
        raw = raw.split("#", 1)[0].strip()
        if raw:
            yield raw.split()


def actions(board, script):
    """The script as a generator of (seconds to wait before, action) pairs."""
    for words in steps_of(script):
        op, rest = words[0].lower(), words[1:]
        if op == "wait":
            yield float(rest[0]), None
        elif op == "waitfor":
            what = rest[0].upper() if rest else "P"
            while not (board.got_p if what == "P" else board.answered):
                yield 0.05, None
        elif op == "turn":
            n = int(rest[0])
            rate = float(rest[1]) if len(rest) > 1 else 4.0
            order = CW if n > 0 else CCW
            for _ in range(abs(n)):
                for i, ab in enumerate(order):
                    yield 1.0 / (4 * rate), (lambda ab=ab: board.edge(ab))
                yield 0.0, (lambda s=1 if n > 0 else -1: board.detent(s))
        elif op in ("press", "release"):
            yield 0.0, (lambda name=rest[0].upper(), down=op == "press": board.button(name, down))
        elif op == "click":
            name = rest[0].upper()
            hold = float(rest[1]) if len(rest) > 1 else 0.15
            yield 0.0, (lambda: board.button(name, True))
            yield hold, (lambda: board.button(name, False))
        elif op == "garbage":
            yield 0.0, (lambda: board.send("noise %% from somewhere else"))
        elif op == "silent":
            seconds = float(rest[0])
            yield 0.0, (lambda s=seconds: setattr(board, "silent_until", time.monotonic() + s))
        elif op == "boot":
            yield 0.0, board.boot
        elif op == "quit":
            yield 0.0, "quit"
        else:
            print("board_sim: unknown step %r" % " ".join(words), file=sys.stderr)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--script", default="")
    p.add_argument("--path-file", help="also write the pty's path to this file")
    p.add_argument("--value", type=int, default=0, help="the number shown at start (0-9999)")
    p.add_argument("--clock-start", type=int, default=0, help="the board clock at start, us (4294000000: wraps in ~1 s)")
    p.add_argument("--boot", action="store_true", help="begin with the start-up writes, HELLO and DIG")
    p.add_argument("--lf", action="store_true", help="end lines with \\n only (default \\r\\n)")
    p.add_argument("--log", help="append every line sent and received to this file")
    args = p.parse_args()

    master, slave = os.openpty()
    tty.setraw(slave)                       # until the primary configures it: no echo, no line editing
    path = os.ttyname(slave)
    os.set_blocking(master, False)
    print(path, flush=True)
    if args.path_file:
        with open(args.path_file, "w") as f:
            f.write(path + "\n")
    board = Board(master, args)
    if args.boot:
        board.boot()
    plan = actions(board, args.script)
    due = time.monotonic()
    pending = None
    next_hb = time.monotonic() + 0.5
    try:
        while True:
            now = time.monotonic()
            if now >= next_hb:
                if now >= board.silent_until:
                    board.heartbeat()
                next_hb += 0.5
                if next_hb < now:
                    next_hb = now + 0.5
            while plan is not None and now >= due:
                if pending is not None:
                    action, pending = pending, None
                    if action == "quit":
                        return
                    if action is not None:
                        action()
                try:
                    wait, pending = next(plan)
                except StopIteration:
                    plan = None
                    break
                due = now + wait
            timeout = max(0.0, min(next_hb, due if plan is not None else next_hb) - time.monotonic())
            ready, _, _ = select.select([master], [], [], min(timeout, 0.05))
            if ready:
                board.receive()
    except KeyboardInterrupt:
        pass
    finally:
        os.close(master)
        os.close(slave)


if __name__ == "__main__":
    main()
