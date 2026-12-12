#!/usr/bin/env python3
"""Configure timings and launch the existing C UI. Python stdlib only.

X11 can try a new modeline live. Wayland uses the timing installed at boot;
the script refuses to pretend that changing application FPS changes sync.
"""
import argparse
import configparser
import datetime
import json
import os
from pathlib import Path
import platform
import re
import shlex
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parent
ENGINE = ROOT.parent.parent
BEGIN = '# BEGIN ECE453 CRT'
END = '# END ECE453 CRT'
INCLUDE = 'ece453-crt.txt'

# Standard progressive VGA/DMT modes. Values: clock Hz, H fp/sync/bp,
# V fp/sync/bp, active-low H/V. Other requests use normal CVT, not CVT-RB.
DMT = {
    (640, 480, 60): (25175000, 16, 96, 48, 10, 2, 33, True, True),
    (640, 480, 75): (31500000, 16, 64, 120, 1, 3, 16, True, True),
    (800, 600, 60): (40000000, 40, 128, 88, 1, 4, 23, False, False),
    (800, 600, 75): (49500000, 16, 80, 160, 1, 3, 21, False, False),
    (1024, 768, 60): (65000000, 24, 136, 160, 3, 6, 29, True, True),
    (1024, 768, 75): (78750000, 16, 96, 176, 1, 3, 28, False, False),
    (1280, 1024, 60): (108000000, 48, 112, 248, 1, 3, 38, False, False),
    (1600, 1200, 60): (162000000, 64, 192, 304, 1, 3, 46, False, False),
    (1600, 1200, 70): (189000000, 64, 192, 304, 1, 3, 46, False, False),
}

def command(args, capture=False, check=True, **kwargs):
    print('+ ' + shlex.join(map(str, args)), flush=True)
    return subprocess.run(list(map(str, args)), text=True, check=check,
                          capture_output=capture, **kwargs)

def settings(path):
    cfg = configparser.ConfigParser()
    if not cfg.read(path):
        raise ValueError('Settings file not found: ' + str(path))
    width = cfg.getint('display', 'width')
    height = cfg.getint('display', 'height')
    refresh = cfg.getfloat('display', 'refresh_hz')
    if not 160 <= width <= 4096 or not 120 <= height <= 2160 or not 20 <= refresh <= 200:
        raise ValueError('Resolution/refresh outside the supported settings range.')
    if cfg.get('display', 'bus_format') not in ('rgb666', 'rgb666-padhi', 'bgr666', 'bgr666-padhi', 'rgb888'):
        raise ValueError('Unsupported DPI bus format.')
    cfg.getboolean('display', 'reverse_dac_bits', fallback=False)
    if cfg.get('display', 'dac_correction', fallback='output_lut') not in ('output_lut', 'shader', 'desktop'):
        raise ValueError('display.dac_correction must be output_lut, shader or desktop.')
    target = cfg.get('hardware', 'target', fallback='pi3')
    if target not in ('pi3', 'pi5'):
        raise ValueError('hardware.target must be pi3 or pi5.')
    mapping = cfg.get('display', 'pixel_mapping', fallback='native')
    if mapping not in ('native', 'packed666_via_rgb888'):
        raise ValueError('Unsupported pixel_mapping.')
    repack = mapping == 'packed666_via_rgb888'
    if repack and (target != 'pi5' or cfg.get('display', 'bus_format') != 'rgb888' or cfg.get('display', 'dac_correction') not in ('shader', 'desktop')):
        raise ValueError('PCB remapping requires Pi 5, rgb888 and shader/desktop correction.')
    if cfg.get('display', 'dac_correction') == 'desktop' and (not repack or cfg.getboolean('display', 'reverse_dac_bits')):
        raise ValueError('Desktop encoding requires the corrected packed666 board without bit reversal.')
    if target == 'pi5' and not repack and cfg.get('display', 'bus_format') not in ('rgb666-padhi', 'bgr666-padhi'):
        raise ValueError('Use padded RGB666, or rgb888 with the PCB remapping shader.')
    if cfg.get('application', 'app') not in ('chess', 'test', 'fight', 'demo'):
        raise ValueError('application.app must be chess, test, fight, or demo.')
    fps = cfg.getint('application', 'render_fps')
    if not 1 <= fps <= 240:
        raise ValueError('render_fps must be 1..240.')
    return cfg

