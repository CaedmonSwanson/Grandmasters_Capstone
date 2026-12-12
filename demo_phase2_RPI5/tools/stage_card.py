#!/usr/bin/env python3
"""Put a phase 2 project onto a Pi's SD card from the development Mac.

  python3 tools/stage_card.py rpi3b [/Volumes/bootfs] [--vga-conf FILE] [--ssh-key FILE.pub]
                                                        fresh Raspberry Pi OS card
  python3 tools/stage_card.py rpi5  [/Volumes/bootfs]   the existing Pi 5 card

macOS cannot write the card's Linux partition, so nothing there is touched.
Everything goes on the FAT boot partition: the project as an archive, a
one-time installer, and a kernel command-line entry that runs that installer
once on the next boot (the mechanism that installed the earlier CRT demo).
The installer unpacks, builds and enables the project on the Pi itself.
Original cmdline.txt / config.txt are kept beside the new ones on the card.

A fresh Pi 3B+ card (written first with tools/flash_card.py) also gets: the
login (make_user.py's password hash if one was staged, else a login whose
password nobody knows), the public SSH key this Mac deploys with, and with
--vga-conf the Pi's own config/vga.conf (which adapter board its CRT has), so
a new card behaves like the one it replaces.
"""
import argparse
from datetime import datetime
import gzip
import hashlib
import importlib.util
import io
import os
from pathlib import Path
import shutil
import sys
import tarfile

HERE = Path(__file__).resolve().parents[1]
PROJECTS = {'rpi3b': HERE.parent / 'demo_phase2_RPI3B', 'rpi5': HERE}
SKIP_DIRS = {'build', '__pycache__', 'generated', '.git'}
SKIP_SUFFIXES = ('.o', '.a', '.pyc', '.dSYM')
SKIP_NAMES = {'.DS_Store', '.chess-build-platform'}
ARM = ['systemd.run=/boot/firmware/ece453-phase2-firstboot.sh', 'systemd.run_success_action=reboot',
       'systemd.run_failure_action=reboot', 'systemd.unit=kernel-command-line.target']


def write(path, data):
    temp = path.with_name(path.name + '.ece453-tmp')
    with temp.open('wb') as handle:
        handle.write(data)
        handle.flush()
        os.fsync(handle.fileno())
    os.replace(temp, path)


def archive(project):
    """Sources and assets only: no build products from this Mac."""
    buffer = io.BytesIO()
    count = 0
    with gzip.GzipFile(fileobj=buffer, mode='wb', mtime=0) as zipped:
        with tarfile.open(fileobj=zipped, mode='w') as tar:
            for path in sorted(project.rglob('*')):
                relative = path.relative_to(project)
                if any(part in SKIP_DIRS for part in relative.parts) or path.name in SKIP_NAMES:
                    continue
                if path.name.endswith(SKIP_SUFFIXES) or path.is_symlink() or not path.is_file():
                    continue
                info = tar.gettarinfo(str(path), arcname=relative.as_posix())
                info.uid = info.gid = 0
                info.uname = info.gname = ''
                info.mode = 0o755 if relative.suffix in ('.py', '.sh') else 0o644
                with path.open('rb') as handle:
                    tar.addfile(info, handle)
                count += 1
    return buffer.getvalue(), count


def options():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('role', choices=sorted(PROJECTS))
    parser.add_argument('boot', nargs='?', type=Path, default=Path('/Volumes/bootfs'))
    parser.add_argument('--ssh-key', type=Path, default=Path.home() / '.ssh' / 'ece453_pi.pub',
                        help='public key the Pi 3B+ accepts (default: ~/.ssh/ece453_pi.pub)')
    parser.add_argument('--vga-conf', type=Path, help="the Pi 3B+'s own config/vga.conf to put back")
    return parser.parse_args()


def stage_login(boot):
    """The Pi 3B+'s login: the staged password hash, or one nobody knows. Returns a note."""
    if (boot / 'ece453-user.txt').is_file():
        return 'login: the password staged with make_user.py'
    spec = importlib.util.spec_from_file_location('make_user', Path(__file__).with_name('make_user.py'))
    make_user = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(make_user)
    if not make_user.self_test():
        sys.exit('make_user.py failed its self-test; not staging a login.')
    write(boot / 'ece453-user.txt', (make_user.unknown_hash() + '\n').encode())
    return 'login: no known password (desktop autologin, SSH key, sudo without one); set one on the Pi: sudo passwd capstone'


