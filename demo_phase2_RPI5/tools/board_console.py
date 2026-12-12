#!/usr/bin/env python3
"""Talk to the sensor control board's firmware (ece453-ctl) over its KitProg3's USB-UART.

    python3 tools/board_console.py                 show the board's lines, with this machine's time
    python3 tools/board_console.py --send "V 1234" send a command (repeatable), then keep showing lines
    python3 tools/board_console.py --selftest      send "?", wait for @HELLO and a heartbeat, judge them
    python3 tools/board_console.py --seconds 10    stop after 10 s (Ctrl-C stops it any time)

The protocol is visual_lab/board_io/PROTOCOL.txt (115200 8N1; lines from the board start
with "@"; the board takes "?", "P 0", "P 1", "V n"). The port: --port, else the KitProg3's
/dev/serial/by-id/...KitProg3...-if02 on Linux (usually /dev/ttyACM0), /dev/cu.usbmodem* on a Mac.
Only one program can read the port: this one refuses to start while another (the show,
whose primary reads the board) has it open, unless --force (both then miss lines), and
while it runs it holds the port exclusively. Python standard library only.
Exit (--selftest): 0 HELLO with all five expanders and a heartbeat, 1 HELLO but something is
missing, 2 no answer.
"""
import argparse
import errno
import fcntl
import glob
import os
import select
import sys
import termios
import time

BAUD = termios.B115200


def find_port():
    for pattern in ("/dev/serial/by-id/*KitProg3*-if02", "/dev/serial/by-id/*KitProg3*",
                    "/dev/cu.usbmodem*", "/dev/ttyACM0"):
        found = sorted(glob.glob(pattern))
        if found:
            return found[0]
    return None


def other_users(path):
    """Processes (pid, name) that have the port open (Linux /proc only)."""
    real = os.path.realpath(path)
    users = []
    for fd_dir in glob.glob("/proc/[0-9]*/fd"):
        pid = fd_dir.split("/")[2]
        if pid == str(os.getpid()):
            continue
        try:
            for fd in os.listdir(fd_dir):
                try:
                    if os.readlink(os.path.join(fd_dir, fd)) == real:
                        with open(f"/proc/{pid}/comm") as f:
                            users.append((int(pid), f.read().strip()))
                        break
                except OSError:
                    pass
        except OSError:
            pass
    return users


def open_port(path):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.ioctl(fd, getattr(termios, "TIOCEXCL", 0x540C))   # nobody else opens it while we run
    except OSError:
        pass
    attrs = termios.tcgetattr(fd)
    iflag, oflag, cflag, lflag, ispeed, ospeed, cc = attrs
    iflag = 0                                      # raw: no CR/NL mapping, no XON/XOFF
    oflag = 0
    lflag = 0
    cflag = termios.CS8 | termios.CREAD | termios.CLOCAL
    if hasattr(termios, "CRTSCTS"):
        cflag &= ~termios.CRTSCTS
    cc[termios.VMIN] = 0
    cc[termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, [iflag, oflag, cflag, lflag, BAUD, BAUD, cc])
    termios.tcflush(fd, termios.TCIFLUSH)
    return fd


class Lines:
    """Splits the byte stream into lines, as the Pi's parser does ("\\r" ignored)."""

    def __init__(self, fd):
        self.fd = fd
        self.buf = b""

    def read(self, timeout):
        ready, _, _ = select.select([self.fd], [], [], timeout)
        if not ready:
            return []
        try:
            chunk = os.read(self.fd, 4096)
        except OSError as e:
            if e.errno in (errno.EAGAIN, errno.EWOULDBLOCK):
                return []
            raise
        if not chunk:
            return []
        self.buf += chunk
        out = []
        while b"\n" in self.buf:
            line, self.buf = self.buf.split(b"\n", 1)
            out.append(line.replace(b"\r", b"").decode("ascii", "replace"))
        if len(self.buf) > 4096:                   # no newline in sight: show it anyway
            out.append(self.buf.decode("ascii", "replace"))
            self.buf = b""
        return out


def send(fd, text):
    os.write(fd, (text + "\n").encode("ascii"))


def stamp(t0):
    now = time.time()
    return time.strftime("%H:%M:%S", time.localtime(now)) + f".{int(now * 1000) % 1000:03d} +{now - t0:8.3f}"


def show(args, fd):
    lines = Lines(fd)
    t0 = time.time()
    for cmd in args.send:
        send(fd, cmd)
        print(f"{stamp(t0)}  >> {cmd}", flush=True)
    end = t0 + args.seconds if args.seconds else None
    while end is None or time.time() < end:
        for line in lines.read(0.2):
            print(f"{stamp(t0)}  {line}", flush=True)
    return 0