def parse_modeline(text):
    line = next((line for line in text.splitlines() if line.startswith('Modeline ')), None)
    if line is None:
        raise ValueError('cvt did not return a modeline.')
    words = shlex.split(line)
    clock = round(float(words[2]) * 1000000)
    h, hs, he, ht, v, vs, ve, vt = map(int, words[3:11])
    return h, v, (clock, hs-h, he-hs, ht-he, vs-v, ve-vs, vt-ve,
                  '-hsync' in words, '-vsync' in words)

def timing(cfg):
    w = cfg.getint('display', 'width')
    h = cfg.getint('display', 'height')
    rate = cfg.getfloat('display', 'refresh_hz')
    method = cfg.get('display', 'timing')
    if method == 'manual':
        names = ('pixel_clock_hz', 'hfront', 'hsync', 'hback', 'vfront', 'vsync', 'vback')
        values = tuple(cfg.getint('manual', key) for key in names)
        values += (cfg.getboolean('manual', 'hsync_active_low'),
                   cfg.getboolean('manual', 'vsync_active_low'))
    elif method == 'auto':
        key = (w, h, round(rate))
        values = DMT.get(key) if abs(rate-round(rate)) < 0.01 else None
        if values is None:
            if not shutil.which('cvt'):
                raise ValueError('Install xcvt for this mode, or choose manual timings.')
            got_w, got_h, values = parse_modeline(command(['cvt', w, h, rate], capture=True).stdout)
            if (got_w, got_h) != (w, h):
                raise ValueError('CVT rounded the resolution; choose a width divisible by 8 or manual timings.')
    else:
        raise ValueError('display.timing must be auto or manual.')
    clock, hfp, hs, hbp, vfp, vs, vbp, hl, vl = values
    if clock <= 0 or hs <= 0 or vs <= 0 or min(hfp, hbp, vfp, vbp) < 0:
        raise ValueError('Clock/sync widths must be positive and porches nonnegative.')
    actual = clock / ((w+hfp+hs+hbp) * (h+vfp+vs+vbp))
    name = 'ECE453_%dx%d_%d' % (w, h, clock)
    # Including all porches/polarities makes names unique during experiments.
    name += '_' + '_'.join(map(str, values[1:7])) + ('n' if hl else 'p') + ('n' if vl else 'p')
    modeline = [name, '%.6f' % (clock/1000000), str(w), str(w+hfp),
                str(w+hfp+hs), str(w+hfp+hs+hbp), str(h), str(h+vfp),
                str(h+vfp+vs), str(h+vfp+vs+vbp), '-hsync' if hl else '+hsync',
                '-vsync' if vl else '+vsync']
    return values, actual, modeline

def overlay(cfg, values):
    clock, hfp, hs, hbp, vfp, vs, vbp, hl, vl = values
    entries = [('clock-frequency', clock), ('hactive', cfg.getint('display', 'width')),
               ('hfp', hfp), ('hsync', hs), ('hbp', hbp),
               ('vactive', cfg.getint('display', 'height')), ('vfp', vfp),
               ('vsync', vs), ('vbp', vbp)]
    lines = ['# Generated by ECE453 crtctl.py; edit display.ini instead.',
             'dtoverlay=vc4-kms-dpi-generic']
    bus = cfg.get('display', 'bus_format')
    if cfg.get('display', 'pixel_mapping', fallback='native') == 'packed666_via_rgb888':
        # Keep the default GPIO 0-21 mux while changing the pixel carrier format
        lines.append('dtparam=bus-format=0x100a')
    elif bus != 'rgb666':
        lines.append('dtparam=' + bus)
    lines.extend('dtparam=%s=%s' % entry for entry in entries)
    if hl: lines.append('dtparam=hsync-invert')
    if vl: lines.append('dtparam=vsync-invert')
    return '\n'.join(lines) + '\n'

