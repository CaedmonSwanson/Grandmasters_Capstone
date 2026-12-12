#!/usr/bin/env python3
"""Start the ECE453 phase 2 presentation fullscreen on this Pi's CRT.

Two ways to reach the CRT (display.ini [phase2] backend):
  drm  direct to display: build/*_drm owns the display controller (DRM/KMS),
       no X, no compositor. The X desktop is stopped first if it is running.
       The program applies the adapter board's colour encoding itself: on the
       Pi 5 its last pass packs RGB666 into the RGB888 bus; on the Pi 3B+ it
       loads the controller's colour table that reverses each channel's bits.
       This is how the systemd service (make show-mode) runs the show.
  x11  a fullscreen window in the X desktop, as before: this reuses the display
       tooling that already drives the GPIO-VGA adapter (crtctl.py,
       dac_gamma.py and, on the Pi 5, the desktop colour encoder).
Inside the desktop session itself (its autostart) the desktop is what is
wanted, so there "drm" falls back to x11 unless --backend drm is given.

What the Pi 5's program shows is its mode (platform/phase2_mode.py): talk (the
final software), show (the earlier show) or play (the earlier play mode), from
--mode, else the choice of make talk / make show / make play, else display.ini.
Each mode has its own arguments in display.ini. A primary that is restarted
after a crash keeps the talk's slide and the visitor's game in a folder in RAM
(LAB_TALK_STATE_DIR). The Pi 3B+'s secondary has no mode.

  python3 platform/phase2_launcher.py                  CRT, fullscreen, display.ini's backend
  python3 platform/phase2_launcher.py --backend drm    direct to display
  python3 platform/phase2_launcher.py --backend x11    in the X desktop
  python3 platform/phase2_launcher.py --mode show      this start in another mode (talk, show, play)
  python3 platform/phase2_launcher.py --preview        ordinary window (HDMI/desktop)
Any other arguments are passed to the program. Settings: platform/display.ini.
"""
import ctypes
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
import crtctl  # noqa: E402  (the same module the working CRT demo uses)
import phase2_mode  # noqa: E402  (talk, show or play: what the primary shows)


def attach_providers():
    """Pi 5: the RP1 DPI output is a separate provider that must be attached."""
    text = crtctl.command(['xrandr', '--listproviders'], capture=True).stdout
    providers = [(p, int(cap, 16)) for p, cap in re.findall(r'id: (0x[0-9a-fA-F]+) cap: (0x[0-9a-fA-F]+)', text)]
    source = next((p for p, cap in providers if cap & 1), None)
    if source:
        for provider, cap in providers:
            if provider != source and cap & 2:
                crtctl.command(['xrandr', '--setprovideroutputsource', provider, source], check=False)


def encoder_active():
    """True when the desktop compositor is packing the DPI output for the PCB."""
    try:
        x = ctypes.CDLL('libX11.so.6')
    except OSError:
        return False
    x.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x.XOpenDisplay.restype = ctypes.c_void_p
    x.XDefaultScreen.argtypes = [ctypes.c_void_p]
    x.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    x.XInternAtom.restype = ctypes.c_ulong
    x.XGetSelectionOwner.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x.XGetSelectionOwner.restype = ctypes.c_ulong
    x.XGetWindowProperty.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_long,
                                    ctypes.c_long, ctypes.c_int, ctypes.c_ulong, ctypes.POINTER(ctypes.c_ulong),
                                    ctypes.POINTER(ctypes.c_int), ctypes.POINTER(ctypes.c_ulong),
                                    ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_void_p)]
    x.XFree.argtypes = [ctypes.c_void_p]
    x.XCloseDisplay.argtypes = [ctypes.c_void_p]
    display = x.XOpenDisplay(None)
    if not display:
        return False
    data = ctypes.c_void_p()
    try:
        selection = x.XInternAtom(display, f'_NET_WM_CM_S{x.XDefaultScreen(display)}'.encode(), 0)
        owner = x.XGetSelectionOwner(display, selection)
        marker = x.XInternAtom(display, b'_ECE453_PACKED_RGB666', 1)
        if not owner or not marker:
            return False
        kind, count, remaining = ctypes.c_ulong(), ctypes.c_ulong(), ctypes.c_ulong()
        fmt = ctypes.c_int()
        result = x.XGetWindowProperty(display, owner, marker, 0, 1, 0, 6, ctypes.byref(kind), ctypes.byref(fmt),
                                     ctypes.byref(count), ctypes.byref(remaining), ctypes.byref(data))
        return (result == 0 and kind.value == 6 and fmt.value == 32 and count.value == 1
                and bool(data.value) and ctypes.cast(data, ctypes.POINTER(ctypes.c_ulong))[0] == 1)
    finally:
        if data.value:
            x.XFree(data)
        x.XCloseDisplay(display)