def selftest(args, fd):
    lines = Lines(fd)
    t0 = time.time()
    got = []
    hello = None
    next_ask = 0.0
    deadline = t0 + 3.0
    while hello is None and time.time() < deadline:
        if time.time() >= next_ask:
            send(fd, "?")
            print(f"{stamp(t0)}  >> ?", flush=True)
            next_ask = time.time() + 1.0
        for line in lines.read(0.1):
            print(f"{stamp(t0)}  {line}", flush=True)
            got.append(line)
            if line.startswith("@HELLO "):
                hello = line.split()
    if hello is None:
        print(f"\nselftest: no @HELLO in 3 s ({len(got)} other lines).", flush=True)
        if not got:
            print("  Silent: board not powered, or not flashed with ece453-ctl "
                  "(tools/board_flash.sh --check tells which).")
        return 2
    heartbeat = None
    for cmd in args.send:
        send(fd, cmd)
        print(f"{stamp(t0)}  >> {cmd}", flush=True)
    deadline = time.time() + max(1.5, args.seconds or 0)
    while time.time() < deadline:
        for line in lines.read(0.1):
            print(f"{stamp(t0)}  {line}", flush=True)
            if line.startswith("@HB ") and heartbeat is None:
                heartbeat = line.split()
    problems = []
    if len(hello) != 5 or hello[1] != "ece453-ctl" or hello[2] not in ("1", "2"):   # 2: the chessboard bridge
        problems.append(f"unexpected HELLO {' '.join(hello)}")
    elif hello[3] != "F1":
        problems.append(f"expanders found {hello[3]} (F1 = 0x20 and 0x24-0x27)")
    if heartbeat is None:
        problems.append("no @HB heartbeat within 1.5 s")
    elif len(heartbeat) == 8 and heartbeat[7] != "0":
        problems.append(f"{heartbeat[7]} I2C errors since boot")
    print()
    if problems:
        print("selftest: answers, but: " + "; ".join(problems))
        return 1
    print(f"selftest: OK - {hello[1]} protocol {hello[2]}, expanders {hello[3]}, showing {hello[4]}"
          + (f"; heartbeat: {heartbeat[6]} I2C writes, {heartbeat[7]} errors" if heartbeat else ""))
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0],
                                 formatter_class=argparse.RawDescriptionHelpFormatter, epilog=__doc__)
    ap.add_argument("--port", help="serial port (default: the KitProg3's)")
    ap.add_argument("--send", action="append", default=[], metavar="CMD", help='e.g. "V 1234", "P 1", "?"')
    ap.add_argument("--selftest", action="store_true", help='send "?", wait for @HELLO and a heartbeat')
    ap.add_argument("--seconds", type=float, default=0, help="stop after this long")
    ap.add_argument("--force", action="store_true", help="open the port even if another program has it")
    args = ap.parse_args()

    port = args.port or find_port()
    if port is None or not os.path.exists(port):
        print("board_console: no KitProg3 serial port (is the board's USB cable in this machine?)", file=sys.stderr)
        return 2
    users = other_users(port)
    if users and not args.force:
        names = ", ".join(f"{name} (pid {pid})" for pid, name in users)
        print(f"board_console: {port} is already open by {names}.\n"
              "  Two readers would each miss lines. Stop the show first (make stop), or pass --force.",
              file=sys.stderr)
        return 2
    try:
        fd = open_port(port)
    except OSError as e:
        hint = ""
        if e.errno == errno.EACCES:
            hint = " (add your user to group dialout: sudo tools/board_setup.sh)"
        elif e.errno == errno.EBUSY:
            hint = " (another program holds it exclusively)"
        print(f"board_console: cannot open {port}: {e.strerror}{hint}", file=sys.stderr)
        return 2
    except termios.error as e:
        print(f"board_console: {port} is not a serial port ({e.args[-1]})", file=sys.stderr)
        return 2
    print(f"board_console: {port} ({os.path.realpath(port)}), 115200 8N1", flush=True)
    try:
        return selftest(args, fd) if args.selftest else show(args, fd)
    except KeyboardInterrupt:
        return 0
    finally:
        try:
            fcntl.ioctl(fd, getattr(termios, "TIOCNXCL", 0x540D))
        except OSError:
            pass
        os.close(fd)


if __name__ == "__main__":
    sys.exit(main())