def boot_config():
    for name in ('/boot/firmware/config.txt', '/boot/config.txt'):
        path = Path(name)
        if path.exists(): return path
    raise ValueError('No Raspberry Pi boot config found; use make mode for a preview.')

def strip_managed(text):
    return re.sub(r'(?m)^' + re.escape(BEGIN) + r'\n.*?^' + re.escape(END) + r'\n?',
                  '', text, flags=re.S)

def install(cfg, values, remove=False):
    if platform.system() != 'Linux' or not Path('/proc/device-tree/model').exists():
        raise ValueError('Boot configuration installation is only allowed on a Raspberry Pi.')
    model = Path('/proc/device-tree/model').read_bytes().decode(errors='replace')
    target = cfg.get('hardware', 'target', fallback='pi3') if cfg is not None else None
    expected = {'pi3': 'Raspberry Pi 3', 'pi5': 'Raspberry Pi 5'}
    if (target and expected[target] not in model) or (not target and not any(s in model for s in expected.values())):
        raise ValueError('Configured hardware.target does not match this Raspberry Pi; no boot files changed.')
    if os.geteuid() != 0:
        raise ValueError('Run make apply (it requests sudo) or sudo python3 tools/crtctl.py apply.')
    path = boot_config()
    old = path.read_text()
    remaining = strip_managed(old)
    active = '\n'.join(line for line in remaining.splitlines() if not line.lstrip().startswith('#'))
    if not remove and re.search(r'vc4-fkms|dtoverlay\s*=\s*(?:vc4-kms-dpi|vc4-kms-vga)|^\s*dpi_timings\s*=', active, re.M):
        raise ValueError('Conflicting legacy/FKMS/DPI config detected. Agent must reconcile it first; nothing changed.')
    stamp = datetime.datetime.now().strftime('%Y%m%d_%H%M%S_%f')
    shutil.copy2(path, path.with_name('config.txt.crt-backup-' + stamp))
    if not remove:
        target = path.parent / INCLUDE
        if target.exists(): shutil.copy2(target, target.with_name(INCLUDE + '.backup-' + stamp))
        target.write_text(overlay(cfg, values))
        block = '\n' + BEGIN + '\n[all]\n'
        if not re.search(r'^\s*dtoverlay\s*=\s*vc4-kms-v3d(?:,|\s|$)', active, re.M):
            block += 'dtoverlay=vc4-kms-v3d\n'
        remaining = remaining.rstrip() + block + 'include ' + INCLUDE + '\n' + END + '\n'
    path.write_text(remaining)
    print('Boot configuration updated with a timestamped backup. Reboot to activate it.')

def device_tree_matches(cfg, values):
    panel = Path('/proc/device-tree/panel/panel-timing')
    names = ('clock-frequency', 'hfront-porch', 'hsync-len', 'hback-porch',
             'vfront-porch', 'vsync-len', 'vback-porch')
    expected = dict(zip(names, values[:7]))
    expected.update(hactive=cfg.getint('display', 'width'), vactive=cfg.getint('display', 'height'),
                    **{'hsync-active': int(not values[7]), 'vsync-active': int(not values[8])})
    try:
        return all(int.from_bytes((panel / key).read_bytes(), 'big') == value
                   for key, value in expected.items())
    except OSError:
        return False

def bus_matches(cfg):
    formats = {'rgb666': 0x1009, 'rgb666-padhi': 0x1015,
               'bgr666': 0x1023, 'bgr666-padhi': 0x1024, 'rgb888': 0x100a}
    try:
        data = Path('/proc/device-tree/panel/bus-format').read_bytes()
        return int.from_bytes(data, 'big') == formats[cfg.get('display', 'bus_format')]
    except OSError:
        return False

def pick_output(outputs, wanted):
    if wanted != 'auto':
        result = next((item for item in outputs if item['name'] == wanted), None)
    else:
        result = next((item for item in outputs if item['name'].upper().startswith('DPI')), None)
    if result is None:
        raise ValueError('CRT DPI output not found. Run make doctor; enable KMS/DPI with make apply and reboot.')
    if 'HDMI' in result['name'].upper():
        raise ValueError('Refusing to apply CRT timing to the HDMI control monitor.')
    return result

