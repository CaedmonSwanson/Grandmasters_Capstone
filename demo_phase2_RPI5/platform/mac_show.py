#!/usr/bin/env python3
"""The show on this Mac: what the two Pis run, as two windows (make start on macOS).

  make start [ARGS="..."]   build if needed, then start it in the background
  make talk / make show     the same in that mode, after stopping a running show
  make stop / restart / status / log
  python3 platform/mac_show.py start|run [--mode talk|show|play] [primary arguments]
                            (run: the same in the foreground; Ctrl-C stops it)

On the Pis platform/phase2_launcher.py starts one program each, direct to the CRT:
build/phase2_primary_drm on the Pi 5, build/phase2_secondary_drm on the Pi 3B+. Here
both programs of this project run as windows (make secondary builds the secondary on
the Mac too), the secondary on the left, the primary on the right, started the way the
Pis' launcher starts them:
  - the primary runs in a mode (platform/phase2_mode.py): --mode given here (make talk,
    make show), else display.ini's [phase2] mode (talk: the final software). It gets that
    mode's arguments from display.ini (arguments_talk = --talk; the show: --auto-restart
    12 --show), then display.ini's arguments, then anything given here (make start
    ARGS="--talk-fresh"). A choice made here is for this start only: the Pi keeps its own;
  - the talk keeps its slide and the visitor's game in RUNTIME/talk (LAB_TALK_STATE_DIR),
    so a primary that crashed comes back where it was, as on the Pi 5;
  - the show's live game: build/live_game_worker with Stockfish (display.ini stockfish,
    as on the Pi, else this Mac's copy in a chess_engine folder next to the project or
    above it: chess_engine/opponents/vendor/stockfish-17.1/stockfish);
  - the link: config/link.conf (the primary's) and ../demo_phase2_RPI3B/config/link.conf
    (the secondary's), the show settings in them included, with three settings changed for
    this Mac: the primary listens on the loopback address only and sends no beacons (the
    show never reaches a network), and both use PORT (never a development run on 45353);
  - in talk mode both previews use the video set in config/link.conf
    when that file is present;
  - the secondary's picture settings: ../demo_phase2_RPI3B/config/quality.conf, as the Pi 3B+;
  - each display's own board and output curves (config/vga.conf, curves.conf and
    curves_peer.conf on a Pi) in platform/generated/mac/primary and .../secondary: two
    windows of one project must not share one file, and tools/deploy.sh never sends
    platform/generated/ to a Pi, so curves set on the Mac never replace a CRT's.
Restarts as on the Pis: a program that crashes, or hangs (no frame for 20 s), is started
again. The primary's own quit (the talk: Ctrl+Q, then Enter; the show: Esc twice), or
closing its window, ends the show; closing the secondary's window leaves it closed while
the primary goes on (make restart brings it back).
Logs: platform/generated/launcher.log (this launcher and the primary, as on the Pi 5) and
platform/generated/secondary.log (the secondary, as the Pi 3B+'s launcher.log).
One show per Mac: its port and RUNTIME are the machine's, and so is the lock
(RUNTIME/launcher.lock), whichever project folder started it. make start refuses a second
show; make stop and status act on the show holding the lock (only through its launcher);
programs a launcher that died left running are ended by the next make start or stop.
"""
import configparser
import fcntl
import os
from pathlib import Path
import re
import shlex
import shutil
import signal
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import phase2_mode  # noqa: E402  (talk, show or play: what the primary shows, and its arguments)

GENERATED = HERE / 'generated'
STATE = GENERATED / 'mac'                   # each display's own board and curves, the link settings made here
LOG = GENERATED / 'launcher.log'
SECONDARY_LOG = GENERATED / 'secondary.log'
RUNTIME = Path('/tmp/ece453-mac-show')      # this Mac's show: lock, programs, live game sessions, statistics
LOCK = RUNTIME / 'launcher.lock'            # held by the running launcher, which writes "pid project" into it
CHILDREN = RUNTIME / 'running'              # "role pid binary" per program it now runs (stop, status, leftovers)
SHOWS = RUNTIME / 'mode'                    # "talk (display.ini)": the running show's mode, for make status
TALK_STATE = RUNTIME / 'talk'               # the talk's slide and the visitor's game (LAB_TALK_STATE_DIR)
PORT = int(os.environ.get('LAB_MAC_PORT', '45363'))
RPI3B = ROOT.parent / 'demo_phase2_RPI3B'   # the Pi 3B+ project: its link and picture settings
WATCHDOG_SECONDS = 20
BINARIES = {'primary': ROOT / 'build' / 'phase2_primary', 'secondary': ROOT / 'build' / 'phase2_secondary'}
LOGS = {'primary': LOG, 'secondary': SECONDARY_LOG}