def stage_ssh_key(boot, path):
    """The public key the Pi will accept. Only a public key is ever read or written."""
    if not path.is_file():
        return 'SSH: NO KEY STAGED (%s not found): the Pi will accept no remote login' % path
    keys = [line.strip() for line in path.read_text().splitlines() if line.strip() and not line.startswith('#')]
    if not keys or any('PRIVATE' in key or not key.startswith(('ssh-', 'ecdsa-', 'sk-')) for key in keys):
        sys.exit('%s is not a public key file; refusing to stage it.' % path)
    write(boot / 'ece453-authorized_keys', ('\n'.join(keys) + '\n').encode())
    return 'SSH: the Pi accepts the key %s' % path


def main():
    args = options()
    role, boot = args.role, args.boot
    project = PROJECTS[role]
    if not (boot / 'cmdline.txt').is_file() or not (boot / 'config.txt').is_file():
        sys.exit('No Raspberry Pi boot partition at ' + str(boot))
    cmdline = (boot / 'cmdline.txt').read_text()
    config = (boot / 'config.txt').read_text()
    if len(cmdline.strip().splitlines()) != 1:
        sys.exit('cmdline.txt is not a single line; refusing to edit it.')
    if 'root=PARTUUID=' not in cmdline:
        sys.exit('cmdline.txt has no root=PARTUUID; refusing to edit it.')
    if 'dtoverlay=vc4-kms-v3d' not in config:
        sys.exit('config.txt does not enable the KMS graphics driver; this is not the expected OS image.')
    fresh = 'init=/usr/lib/raspberrypi-sys-mods/firstboot' in cmdline
    if role == 'rpi3b' and not fresh and 'ece453' not in config:
        sys.exit('This card has already booted and is not an ECE453 card; expected a fresh image for the Pi 3B+.')
    if role == 'rpi5' and not (boot / 'ece453-crt.txt').is_file():
        sys.exit('This does not look like the Pi 5 card (no ece453-crt.txt on its boot partition).')

    stamp = datetime.now().strftime('%Y%m%d-%H%M%S')
    for name in ('cmdline.txt', 'config.txt'):
        keep = boot / (name + '.ece453-before-phase2')
        if not keep.exists():
            shutil.copy2(boot / name, keep)

    data, count = archive(project)
    name = 'ece453-phase2-%s.tar.gz' % role
    digest = hashlib.sha256(data).hexdigest()
    write(boot / name, data)
    if hashlib.sha256((boot / name).read_bytes()).hexdigest() != digest:
        sys.exit('The archive did not read back correctly from the card.')
    write(boot / (name + '.sha256'), (digest + '  ' + name + '\n').encode())
    write(boot / 'ece453-phase2-firstboot.sh', (project / 'platform/firstboot.sh').read_bytes())
    write(boot / 'ece453-phase2-status.txt', ('PENDING first boot, staged %s\n' % stamp).encode())

    if role == 'rpi3b':
        # The CRT mode and pin format this Pi 3B+ used before, generated by the
        # same tool from platform/display.ini.
        spec = importlib.util.spec_from_file_location('crtctl', project / 'platform/crtctl.py')
        crtctl = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(crtctl)
        cfg = crtctl.settings(project / 'platform/display.ini')
        overlay = crtctl.overlay(cfg, crtctl.timing(cfg)[0])
        if 'dtparam=clock-frequency=65000000' not in overlay or 'bus-format' in overlay:
            sys.exit('Unexpected Pi 3B+ display overlay; refusing to write it.')
        write(boot / 'ece453-crt.txt', overlay.encode())
        config = crtctl.strip_managed(config).rstrip() + '\n\n[all]\n' + crtctl.BEGIN + '\ninclude ece453-crt.txt\n' + crtctl.END + '\n'
        write(boot / 'config.txt', config.encode())
        write(boot / 'ssh', b'')
        notes = [stage_login(boot), stage_ssh_key(boot, args.ssh_key)]
        if args.vga_conf:
            write(boot / 'ece453-vga.conf', args.vga_conf.read_bytes())
            notes.append('display: its own config/vga.conf goes back (%s)' % args.vga_conf)

    tokens = [w for w in cmdline.split() if w not in ARM and not w.startswith('systemd.run')]
    write(boot / 'cmdline.txt', (' '.join(tokens + ARM) + '\n').encode())
    final = (boot / 'cmdline.txt').read_text()
    assert len(final.splitlines()) == 1 and 'root=PARTUUID=' in final and ARM[0] in final
    print('Staged %s: %d files, %.1f MB archive, sha256 %s' % (role, count, len(data) / 1e6, digest[:16]))
    print('  boot partition:', boot)
    print('  installer armed for the next boot; originals kept as *.ece453-before-phase2')
    if role == 'rpi3b':
        print('  display: 1024x768@60 on DPI, reversed-resistor board corrected by the X11 output table')
        for note in notes:
            print('  ' + note)
    return 0


if __name__ == '__main__':
    sys.exit(main())