def x11_output(cfg, modeline, desktop_only=False):
    text = command(['xrandr', '--query'], capture=True).stdout
    outputs = []
    for line in text.splitlines():
        match = re.match(r'^(\S+) connected(?: primary)?(?: (\d+)x(\d+)([+-]\d+)([+-]\d+))?', line)
        if match:
            outputs.append(dict(name=match[1], width=int(match[2] or 0), height=int(match[3] or 0),
                                x=int(match[4] or 0), y=int(match[5] or 0)))
    hdmi = next((item for item in outputs if 'HDMI' in item['name']), None)
    try:
        crt = pick_output(outputs, cfg.get('display', 'output'))
    except ValueError:
        if desktop_only and cfg.get('display', 'output') == 'auto' and hdmi:
            command(['xrandr', '--output', hdmi['name'], '--mode', '1920x1080',
                     '--rate', '60', '--primary', '--pos', '0x0'])
            return 0, 0
        raise
    # Register a modeline once. The exact name includes all timing parameters.
    result = command(['xrandr', '--newmode', *modeline], capture=True, check=False)
    if result.returncode and 'BadName' not in result.stderr:
        raise ValueError('X11 rejected the modeline: ' + result.stderr)
    command(['xrandr', '--addmode', crt['name'], modeline[0]])
    args = ['xrandr']
    if hdmi:
        # The control desktop is always 1080p; CRT timing stays on DPI only.
        limit = re.search(r'maximum (\d+) x (\d+)', text)
        max_w, max_h = map(int, limit.groups()) if limit else (32767, 32767)
        w, h = cfg.getint('display', 'width'), cfg.getint('display', 'height')
        layout = cfg.get('display', 'layout', fallback='auto')
        if layout not in ('auto', 'overlap'):
            raise ValueError('display.layout must be auto or overlap.')
        if layout == 'overlap' and max(1920, w) <= max_w and max(1080, h) <= max_h:
            placement = None
            print('HDMI and VGA share desktop coordinates for the large LCD mode.')
        elif layout == 'auto' and 1920+w <= max_w and max(1080, h) <= max_h:
            placement = '--right-of'
        elif layout == 'auto' and max(1920, w) <= max_w and 1080+h <= max_h:
            placement = '--below'
            print('Using CRT below HDMI to fit the X11 desktop size limit.')
        else:
            raise ValueError('CRT mode cannot fit beside or below 1080p HDMI within the X11 desktop limit.')
        args += ['--output', hdmi['name'], '--mode', '1920x1080', '--rate', '60',
                 '--primary', '--pos', '0x0']
        args += ['--output', crt['name'], '--mode', modeline[0]]
        args += [placement, hdmi['name']] if placement else ['--pos', '0x0']
    else:
        args += ['--output', crt['name'], '--mode', modeline[0]]
    command(args)
    # Ask again: the display server may have normalized output positions.
    text = command(['xrandr', '--query'], capture=True).stdout
    match = re.search(r'^' + re.escape(crt['name']) + r' connected(?: primary)? \d+x\d+([+-]\d+)([+-]\d+)', text, re.M)
    if not match: raise ValueError('CRT output has no active desktop geometry after mode change.')
    return int(match[1]), int(match[2])

def wayland_output(cfg, values, actual):
    if not device_tree_matches(cfg, values):
        raise ValueError('Wayland needs these exact timings active at boot. Run make apply, reboot, then make run.')
    outputs = json.loads(command(['wlr-randr', '--json'], capture=True).stdout)
    crt = pick_output(outputs, cfg.get('display', 'output'))
    hdmi = next((item for item in outputs if 'HDMI' in item['name'] and item.get('enabled')), None)
    x = y = 0
    if hdmi:
        current = next((m for m in hdmi.get('modes', []) if m.get('current')), None)
        if current:
            x = hdmi.get('position', {}).get('x', 0) + round(current['width']/hdmi.get('scale', 1))
            y = hdmi.get('position', {}).get('y', 0)
    mode = '%dx%d@%.6fHz' % (cfg.getint('display', 'width'), cfg.getint('display', 'height'), actual)
    command(['wlr-randr', '--output', crt['name'], '--on', '--mode', mode, '--scale', '1', '--pos', '%d,%d' % (x, y)])
    return x, y

