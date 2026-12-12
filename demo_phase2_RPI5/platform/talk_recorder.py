#!/usr/bin/env python3
"""Build and open the Mac demo recorder.

The app runs this script again to start both talk previews. That session has
its own loopback link, frame buffers and settings, separate from mac_show.py.
"""
import argparse
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
from contextlib import ExitStack

import mac_show

ROOT = mac_show.ROOT
SOURCE = ROOT / 'platform' / 'recorder'
APP = ROOT / 'build' / 'ECE453 Demo Recorder.app'


def build():
    subprocess.run(['make', '-j8', 'all', 'secondary'], cwd=ROOT, check=True)
    contents = APP / 'Contents'
    executable = contents / 'MacOS' / 'DemoRecorder'
    stamp = APP.parent / '.talk-recorder-built'
    sources = sorted(SOURCE.glob('*.swift'))
    inputs = [*sources, SOURCE / 'Info.plist', Path(__file__)]
    if (stamp.exists() and executable.exists() and
            stamp.stat().st_mtime_ns >= max(path.stat().st_mtime_ns for path in inputs)):
        return
    executable.parent.mkdir(parents=True, exist_ok=True)
    (contents / '.built').unlink(missing_ok=True)
    (contents / 'Info.plist').write_bytes((SOURCE / 'Info.plist').read_bytes())
    module_cache = ROOT / 'build' / 'recorder-module-cache'
    subprocess.run(['xcrun', 'swiftc', '-O', '-module-cache-path', str(module_cache),
                    *map(str, sources), '-o', str(executable)], check=True)
    subprocess.run(['/usr/bin/codesign', '--force', '--sign', '-', str(APP)], check=True)
    stamp.touch()


def preview_args(session):
    # The port is advertised statically to these two processes, with discovery disabled.
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        port = listener.getsockname()[1]
    primary_link = mac_show.link_settings(
        ROOT / 'config/link.conf', f'bind = 127.0.0.1\ndiscovery = no\nport = {port}\n',
        session / 'primary-link.conf')
    secondary_link = mac_show.link_settings(
        mac_show.RPI3B / 'config/link.conf', f'master = 127.0.0.1\ndiscovery = no\nport = {port}\n',
        session / 'secondary-link.conf')
    # Give the 60 fps writer a small cadence margin when the desktop refresh permits it.
    fps = ['--fps', '64']
    return {
        'secondary': [str(mac_show.BINARIES['secondary']), '--master', '127.0.0.1',
                      '--port', str(port), '--link-config', str(secondary_link), *fps],
        'primary': [str(mac_show.BINARIES['primary']),
                    *mac_show.phase2_mode.arguments(mac_show.settings(), 'talk'),
                    '--talk-fresh', '--link-config', str(primary_link), *fps],
    }


def preview_environment(role, session):
    env = mac_show.environment(role, None)
    settings = session / role
    settings.mkdir()
    # Start with the rehearsal's picture on this Mac. The recorder can adjust
    # its own copy during a take, including the video slide's board swaps.
    for name in ('vga.conf', 'curves.conf', 'curves_peer.conf', 'tree.conf'):
        source = mac_show.STATE / role / name
        if source.is_file():
            (settings / name).write_bytes(source.read_bytes())
    env.update(LAB_WINDOW_LAYOUT='recorder', LAB_DISPLAY_CONFIG_DIR=str(settings),
               LAB_STATS_FILE=str(session / (role + '.stats')), LAB_BOARD_PORT='none',
               LAB_RECORDER_FRAME=str(session / (role + '.frame')), LAB_LIVE_DIR=str(session),
               LAB_TALK_STATE_DIR=str(session))
    return env


def stop_process(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=3)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def previews(session):
    # EOF on the app's pipe also ends the previews if the parent exits unexpectedly.
    def stop(_signal, _frame):
        raise SystemExit(0)

    signal.signal(signal.SIGTERM, stop)
    try:
        with ExitStack() as stack:
            children = {}
            for role, args in preview_args(session).items():
                log = stack.enter_context((session / (role + '.log')).open('wb'))
                child = subprocess.Popen(args, cwd=ROOT, env=preview_environment(role, session),
                                         stdin=subprocess.DEVNULL, stdout=log, stderr=subprocess.STDOUT)
                stack.callback(stop_process, child)
                children[role] = child
            while not select.select([sys.stdin], [], [], 0.2)[0]:
                for role, child in children.items():
                    code = child.poll()
                    if code is not None:
                        label = 'Main' if role == 'primary' else 'Second'
                        tail = (session / (role + '.log')).read_text(errors='replace').splitlines()
                        message = f'{label} preview closed.' if code == 0 else (
                            f'{label} preview exited ({code}). ' + ' '.join(tail[-2:]))
                        (session / 'preview-error').write_text(message)
                        return 1
    except OSError as error:
        (session / 'preview-error').write_text(str(error))
        return 1
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build-only', action='store_true', help='build the recorder and both previews')
    parser.add_argument('--previews', type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.previews is not None:
        return previews(args.previews)
    if sys.platform != 'darwin':
        parser.error('The demo recorder runs on macOS.')
    build()
    if not args.build_only:
        return subprocess.run(['/usr/bin/open', '-n', '-a', str(APP), '--args',
                               sys.executable, str(Path(__file__).resolve())]).returncode
    return 0


if __name__ == '__main__':
    sys.exit(main())