def say(*parts):
    print(*parts, flush=True)


def settings():
    cfg = configparser.ConfigParser()
    cfg.read(HERE / 'display.ini')
    return cfg


def find_stockfish(cfg):
    """The Pi's choice first (display.ini stockfish, relative to the project), then this Mac's own copy."""
    tail = Path('opponents/vendor/stockfish-17.1')
    candidates = [cfg.get('phase2', 'stockfish', fallback='').strip(), str(tail / 'stockfish')]
    for folder in [ROOT.parent, *list(ROOT.parents)[1:4]]:  # chess_engine next to the project or a few levels up
        candidates += [str(folder / 'chess_engine' / tail / 'stockfish'),
                       str(folder / 'chess_engine' / tail / 'stockfish-macos-m1-apple-silicon')]
    candidates += [shutil.which('stockfish') or '', '/opt/homebrew/bin/stockfish', '/usr/local/bin/stockfish']
    for item in candidates:
        if not item:
            continue
        path = Path(item) if Path(item).is_absolute() else ROOT / item
        if path.is_file() and os.access(path, os.X_OK):
            return str(path)
    return None


def link_settings(source, changes, target):
    """A copy of a Pi's link settings (later lines win) with this Mac's changes at the end."""
    text = source.read_text() if source.is_file() else ''
    target.write_text('# Made by platform/mac_show.py at every start from %s, for the show on this Mac.\n'
                      '# Edit that file (the show_* settings are read from it); these last lines are the Mac\'s.\n'
                      % source + text + '\n# ---- this Mac: both windows on this machine, the link over its loopback only\n'
                      + changes)
    return target


def environment(role, stockfish):
    env = os.environ.copy()
    for name in [n for n in env if n.startswith('CRT_')]:
        env.pop(name)  # an ordinary window: no CRT position, no adapter board encoding
    env['LAB_WINDOW_LAYOUT'] = 'pair'   # visual_lab/display.c: side by side, no overlap
    # visual_lab/output_control.c: this display's board and curves (relative: the programs run in ROOT)
    env['LAB_DISPLAY_CONFIG_DIR'] = str((STATE / role).relative_to(ROOT))
    env['LAB_STATS_FILE'] = str(RUNTIME / (role + '.stats'))
    if role == 'primary':
        if stockfish:
            env['LAB_STOCKFISH'] = stockfish
        env['LAB_LIVE_DIR'] = str(RUNTIME)
        env['LAB_LIVE_CLEANUP'] = '1'  # finished turns are removed, as on the Pis (about 22 MB each)
        env.setdefault('LAB_TALK_STATE_DIR', str(TALK_STATE))  # a restarted talk resumes (platform.md 2.8)
    else:
        quality = RPI3B / 'config' / 'quality.conf'
        if quality.is_file():
            env['LAB_QUALITY_FILE'] = str(quality)
    return env


def processes():
    """(pid, command line) of every process on this Mac."""
    listing = subprocess.run(['ps', '-axo', 'pid=,command='], capture_output=True, text=True).stdout
    out = []
    for line in listing.splitlines():
        pid, _, command = line.strip().partition(' ')
        if pid.isdigit():
            out.append((int(pid), command))
    return out


def own_workers():
    """Live game workers of this Mac's show (their session is in RUNTIME), never another run's."""
    session = '--session ' + str(RUNTIME) + '/'
    return [pid for pid, command in processes()
            if command.split() and command.split()[0].endswith('live_game_worker') and session in command]