def x11_dac_gamma(cfg):
    if cfg.get('display', 'dac_correction', fallback='output_lut') in ('shader', 'desktop'):
        # All launch paths must clear old resistor-reversal/calibration LUTs.
        # A nonidentity LUT corrupts the already packed carrier bytes.
        text = command(['xrandr', '--query'], capture=True).stdout
        outputs = [{'name': name} for name in re.findall(r'^(\S+) connected', text, re.M)]
        crt = pick_output(outputs, cfg.get('display', 'output'))
        command(['xrandr', '--output', crt['name'], '--gamma', '1:1:1', '--brightness', '1'])
        print('DAC encoding enabled; output gamma/brightness reset to identity.')
        return
    from dac_gamma import apply
    text = command(['xrandr', '--query'], capture=True).stdout
    outputs = [{'name': m[1]} for line in text.splitlines()
               if (m := re.match(r'^(\S+) connected', line))]
    if cfg.get('display', 'output') == 'auto' and not any(o['name'].upper().startswith('DPI') for o in outputs):
        return
    crt = pick_output(outputs, cfg.get('display', 'output'))
    reverse = cfg.getboolean('display', 'reverse_dac_bits', fallback=False)
    apply(crt['name'], reverse)
    print('DPI desktop resistor-order correction: ' + ('enabled' if reverse else 'identity / raw'))