def ensure_encoder(cfg):
    """Use the already installed desktop encoder; start it if it is not running."""
    if encoder_active():
        return True
    script = cfg.get('phase2', 'compositor', fallback='').strip()
    if script and Path(script).is_file():
        print('Starting the desktop colour encoder:', script, flush=True)
        subprocess.Popen([sys.executable, script], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL, start_new_session=True)
        for _ in range(100):
            if encoder_active():
                return True
            time.sleep(.1)
    return False


def stop_encoder(cfg):
    """Stop the desktop colour encoder for one run (LAB_COMPOSITOR=off only).

    Without it the program packs its own output and its window is not
    composited, which is how the cost of the compositor is measured. main()
    starts the encoder again as soon as the program has exited."""
    script = cfg.get('phase2', 'compositor', fallback='').strip()
    if not script:
        return False
    for entry in Path('/proc').iterdir():
        if not entry.name.isdigit():
            continue
        try:
            argv = (entry / 'cmdline').read_bytes().split(b'\0')
        except OSError:
            continue
        # Exactly the supervisor: "python3 <script>", never a command that merely mentions it.
        if len(argv) > 1 and argv[1].decode(errors='replace') == script and b'python' in argv[0]:
            print('Stopping the desktop colour encoder for this run, pid', entry.name, flush=True)
            try:
                os.kill(int(entry.name), signal.SIGTERM)
            except OSError:
                pass
    for _ in range(100):
        if not encoder_active():
            return True
        time.sleep(.1)
    return False


def find_stockfish(cfg):
    candidates = [cfg.get('phase2', 'stockfish', fallback='').strip(),
                  'opponents/vendor/stockfish-17.1/stockfish',
                  shutil.which('stockfish') or '', '/usr/games/stockfish']
    for item in candidates:
        if not item:
            continue
        path = Path(item) if Path(item).is_absolute() else ROOT / item
        if path.is_file() and os.access(path, os.X_OK):
            return str(path)
    return None


def choose_backend(cfg, explicit):
    """drm or x11 (see the module notes)."""
    if explicit:
        return explicit
    configured = cfg.get('phase2', 'backend', fallback='x11').strip()
    if configured not in ('drm', 'x11'):
        raise ValueError('phase2.backend must be drm or x11.')
    if configured == 'drm' and (os.environ.get('XDG_SESSION_TYPE') == 'x11' or os.environ.get('DESKTOP_SESSION')):
        print('Started inside the desktop session: showing it in the X desktop (backend x11).', flush=True)
        return 'x11'
    return configured


def x_running():
    return subprocess.run(['pgrep', '-x', 'Xorg'], stdout=subprocess.DEVNULL).returncode == 0


def free_display():
    """Direct to display needs the display controller to itself: stop the X desktop."""
    active = subprocess.run(['systemctl', 'is-active', '--quiet', 'lightdm']).returncode == 0
    if active:
        print('Stopping the X desktop (lightdm) so the program can own the display.', flush=True)
        subprocess.run(['sudo', '-n', 'systemctl', 'stop', 'lightdm'], check=False)
    for _ in range(100):
        if not x_running():
            return
        time.sleep(.1)
    raise ValueError('The X server still holds the display; stop it first (sudo systemctl stop lightdm).')


GOVERNORS = '/sys/devices/system/cpu/cpu*/cpufreq/scaling_governor'