SHOW_PROGRAM = re.compile(r'^/.*/build/phase2_(primary|secondary) .*--link-config '
                          r'.*/platform/generated/mac/(primary|secondary)_link\.conf( |$)')


def show_programs():
    """This Mac's show programs found by their command line, whichever project started them:
    a build/phase2_primary or phase2_secondary given its path in full and a link
    configuration this launcher made (never a development run, which has neither)."""
    return [pid for pid, command in processes() if SHOW_PROGRAM.match(command)]


def end_processes(pids, seconds=5):
    """SIGTERM, then SIGKILL whatever is still there after `seconds`."""
    alive = set(pids)
    for pid in list(alive):
        try:
            os.kill(pid, signal.SIGTERM)
        except OSError:
            alive.discard(pid)
    deadline = time.monotonic() + seconds
    while alive and time.monotonic() < deadline:
        time.sleep(0.1)
        for pid in list(alive):
            try:
                os.kill(pid, 0)
            except OSError:
                alive.discard(pid)
    for pid in alive:
        try:
            os.kill(pid, signal.SIGKILL)
        except OSError:
            pass


def clear_leftovers():
    """Only while no live launcher holds the lock: end what a launcher that died left running
    (its programs as recorded, or found by their command lines, then its live game workers),
    which would otherwise hold the port and windows beside a new show."""
    programs = {pid for _, pid, _ in running_children()} | set(show_programs())
    if programs:
        say('Ending the programs a launcher that stopped left running: pid %s' % ', '.join(map(str, sorted(programs))))
        end_processes(programs)
    workers = own_workers()  # they end by themselves without their program; any still here now
    if workers:
        say('Ending its live game workers: pid %s' % ', '.join(map(str, sorted(workers))))
        end_processes(workers)
    CHILDREN.unlink(missing_ok=True)
    SHOWS.unlink(missing_ok=True)


def clean_sessions():
    for stale in RUNTIME.glob('ece453-live-*'):
        shutil.rmtree(stale, ignore_errors=True)


class Program:
    def __init__(self, role, arguments, env):
        self.role, self.arguments, self.env = role, arguments, env
        self.process = None
        self.started = 0.0       # time.monotonic() of its start (restart attempts)
        self.attempts = 0
        self.restart_at = None   # a time.monotonic(): start again then
        self.closed = False      # its window was closed: it stays closed
        self.seen_mtime = None   # its statistics file's last st_mtime seen (the hang watchdog) ...
        self.seen_at = None      # ... and the time.monotonic() when it last changed

    def start(self):
        stats = Path(self.env['LAB_STATS_FILE'])
        stats.unlink(missing_ok=True)
        log = open(LOGS[self.role], 'ab', buffering=0)
        line = '+ ' + shlex.join(self.arguments)
        if self.role == 'secondary':
            log.write(('\nStarting the secondary %s\n%s\n' % (time.ctime(), line)).encode())
        say('%s: %s' % (self.role, line))
        self.process = subprocess.Popen(self.arguments, cwd=ROOT, env=self.env, stdin=subprocess.DEVNULL,
                                        stdout=log, stderr=subprocess.STDOUT)
        log.close()
        self.started = time.monotonic()
        self.restart_at = None
        self.seen_mtime = self.seen_at = None

    def stop(self):
        if self.process and self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()

    def hung(self, now):
        """No frame for WATCHDOG_SECONDS: the statistics file (rewritten every second while it
        presents frames), once this run has written it, has not changed for that long, counted
        in time.monotonic() `now` (a file's wall-clock age would count a sleep of the Mac)."""
        try:
            mtime = Path(self.env['LAB_STATS_FILE']).stat().st_mtime
        except OSError:
            return False  # not written yet by this run (its start removed the old one)
        if mtime != self.seen_mtime:
            self.seen_mtime, self.seen_at = mtime, now
            return False
        return now - self.seen_at > WATCHDOG_SECONDS

    def watch_from(self, now):
        """After a jump of the clocks (the Mac slept, or this launcher was held up): count again from now."""
        if self.seen_at is not None:
            self.seen_at = now