def run_app(cfg, values, actual, modeline, preview=False, app_override=None):
    app = app_override or cfg.get('application', 'app')
    if app == 'demo':
        command([sys.executable, ROOT / 'launcher.py', *(['--preview'] if preview else [])], cwd=ENGINE)
        return
    demo_lock = None
    if app == 'demo':
        import fcntl
        (ROOT / 'generated').mkdir(exist_ok=True)
        demo_lock = (ROOT / 'generated' / 'demo.lock').open('w')
        try: fcntl.flock(demo_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError: raise ValueError('The live demo is already running; pause it or press Escape first.')
    env = os.environ.copy()
    native_x11 = not (os.environ.get('WAYLAND_DISPLAY') or os.environ.get('XDG_SESSION_TYPE') == 'wayland')
    if not preview:
        if platform.system() != 'Linux':
            raise ValueError('Use make preview on this machine; CRT timing control requires the Pi.')
        if not os.environ.get('DISPLAY'):
            raise ValueError('Launch from the logged-in Pi desktop terminal, not a bare SSH session.')
        if not bus_matches(cfg):
            raise ValueError('Requested GPIO color layout is not active. Run make apply and reboot first.')
        if os.environ.get('WAYLAND_DISPLAY') or os.environ.get('XDG_SESSION_TYPE') == 'wayland':
            x, y = wayland_output(cfg, values, actual)
        else:
            x, y = x11_output(cfg, modeline)
            x11_dac_gamma(cfg)
        env.update(CRT_X=str(x), CRT_Y=str(y))
        if cfg.get('display', 'dac_correction') == 'desktop':
            from desktop.status import ensure_running
            ensure_running()
    env.update(CRT_WIDTH=cfg.get('display', 'width'), CRT_HEIGHT=cfg.get('display', 'height'),
               CRT_REVERSE_DAC_BITS=str(int(cfg.getboolean('display', 'reverse_dac_bits', fallback=False) and not preview and
                                           (not native_x11 or cfg.get('display', 'dac_correction', fallback='output_lut') == 'shader'))),
               CRT_REPACK_RGB888=str(int(not preview and cfg.get('display', 'pixel_mapping', fallback='native') == 'packed666_via_rgb888')),
               CRT_RENDER_FPS=cfg.get('application', 'render_fps'),
               CRT_FULLSCREEN=str(int(cfg.getboolean('application', 'fullscreen') and not preview)),
               CRT_INTEGER_SCALE=str(int(cfg.getboolean('application', 'integer_scale'))))
    monitor = cfg.get('application', 'monitor')
    if monitor != 'auto':
        if not monitor.isdecimal(): raise ValueError('monitor must be auto or a nonnegative integer.')
        env['CRT_MONITOR'] = monitor
        # Explicit monitor selection overrides automatic desktop geometry.
        env.pop('CRT_X', None)
        env.pop('CRT_Y', None)
    if app == 'demo':
        stockfish = Path(cfg.get('demo', 'stockfish_path', fallback=str(ENGINE / 'opponents/vendor/stockfish-17.1/stockfish')))
        if not stockfish.is_absolute():
            stockfish = ENGINE / stockfish
        if not stockfish.is_file() or not os.access(stockfish, os.X_OK):
            raise ValueError('Set demo.stockfish_path to an installed Stockfish executable.')
        probe = subprocess.run([str(stockfish)], input='uci\nquit\n', capture_output=True, text=True, timeout=10, check=True)
        elo = re.search(r'option name UCI_Elo .*? min (\d+) max (\d+)', probe.stdout)
        if not elo: raise ValueError('Stockfish must advertise its UCI_Elo strength range.')
        identity = re.search(r'^id name (.+)$', probe.stdout, re.M)
        print('Demo opponent: ' + (identity[1] if identity else 'unknown') + ' / ' + str(stockfish), flush=True)
        env.update(CRT_DEMO_STOCKFISH_PATH=str(stockfish), CRT_DEMO_SF_MIN=elo[1], CRT_DEMO_SF_MAX=elo[2],
                   CRT_DEMO_LEFT=cfg.get('demo', 'left', fallback='bot_v1'),
                   CRT_DEMO_RIGHT=cfg.get('demo', 'right', fallback='Stockfish 1600'),
                   CRT_DEMO_DEPTH_LEFT=cfg.get('demo', 'depth_left', fallback='2'),
                   CRT_DEMO_DEPTH_RIGHT=cfg.get('demo', 'depth_right', fallback='2'),
                   CRT_DEMO_OPPONENT_MS=cfg.get('demo', 'opponent_ms', fallback='200'),
                   CRT_DEMO_DELAY_MS=cfg.get('demo', 'move_delay_ms', fallback='250'),
                   CRT_RENDER_FPS=cfg.get('demo', 'render_fps', fallback='30'),
                   CRT_DEMO_STATE=str(ROOT / 'generated' / 'demo-state.txt'),
                   CRT_DEMO_LOG_DIR=str(ROOT / 'generated' / 'demo-games'),
                   CRT_DEMO_ENGINE_LOG=str(ROOT / 'generated' / 'demo-engine.stderr.log'))
    target = {'chess': 'all', 'test': 'crt_test', 'fight': 'build/chess_bot_fight', 'demo': 'build/chess_bot_fight'}[app]
    if app == 'fight': command(['make', 'opponents'], cwd=ENGINE, env=env)
    command(['python3', 'tools/setup_raylib.py'], cwd=ENGINE, env=env)
    if app != 'test': command(['python3', 'tools/discover_bots.py'], cwd=ENGINE, env=env)
    command(['make', target], cwd=ENGINE, env=env)
    binary = {'chess': 'chess_debug', 'test': 'crt_test', 'fight': 'chess_bot_fight', 'demo': 'chess_bot_fight'}[app]
    # Mode changes can reset the output LUT. Reassert it after setup/build and
    # again on exit so both the app and the desktop keep the DAC correction.
    try:
        if native_x11 and not preview:
            x11_dac_gamma(cfg)
        command([ENGINE / 'build' / binary, *(['--demo'] if app == 'demo' else [])], cwd=ENGINE, env=env)
    finally:
        if native_x11 and not preview:
            x11_dac_gamma(cfg)
        if demo_lock: demo_lock.close()

def setup():
    if platform.system() != 'Linux' or not Path('/proc/device-tree/model').exists():
        raise ValueError('make setup is for the Pi; Mac preview uses its existing compiler tools.')
    packages = ('build-essential git python3 curl ca-certificates unzip nano xcvt '
                'x11-xserver-utils wlr-randr libdrm-tests libdrm-dev libasound2-dev '
                'libx11-dev libxrandr-dev libxi-dev libgl1-mesa-dev libglu1-mesa-dev '
                'libxcursor-dev libxinerama-dev libwayland-dev libxkbcommon-dev xwayland mesa-utils')
    command(['sudo', 'apt-get', 'update'])
    command(['sudo', 'apt-get', 'install', '-y', *packages.split()])
    # No OS reimage, unattended full upgrade, display-manager stop, or reboot.
    command(['make', 'all', 'crt_test'], cwd=ENGINE)

def doctor():
    print('System:', platform.platform(), platform.machine())
    for name in ('/proc/device-tree/model', '/etc/os-release'):
        path = Path(name)
        if path.exists(): print(path.read_text(errors='replace').replace('\0', ''))
    print('Desktop:', os.environ.get('XDG_SESSION_TYPE'), 'DISPLAY:', os.environ.get('DISPLAY'),
          'WAYLAND_DISPLAY:', os.environ.get('WAYLAND_DISPLAY'))
    for tool in ('cc', 'make', 'python3', 'cvt', 'xrandr', 'wlr-randr', 'modetest'):
        print(tool + ':', shutil.which(tool) or 'missing')
    if platform.system() == 'Linux':
        print('DRM connectors:', ', '.join(p.name for p in Path('/sys/class/drm').glob('card*-*')))
        try: print('Boot config:', boot_config())
        except ValueError as error: print(error)
    if os.environ.get('WAYLAND_DISPLAY') and shutil.which('wlr-randr'):
        command(['wlr-randr'], check=False)
    elif os.environ.get('DISPLAY') and shutil.which('xrandr'):
        command(['xrandr', '--query'], check=False)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('action', choices=('setup', 'doctor', 'mode', 'apply', 'disable', 'run', 'desktop'))
    parser.add_argument('--config', type=Path, default=ROOT / 'display.ini')
    parser.add_argument('--preview', action='store_true')
    parser.add_argument('--app', choices=('chess', 'test', 'fight', 'demo'))
    args = parser.parse_args()
    if args.action == 'doctor': doctor(); return
    if args.action == 'setup': setup(); return
    # Recovery must still work when display.ini contains a bad experimental mode.
    if args.action == 'disable':
        if platform.system() == 'Linux' and os.geteuid() != 0:
            command(['sudo', sys.executable, Path(__file__).resolve(), 'disable'])
        else:
            install(None, None, remove=True)
        return
    cfg = settings(args.config)
    values, actual, modeline = timing(cfg)
    w, h = cfg.getint('display', 'width'), cfg.getint('display', 'height')
    print('%dx%d: requested %.3f Hz; actual %.3f Hz; H %.3f kHz; pixel %.3f MHz' %
          (w, h, cfg.getfloat('display', 'refresh_hz'), actual,
           values[0]/(w+sum(values[1:4]))/1000, values[0]/1000000))
    if args.action in ('apply', 'disable'):
        if platform.system() == 'Linux' and os.geteuid() != 0:
            command(['sudo', sys.executable, Path(__file__).resolve(), args.action,
                     '--config', args.config.resolve()])
        else:
            install(cfg, values, remove=args.action == 'disable')
    elif args.action == 'mode':
        dest = ROOT / 'generated'
        dest.mkdir(exist_ok=True)
        (dest / INCLUDE).write_text(overlay(cfg, values))
        (dest / 'modeline.txt').write_text('Modeline ' + shlex.join(modeline) + '\n')
        print('Generated preview files in', dest)
    elif args.action == 'desktop':
        if os.environ.get('WAYLAND_DISPLAY') or os.environ.get('XDG_SESSION_TYPE') == 'wayland':
            raise ValueError('This startup desktop layout is for the native X11 session.')
        x11_output(cfg, modeline, desktop_only=True)
        x11_dac_gamma(cfg)
    else:
        run_app(cfg, values, actual, modeline, args.preview, args.app)

if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, configparser.Error, subprocess.CalledProcessError) as error:
        sys.exit('CRT setup: ' + str(error))