def performance_governor():
    """The show runs with the CPU governor at "performance" on every core (with
    "ondemand" the Pi 3B+'s render thread measured 30-45 % slower). The service sets
    it as root before starting this launcher; run any other way (tools/bench.sh,
    by hand) the launcher sets it with sudo -n. Returns what to restore."""
    paths = sorted(Path('/sys/devices/system/cpu').glob('cpu[0-9]*/cpufreq/scaling_governor'))
    try:
        before = {str(path): path.read_text().strip() for path in paths}
    except OSError:
        return {}
    if not before or all(value == 'performance' for value in before.values()):
        return {}
    done = subprocess.run(['sudo', '-n', 'sh', '-c', 'for g in %s; do echo performance > "$g"; done' % GOVERNORS],
                          stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0
    print('CPU governor: performance on %d cores%s' % (len(before), '' if done else ' could NOT be set (sudo)'), flush=True)
    return before if done else {}


def restore_governor(before):
    for value in sorted(set(before.values())):
        targets = ' '.join(path for path, old in before.items() if old == value)
        subprocess.run(['sudo', '-n', 'sh', '-c', 'for g in %s; do echo %s > "$g"; done' % (targets, value)],
                       stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def drm_environment(cfg, env, preview):
    """What the direct-to-display program needs: its device and the board's colour encoding."""
    import kms
    device = cfg.get('phase2', 'drm_device', fallback='auto').strip()
    if device in ('', 'auto'):
        device = kms.find_card()
        if not device:
            raise ValueError('No connected DPI output on any /dev/dri/card*: check the boot overlay (make doctor).')
    env['RAYLIB_DRM_DEVICE'] = device
    for name in ('DISPLAY', 'WAYLAND_DISPLAY', 'XAUTHORITY'):
        env.pop(name, None)
    correction = cfg.get('display', 'dac_correction', fallback='output_lut')
    reverse = cfg.getboolean('display', 'reverse_dac_bits', fallback=False)
    repack = cfg.get('display', 'pixel_mapping', fallback='native') == 'packed666_via_rgb888'
    # The same rules as the X path (crtctl.x11_dac_gamma and the desktop encoder):
    #   output_lut  the controller's colour table reverses the bits, the program renders ordinary RGB
    #   shader      the program's last pass reverses them, the table is reset to identity
    #   desktop     there is no desktop compositor: the program's last pass packs, table identity
    env['CRT_KMS_LUT'] = 'reverse6' if (correction == 'output_lut' and reverse) else 'identity'
    env['CRT_REVERSE_DAC_BITS'] = str(int(correction == 'shader' and reverse))
    env['CRT_REPACK_RGB888'] = str(int(repack))
    env['CRT_PACK_ALPHA'] = '1'  # the canvas over black, as the X window showed it (colour times alpha)
    if preview:
        raise ValueError('--preview needs the X desktop (backend x11).')
    print('Direct to display on %s: colour table %s, %s' % (
        device, env['CRT_KMS_LUT'], 'program packs RGB666 into RGB888' if repack else 'no packing'), flush=True)


def choose_mode(cfg, role, explicit):
    """The primary's mode (phase2_mode.py), with one log line that says where it was chosen. None
    for the secondary, which shows what the primary sends: a --mode given to it is only checked."""
    if role != 'primary':
        if explicit is not None:
            phase2_mode.check(explicit, '--mode')
            print('Mode: --mode is for the primary; the secondary shows what the primary sends.', flush=True)
        return None
    mode, where = phase2_mode.chosen(cfg, HERE / 'generated', explicit)
    print('Mode: %s (%s)' % (mode, where), flush=True)
    return mode


def talk_state_folder(env, base=None):
    """LAB_TALK_STATE_DIR for a primary that is restarted after a crash or a hang: the talk keeps
    its slide (talk.state) and the visitor's game (game.state) there and resumes from them. In RAM
    (base: /dev/shm), because the render thread writes them and a write to the SD card can stall a
    frame; named after this project folder, so a lane's copy on the Pi never hands its test game to
    the real show; mode 0700. It outlives a restart of the program, not a power cut. A caller's own
    value stands (a test run; an empty one: nothing is kept)."""
    if 'LAB_TALK_STATE_DIR' in env:
        return
    if base is None:
        base = Path('/dev/shm') if Path('/dev/shm').is_dir() else Path('/tmp')
    folder = Path(base) / ('ece453-talk-' + ROOT.name)
    env['LAB_TALK_STATE_DIR'] = str(folder)
    try:
        folder.mkdir(mode=0o700, exist_ok=True)
        folder.chmod(0o700)
        print('Talk state folder: %s' % folder, flush=True)
    except OSError as error:
        print('Talk state folder %s: %s; after a restart the talk starts again at its title.' % (folder, error),
              flush=True)


def warn_lingering():
    """Without lingering, systemd-logind deletes this user's files in /dev/shm (the talk's saved
    slide and game, the live game's sessions, the statistics) when the last login ends."""
    if phase2_mode.lingering() == 'no':
        print('Lingering is off for this user: logind removes its /dev/shm files (the talk\'s saved slide '
              'and game) when the last login ends. make show-mode turns it on.', flush=True)


def options(args):
    """(preview, backend, mode, passthrough): --preview, --backend drm|x11 and --mode NAME are this
    launcher's (None where not given); every other argument is passed to the program."""
    preview = '--preview' in args
    backend = mode = None
    passthrough = []
    i = 0
    while i < len(args):
        if args[i] == '--preview':
            pass
        elif args[i] == '--backend' and i + 1 < len(args) and args[i + 1] in ('drm', 'x11'):
            backend = args[i + 1]
            i += 1
        elif args[i] == '--mode':
            if i + 1 == len(args):
                raise ValueError('--mode needs a mode: talk, show or play')
            mode = args[i + 1]
            i += 1
        else:
            passthrough.append(args[i])
        i += 1
    return preview, backend, mode, passthrough


def main():
    preview, explicit, mode_word, passthrough = options(sys.argv[1:])
    cfg = crtctl.settings(HERE / 'display.ini')
    role = cfg.get('phase2', 'role', fallback='primary')
    if role not in ('primary', 'secondary'):
        raise ValueError('phase2.role must be primary or secondary.')
    mode = choose_mode(cfg, role, mode_word)
    backend = 'x11' if preview else choose_backend(cfg, explicit)
    binary = ROOT / 'build' / (('phase2_primary' if role == 'primary' else 'phase2_secondary') + ('_drm' if backend == 'drm' else ''))
    if not binary.is_file():
        raise ValueError('Program not built yet: run make in ' + str(ROOT))
    if backend == 'drm':
        return main_drm(cfg, role, mode, binary, passthrough)
    stockfish = prefetch_stockfish(cfg, role, mode)
    values, actual, modeline = crtctl.timing(cfg)
    env = os.environ.copy()
    correction = cfg.get('display', 'dac_correction', fallback='output_lut')
    # LAB_COMPOSITOR=off: this run only, without the desktop colour encoder.
    bypass = (not preview and role == 'primary' and correction == 'desktop'
              and os.environ.get('LAB_COMPOSITOR', '') == 'off')
    if not preview:
        if not env.get('DISPLAY') or env.get('WAYLAND_DISPLAY'):
            raise ValueError('Run from the local X11 desktop, or use --preview for an ordinary window.')
        if not crtctl.bus_matches(cfg):
            raise ValueError('The DPI bus format in display.ini is not active; check the boot overlay and reboot.')
        attach_providers()
        last = None
        for _ in range(15):
            try:
                x, y = crtctl.x11_output(cfg, modeline)
                break
            except (ValueError, subprocess.SubprocessError) as error:
                last = error
                time.sleep(1)
        else:
            raise ValueError('CRT layout could not be activated: ' + str(last))
        crtctl.x11_dac_gamma(cfg)
        if bypass:
            bypass = stop_encoder(cfg)
            if bypass:
                # Stopped by "make stop" or a time limit as well: the encoder must come back.
                signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
                # The program multiplies by alpha, as showing the composited window did.
                env['CRT_PACK_ALPHA'] = '1'
            else:
                print('Desktop colour encoder could not be stopped; running with it.', flush=True)
        if correction == 'desktop' and not bypass and not ensure_encoder(cfg):
            print('Desktop colour encoder is not running; the program packs its own output instead.', flush=True)
        for args in (['xset', 's', 'off'], ['xset', 's', 'noblank'], ['xset', '-dpms']):
            crtctl.command(args, check=False)
        env.update(CRT_X=str(x), CRT_Y=str(y), CRT_FULLSCREEN='1')
    # Same rules as crtctl.run_app: on native X11 the output LUT (Pi 3B+) or the
    # desktop encoder (Pi 5) corrects colour, so the program does not reverse
    # bits itself unless display.ini asks for the shader path.
    env.update(CRT_WIDTH=cfg.get('display', 'width'), CRT_HEIGHT=cfg.get('display', 'height'),
               CRT_REVERSE_DAC_BITS=str(int(not preview and correction == 'shader'
                                           and cfg.getboolean('display', 'reverse_dac_bits', fallback=False))),
               CRT_REPACK_RGB888=str(int(not preview and cfg.get('display', 'pixel_mapping', fallback='native')
                                        == 'packed666_via_rgb888')))
    program_environment(cfg, role, env, stockfish, mode)
    arguments = [str(binary)] + phase2_mode.arguments(cfg, mode) + passthrough
    # LAB_NO_RESTART: for measurements (tools/bench.sh), where a crash must simply end the run.
    restart = cfg.getboolean('phase2', 'restart', fallback=False) and not preview and not os.environ.get('LAB_NO_RESTART')
    if role == 'primary' and restart:
        talk_state_folder(env)
    try:
        return run(cfg, arguments, env, preview, restart)
    finally:
        if bypass and not ensure_encoder(cfg):
            print('Desktop colour encoder did not come back; the next start will try again.', flush=True)


def main_drm(cfg, role, mode, binary, passthrough):
    """Direct to display: no X step at all."""
    warn_lingering()
    stockfish = prefetch_stockfish(cfg, role, mode)
    free_display()
    env = os.environ.copy()
    drm_environment(cfg, env, False)
    env.update(CRT_WIDTH=cfg.get('display', 'width'), CRT_HEIGHT=cfg.get('display', 'height'))
    program_environment(cfg, role, env, stockfish, mode)
    arguments = [str(binary)] + phase2_mode.arguments(cfg, mode) + passthrough
    restart = cfg.getboolean('phase2', 'restart', fallback=False) and not os.environ.get('LAB_NO_RESTART')
    if role == 'primary' and restart:
        talk_state_folder(env)
    governors = performance_governor()
    # Stopped by "make stop", systemd or a time limit: the governor must still come back.
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    try:
        return run(cfg, arguments, env, False, restart, drm=True, role=role)
    finally:
        restore_governor(governors)


def prefetch_stockfish(cfg, role, mode):
    stockfish = find_stockfish(cfg) if role == 'primary' else None
    if stockfish and mode != 'talk':
        # Stockfish embeds its 75 MiB network, and a cold start from the SD card
        # took 6.7 s on this Pi (0.5 s once cached). Start reading it now, in the
        # background, so it is in memory by the time the engine worker runs it.
        # The talk never runs it (the visitor plays our own bot): no reading there.
        subprocess.Popen(['cat', stockfish], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=subprocess.DEVNULL)
    return stockfish


def program_environment(cfg, role, env, stockfish, mode):
    """Settings both backends pass the program: frame rate, Mesa, CPUs, engine, scratch files."""
    env['CRT_RENDER_FPS'] = cfg.get('phase2', 'fps', fallback=str(round(cfg.getfloat('display', 'refresh_hz'))))
    gl = cfg.get('phase2', 'mesa_gl_version', fallback='').strip()
    if gl:
        # The Pi 5 driver offers OpenGL 3.1; the presentation's shaders are GLSL 3.30.
        env['MESA_GL_VERSION_OVERRIDE'] = gl
        env['MESA_GLSL_VERSION_OVERRIDE'] = cfg.get('phase2', 'mesa_glsl_version', fallback='330').strip()
    for key, variable in (('render_cpus', 'LAB_RENDER_CPUS'), ('worker_cpus', 'LAB_WORKER_CPUS')):
        value = cfg.get('phase2', key, fallback='').strip()
        if value:
            env[variable] = value
    if role == 'primary':
        if stockfish:
            env['LAB_STOCKFISH'] = stockfish
        elif mode != 'talk':  # the talk does not need it
            print('No Stockfish executable found; the program will report it on screen.', flush=True)
        if Path('/dev/shm').is_dir():
            # Search recordings are large and rewritten every turn: keep them in RAM.
            env.setdefault('LAB_LIVE_DIR', '/dev/shm')
            env.setdefault('LAB_LIVE_CLEANUP', '1')
            for stale in Path('/dev/shm').glob('ece453-live-*'):
                shutil.rmtree(stale, ignore_errors=True)
            for stale in Path('/dev/shm').glob('ece453-tree-*'):
                stale.unlink(missing_ok=True)


WATCHDOG_SECONDS = 20


def supervised(arguments, env, role):
    """Run the program and stop it if it hangs; its exit code (non-zero after a hang).

    A program that keeps running but stops presenting frames (a stuck GPU, page
    flips that never complete) is not a crash, so nothing would restart it and
    the CRT would freeze. While it presents frames it rewrites its statistics
    file once a second (visual_lab/tree3d/profile.c). Once this run has written
    it, WATCHDOG_SECONDS without an update means the program is hung.
    """
    stats = Path(os.environ.get('LAB_STATS_FILE') or '/dev/shm/ece453-crt-%s.stats' % role)
    print('+ ' + shlex.join(map(str, arguments)), flush=True)
    started = time.time()
    process = subprocess.Popen(list(map(str, arguments)), cwd=ROOT, env=env, stdin=subprocess.DEVNULL)
    try:
        while True:
            try:
                return process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                pass
            try:
                written = stats.stat().st_mtime
            except OSError:
                continue
            if written > started and time.time() - written > WATCHDOG_SECONDS:
                print('Program presented no frame for %d s; stopping it so that it is restarted.' % WATCHDOG_SECONDS,
                      flush=True)
                process.terminate()
                try:
                    code = process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    code = process.wait()
                return code or 1
    finally:
        if process.poll() is None:  # the launcher itself is being stopped
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()


SERVICE = 'ece453-phase2.service'


def stop_service():
    """The program quit from its own keyboard (the talk: Ctrl+Q, then Enter; the show and
    play mode: Esc, on the Pi 5 twice): it stays off.

    The service has Restart=always (crashes come back by themselves), which would
    otherwise start the program again 3 s later. A stop requested now is final: systemd
    ends this launcher (SIGTERM, exit 143) and leaves it off until make start or a boot.
    """
    print('Quit from the keyboard: stopping %s (make start runs it again).' % SERVICE, flush=True)
    result = subprocess.run(['sudo', '-n', 'systemctl', 'stop', '--no-block', SERVICE], stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
    if result.returncode != 0:
        print('Could not stop the service (%s); systemd will start the show again.' % result.stderr.strip(), flush=True)
        return
    time.sleep(20)  # systemd stops this launcher meanwhile


def run(cfg, arguments, env, preview, restart, drm=False, role=None):
    attempts = 0
    while True:
        started = time.monotonic()
        # No terminal input: the program reads the keyboard itself (evdev, or X).
        if drm and restart and role:
            code = supervised(arguments, env, role)  # the unattended show: with a hang watchdog
            if code == 0 and os.environ.get('INVOCATION_ID'):  # under systemd: Esc means off
                stop_service()
        else:
            code = crtctl.command(arguments, cwd=ROOT, env=env, check=False, stdin=subprocess.DEVNULL).returncode
        if not preview and not drm:
            try:
                crtctl.x11_dac_gamma(cfg)  # a mode change can reset the output LUT
            except (ValueError, OSError, subprocess.SubprocessError) as error:
                print('Colour correction could not be reasserted:', error, flush=True)
        # Escape / window close exit with 0; anything else is a crash worth one more try.
        if code == 0 or not restart:
            return code
        attempts = attempts + 1 if time.monotonic() - started < 30 else 1
        if attempts > 5:
            print('Program keeps failing; giving up. See the log above.', flush=True)
            # Do not leave the CRT on a bare desktop: hand it to the configured
            # fallback (on the Pi 5, the earlier working CRT demo).
            fallback = cfg.get('phase2', 'fallback', fallback='').strip()
            if fallback and Path(fallback).is_file() and not drm:
                print('Starting the fallback instead:', fallback, flush=True)
                os.execv(sys.executable, [sys.executable, fallback])
            return code
        print('Program exited with code %d; restarting in 2 s (attempt %d).' % (code, attempts), flush=True)
        time.sleep(2)


if __name__ == '__main__':
    logs = HERE / 'generated'
    logs.mkdir(exist_ok=True)
    with (logs / 'launcher.lock').open('w') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            sys.exit('The phase 2 launcher is already running')
        lock.write(str(os.getpid()))  # "make stop" stops exactly this process
        lock.flush()
        with (logs / 'launcher.log').open('a', buffering=1) as log:
            os.dup2(log.fileno(), 1)
            os.dup2(log.fileno(), 2)
            print('\nStarting phase 2', time.ctime(), flush=True)
            try:
                sys.exit(main())
            except (OSError, ValueError, subprocess.SubprocessError) as error:
                print('Phase 2 launch failed:', error, flush=True)
                sys.exit(1)