def clock_jump(last_wall, last_mono, wall, mono):
    """Seconds this launcher lost between two looks at the programs, or 0. On macOS
    time.monotonic() stands still while the Mac sleeps and the wall clock does not; a launcher
    that was held up sees both run on. Either way its loop of 0.5 s took far longer."""
    apart = abs((wall - last_wall) - (mono - last_mono))
    return max(apart, mono - last_mono) if apart > 2 or mono - last_mono > 5 else 0


def write_children(programs):
    lines = ['%s %d %s' % (p.role, p.process.pid, p.arguments[0]) for p in programs if p.process and p.process.poll() is None]
    CHILDREN.write_text('\n'.join(lines) + ('\n' if lines else ''))


def run(passthrough, explicit=None):
    cfg = settings()
    mode, where = phase2_mode.chosen(cfg, GENERATED, explicit)
    for role, binary in BINARIES.items():
        if not binary.is_file():
            raise ValueError('%s not built yet: run make all secondary in %s' % (binary.name, ROOT))
    for folder in (STATE / 'primary', STATE / 'secondary', RUNTIME):
        folder.mkdir(parents=True, exist_ok=True)
    try:  # mode 0700, as on the Pi 5; without it the talk only starts again at its title after a crash
        TALK_STATE.mkdir(mode=0o700, exist_ok=True)
        TALK_STATE.chmod(0o700)
    except OSError as error:
        say('Talk state folder %s: %s; after a restart the talk starts again at its title.' % (TALK_STATE, error))
    clean_sessions()
    say('Mode: %s (%s)' % (mode, where))
    SHOWS.write_text('%s (%s)\n' % (mode, where))
    stockfish = find_stockfish(cfg)
    if mode != 'talk':  # the talk never runs Stockfish: the visitor plays our own bot
        say('Stockfish: %s' % (stockfish or 'none found; the program will report it on screen'))
    primary_link = link_settings(ROOT / 'config' / 'link.conf',
                                 'bind = 127.0.0.1\ndiscovery = no\nport = %d\n' % PORT, STATE / 'primary_link.conf')
    secondary_link = link_settings(RPI3B / 'config' / 'link.conf',
                                   'master = 127.0.0.1\ndiscovery = no\nport = %d\n' % PORT, STATE / 'secondary_link.conf')
    primary_args = ([str(BINARIES['primary'])] + phase2_mode.arguments(cfg, mode)
                    + ['--link-config', str(primary_link)] + passthrough)
    secondary_args = [str(BINARIES['secondary']), '--master', '127.0.0.1', '--port', str(PORT),
                      '--link-config', str(secondary_link)]
    restart = cfg.getboolean('phase2', 'restart', fallback=True) and not os.environ.get('LAB_NO_RESTART')
    # The secondary first: it waits for the master, and the primary, started last, has the keyboard.
    secondary = Program('secondary', secondary_args, environment('secondary', stockfish))
    primary = Program('primary', primary_args, environment('primary', stockfish))
    programs = [secondary, primary]
    stopping = []
    signal.signal(signal.SIGTERM, lambda *_: stopping.append('make stop'))
    signal.signal(signal.SIGINT, lambda *_: stopping.append('Ctrl-C'))
    # While the show runs the display stays on and the Mac awake, as the Pis' launcher turns
    # screen blanking off; caffeinate ends by itself with this launcher.
    if shutil.which('caffeinate'):
        subprocess.Popen(['caffeinate', '-d', '-i', '-w', str(os.getpid())], stdin=subprocess.DEVNULL,
                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        secondary.start()
        time.sleep(1.0)
        primary.start()
        write_children(programs)
        last_wall, last_mono = time.time(), time.monotonic()
        while not stopping:
            time.sleep(0.5)
            wall, now = time.time(), time.monotonic()
            lost = clock_jump(last_wall, last_mono, wall, now)
            last_wall, last_mono = wall, now
            if lost:  # nothing could present frames meanwhile: not a hang
                say('%.0f s passed without this launcher (the Mac slept?); the hang watchdog counts from now.' % lost)
                for p in programs:
                    p.watch_from(now)
            for p in programs:
                if p.closed:
                    continue
                if p.restart_at is not None:
                    if now >= p.restart_at:
                        p.start()
                        write_children(programs)
                    continue
                code = p.process.poll()
                if code is None and p.hung(now):
                    say('%s presented no frame for %d s; stopping it so that it is restarted.' % (p.role, WATCHDOG_SECONDS))
                    p.stop()
                    code = 1
                if code is None:
                    continue
                if code == 0 and p.role == 'primary':
                    stopping.append('the primary ended (its own quit, or its window was closed)')
                    break
                if code == 0:
                    say('The secondary window was closed; it stays closed (make restart brings it back).')
                    p.closed = True
                    continue
                if not restart:
                    say('%s exited with code %d; restarts are off (display.ini restart).' % (p.role, code))
                    if p.role == 'primary':
                        stopping.append('the primary failed')
                    p.closed = True
                    continue
                p.attempts = p.attempts + 1 if now - p.started < 30 else 1
                if p.attempts > 5:
                    say('%s keeps failing; giving up on it. See its log.' % p.role)
                    if p.role == 'primary':
                        stopping.append('the primary keeps failing')
                    p.closed = True
                    continue
                say('%s exited with code %d; restarting in 2 s (attempt %d).' % (p.role, code, p.attempts))
                p.restart_at = now + 2
            write_children(programs)
        say('Stopping the show on this Mac: %s.' % stopping[0])
    finally:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
        for p in (primary, secondary):
            p.stop()
        for pid in own_workers():  # they end by themselves without their program; just in case
            try:
                os.kill(pid, signal.SIGTERM)
            except OSError:
                pass
        clean_sessions()
        CHILDREN.unlink(missing_ok=True)
        SHOWS.unlink(missing_ok=True)
        say('Stopped.')
    return 0


def lock_holder():
    """(pid, project folder) of the launcher holding this Mac's lock, or None."""
    if not LOCK.exists():
        return None
    with LOCK.open('a+') as handle:
        try:
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            handle.seek(0)
            words = handle.read().split(None, 1)
            return (int(words[0]) if words and words[0].isdigit() else -1,
                    words[1].strip() if len(words) > 1 else '?')
        fcntl.flock(handle, fcntl.LOCK_UN)
        return None


def describe(holder):
    pid, project = holder
    return 'launcher pid %d%s' % (pid, '' if project == str(ROOT) else ', started from ' + project)


def start(passthrough, explicit=None):
    holder = lock_holder()
    if holder:
        say('Already running on this Mac (%s). Use: make restart' % describe(holder))
        return 0
    clear_leftovers()  # what a launcher that died left would hold the port and windows beside the new show
    GENERATED.mkdir(exist_ok=True)
    mode = [] if explicit is None else ['--mode', explicit]
    subprocess.Popen([sys.executable, str(Path(__file__).resolve()), 'run'] + mode + passthrough, cwd=ROOT,
                     stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                     start_new_session=True)
    # Started once the launcher holds its lock and both programs run (a launcher that fails
    # at once, e.g. without a build, releases the lock again).
    for _ in range(80):
        time.sleep(0.1)
        if lock_holder() and len(running_children()) == 2:
            say('Started on this Mac: the secondary window (left) and the primary (right), linked over '
                'this Mac only. Log: make log   Stop: make stop')
            say('shows: ' + running_mode())
            return 0
    if lock_holder():
        say('The launcher is running but the programs are not up yet. See: make status, make log')
        return 0
    say('The show did not start. The end of its log:')
    show_log(12, 0)
    return 1


def running_children():
    """(role, pid, command) of the programs the show's launcher recorded, while each pid is
    still that program (its command line begins with the recorded binary, not a reused pid)."""
    try:
        rows = [line.split(None, 2) for line in CHILDREN.read_text().splitlines() if line.strip()]
    except OSError:
        return []
    out = []
    for row in rows:
        if len(row) != 3 or not row[1].isdigit():
            continue
        role, pid, binary = row
        try:
            command = subprocess.run(['ps', '-o', 'command=', '-p', pid], capture_output=True, text=True).stdout.strip()
        except OSError:
            command = ''
        if command.startswith(binary.strip()):
            out.append((role, int(pid), command))
    return out


def stop():
    """The show holding this Mac's lock, whichever project started it, through its launcher
    (which ends its own programs); only when no live launcher holds the lock (any more) is
    anything a launcher that died left running ended directly."""
    holder = lock_holder()
    if holder and holder[0] > 0:
        pid = holder[0]
        if holder[1] != str(ROOT):
            say('Stopping the show started from %s.' % holder[1])
        try:
            os.kill(pid, signal.SIGTERM)
        except OSError:
            pass
        for _ in range(100):
            if not lock_holder():
                break
            time.sleep(0.1)
        else:
            say('The launcher did not stop; ending it and its programs.')
            try:
                os.kill(pid, signal.SIGKILL)
            except OSError:
                pass
            for _ in range(20):
                if not lock_holder():
                    break
                time.sleep(0.1)
    if not lock_holder():
        clear_leftovers()
    say('Stopped.')
    return 0


def running_mode():
    """The running show's mode and where it was chosen, as its launcher wrote it ("talk (display.ini)")."""
    try:
        return SHOWS.read_text().strip() or '?'
    except OSError:
        return 'not recorded by its launcher'


def status():
    holder = lock_holder()
    say('launcher running, ' + describe(holder) if holder else 'Not running.')
    if holder:
        say('shows: ' + running_mode())
    else:
        left = sorted({pid for _, pid, _ in running_children()} | set(show_programs()))
        if left:
            say('left running by a launcher that stopped: pid %s (make stop or make start ends them)' % ', '.join(map(str, left)))
        say('make start shows: %s (%s)' % phase2_mode.chosen(settings(), GENERATED))
    for role, pid, _ in running_children():
        elapsed = subprocess.run(['ps', '-o', 'etime=', '-p', str(pid)], capture_output=True, text=True).stdout.strip()
        line = '%-9s pid %-6d up %s' % (role, pid, elapsed)
        try:
            last = (RUNTIME / (role + '.stats')).read_text().strip().splitlines()[-1].split()
            seconds, frames, worst = float(last[1]), int(last[2]), float(last[5])
            note = dict(item.split('=', 1) for item in last[10:] if '=' in item)
            line += '  %.1f fps, worst frame %.0f ms, phase %s' % (frames / seconds if seconds else 0, worst, last[9])
            if 'link' in note:
                line += ', link %s' % note['link']
            if note.get('show', 'none') != 'none':
                line += ', interlude %s at %s s' % (note['show'], note.get('video_time', '?'))
            if note.get('mode') == 'talk':  # the talk loop's keys (visual_lab/tree3d/talk_loop.inc)
                line += ', slide %s/%s %s' % (note.get('slide_n', '?'), note.get('slides', '?'), note.get('slide', '?'))
        except (OSError, IndexError, ValueError):
            pass
        say(line)
    workers = own_workers()
    if workers:
        say('live game worker pid %s' % ', '.join(map(str, workers)))
    return 0


def window_numbers():
    """{pid: window number} of the ordinary windows now on screen (CoreGraphics through ctypes)."""
    import ctypes
    cg = ctypes.CDLL('/System/Library/Frameworks/CoreGraphics.framework/CoreGraphics')
    cf = ctypes.CDLL('/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation')
    cg.CGWindowListCopyWindowInfo.restype = ctypes.c_void_p
    cg.CGWindowListCopyWindowInfo.argtypes = [ctypes.c_uint32, ctypes.c_uint32]
    cf.CFArrayGetCount.restype = ctypes.c_long
    cf.CFArrayGetCount.argtypes = [ctypes.c_void_p]
    cf.CFArrayGetValueAtIndex.restype = ctypes.c_void_p
    cf.CFArrayGetValueAtIndex.argtypes = [ctypes.c_void_p, ctypes.c_long]
    cf.CFDictionaryGetValue.restype = ctypes.c_void_p
    cf.CFDictionaryGetValue.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    cf.CFNumberGetValue.restype = ctypes.c_bool
    cf.CFNumberGetValue.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p]
    cf.CFRelease.argtypes = [ctypes.c_void_p]
    keys = {name: ctypes.c_void_p.in_dll(cg, name) for name in ('kCGWindowOwnerPID', 'kCGWindowNumber', 'kCGWindowLayer')}

    def number(entry, name):
        value = ctypes.c_int(0)
        ref = cf.CFDictionaryGetValue(entry, keys[name])
        return value.value if ref and cf.CFNumberGetValue(ref, 9, ctypes.byref(value)) else None  # kCFNumberIntType

    found = {}
    windows = cg.CGWindowListCopyWindowInfo(1 | 16, 0)  # on screen only, no desktop elements; all windows
    try:
        for i in range(cf.CFArrayGetCount(windows) if windows else 0):
            entry = cf.CFArrayGetValueAtIndex(windows, i)
            if number(entry, 'kCGWindowLayer') == 0:
                found.setdefault(number(entry, 'kCGWindowOwnerPID'), number(entry, 'kCGWindowNumber'))
    finally:
        if windows:
            cf.CFRelease(windows)
    return found


def capture():
    """make capture: what each window of the running show shows now, as PNGs (the Mac's screencapture)."""
    children = running_children()
    if not children:
        say('Not running.')
        return 1
    numbers = window_numbers()
    STATE.mkdir(parents=True, exist_ok=True)
    for role, pid, _ in children:
        target = STATE / ('capture_%s.png' % role)
        if pid not in numbers:
            say('%s: its window is not on screen (hidden or minimised)' % role)
            continue
        done = subprocess.run(['screencapture', '-x', '-o', '-l', str(numbers[pid]), str(target)]).returncode == 0
        say('%s: %s' % (role, target.relative_to(ROOT) if done and target.is_file() else 'capture failed'))
    return 0


def show_log(primary_lines=30, secondary_lines=12):
    for path, count in ((LOG, primary_lines), (SECONDARY_LOG, secondary_lines)):
        if count <= 0:
            continue
        say('==== %s (last %d lines)' % (path.relative_to(ROOT), count))
        try:
            lines = path.read_text(errors='replace').splitlines()
        except OSError:
            say('(none yet)')
            continue
        for line in lines[-count:]:
            say(line)
    return 0


def split_mode(args):
    """(--mode's word or None, the other arguments): the mode is this launcher's, the rest the primary's.
    A word that is not a mode stops here (ValueError), before anything starts."""
    if '--mode' not in args:
        return None, args
    i = args.index('--mode')
    if i + 1 == len(args):
        raise ValueError('--mode needs a mode: talk, show or play')
    return phase2_mode.check(args[i + 1], '--mode'), args[:i] + args[i + 2:]


def main():
    command = sys.argv[1] if len(sys.argv) > 1 else 'status'
    if sys.platform != 'darwin':
        sys.exit('platform/mac_show.py is for the Mac; on a Pi use make start (platform/phase2_launcher.py).')
    try:
        explicit, rest = split_mode(sys.argv[2:])
    except ValueError as error:
        sys.exit('mac_show.py: %s' % error)
    if command == 'start':
        return start(rest, explicit)
    if command == 'stop':
        return stop()
    if command == 'status':
        return status()
    if command == 'log':
        return show_log()
    if command == 'capture':
        return capture()
    if command != 'run':
        sys.exit('usage: mac_show.py start|run|stop|status|log|capture [--mode talk|show|play] [primary arguments]')
    GENERATED.mkdir(exist_ok=True)
    STATE.mkdir(exist_ok=True)
    RUNTIME.mkdir(parents=True, exist_ok=True)
    with LOCK.open('a+') as lock:  # this Mac's lock, whichever project folder runs the show
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            holder = lock_holder()
            sys.exit('The show is already running on this Mac (%s): make restart' % (describe(holder) if holder else 'launcher'))
        lock.seek(0)
        lock.truncate()
        lock.write('%d %s\n' % (os.getpid(), ROOT))  # make stop ends exactly this process
        lock.flush()
        with LOG.open('a', buffering=1) as log:
            if not sys.stdout.isatty():
                os.dup2(log.fileno(), 1)
                os.dup2(log.fileno(), 2)
            say('\nStarting phase 2 on this Mac', time.ctime())
            try:
                return run(rest, explicit)
            except (OSError, ValueError, subprocess.SubprocessError) as error:
                say('Phase 2 launch failed:', error)
                return 1


if __name__ == '__main__':
    sys.exit(main())
