#!/usr/bin/env python3
"""What the Pi 5 shows: the talk, the earlier show or the earlier play mode.

The Pi 5's program runs in one of three modes: talk (the final software: the slides on the main
CRT, a visitor's game on the second), show (the earlier show) and play (the earlier play mode, a
visitor against the bot). The mode comes from, first to last: --mode NAME on the launcher's
command line (tools and tests); the word that make talk, make show or make play writes into
platform/generated/mode, which stays until the next of them, also across a reboot; "mode" in
display.ini [phase2]; else talk. Each mode has its own program arguments in display.ini
(arguments_talk, arguments_show, arguments_play), and "arguments" follows them in every mode. So a
mode replaces the others' arguments instead of being added to them: the talk is never "--talk --play".

platform/phase2_launcher.py (both Pis; the Pi 3B+'s secondary has no mode and takes "arguments"
alone) and platform/mac_show.py import this file; tests/mode_test.py checks it (make check_mode).
As a program it answers make status and keeps the choice of make talk, make show and make play:

  python3 platform/phase2_mode.py              the mode the next start shows, and why: talk (display.ini)
  python3 platform/phase2_mode.py --set MODE   keep MODE from now on (make talk / make show / make play)
  python3 platform/phase2_mode.py --status     the lines make status adds on a Pi
"""
import configparser
import os
from pathlib import Path
import pwd
import shlex
import subprocess
import sys

HERE = Path(__file__).resolve().parent      # platform/
MODES = ('talk', 'show', 'play')
DEFAULT = 'talk'
# A mode's program arguments when display.ini has no arguments_<mode> line (the same as the file's).
DEFAULT_ARGUMENTS = {'talk': '--talk', 'show': '--auto-restart 12 --show', 'play': '--play'}
CHOICE = 'mode'                              # the file in platform/generated that make talk/show/play write
STAMP = 'deployed.txt'                       # the deploy's stamp in the same folder (tools/deploy.sh)


def word(text):
    """A mode word as written: without blanks, case or a trailing # comment."""
    return text.split('#', 1)[0].strip().lower()


def shown(text):
    """TEXT for a message: one line, at most 24 characters."""
    text = ' '.join(text.split())
    return text if len(text) <= 24 else text[:21] + '...'


def check(text, source):
    """TEXT as a mode; a ValueError that names SOURCE when it is not one."""
    mode = word(text)
    if mode not in MODES:
        raise ValueError('%s "%s" is not a mode: talk, show or play' % (source, shown(text)))
    return mode


def chosen(cfg, generated, explicit=None):
    """(mode, where it was chosen) for the next start of the Pi 5's program.

    explicit is --mode's word: it must be a mode (else ValueError). Then the word in
    GENERATED/mode, then display.ini's [phase2] mode, then talk. A word in either file that is not
    a mode is passed over and named in `where`: an unattended Pi still starts, and says why."""
    if explicit is not None:
        return check(explicit, '--mode'), '--mode'
    passed = []
    try:
        text = (Path(generated) / CHOICE).read_text()
    except (OSError, UnicodeDecodeError):
        text = ''
    if word(text) in MODES:
        return word(text), 'make ' + word(text)
    if word(text):
        passed.append('platform/generated/mode "%s"' % shown(text))
    text = cfg.get('phase2', 'mode', raw=True, fallback='')
    if word(text) in MODES:
        return word(text), noted('display.ini', passed)
    if word(text):
        passed.append('display.ini mode "%s"' % shown(text))
    return DEFAULT, noted('default', passed)


def noted(where, passed):
    return where + ('; passed over %s: not talk, show or play' % ' and '.join(passed) if passed else '')


def arguments(cfg, mode):
    """The program's arguments: display.ini's arguments_<mode> (DEFAULT_ARGUMENTS when the line is
    missing), then its "arguments", which every mode gets. mode None (the Pi 3B+'s secondary, which
    has no mode): "arguments" alone. A # starts a comment in either line; a % is only a %."""
    own = []
    if mode is not None:
        own = shlex.split(cfg.get('phase2', 'arguments_' + mode, raw=True, fallback=DEFAULT_ARGUMENTS[mode]),
                          comments=True)
    return own + shlex.split(cfg.get('phase2', 'arguments', raw=True, fallback=''), comments=True)


def keep(generated, text):
    """make talk / make show / make play: TEXT is the mode from now on (GENERATED/mode)."""
    mode = check(text, 'make')
    folder = Path(generated)
    folder.mkdir(parents=True, exist_ok=True)
    fresh = folder / (CHOICE + '.new')
    fresh.write_text(mode + '\n')
    fresh.replace(folder / CHOICE)          # a rename: a reader never sees half a word
    return mode


def lingering(user=None, run=subprocess.run):
    """'yes' or 'no': does systemd-logind keep this user's processes and /dev/shm files after the
    last login ends (loginctl enable-linger; make show-mode turns it on)? None where no one can
    say (no loginctl: this Mac). run is subprocess.run (a test gives its own)."""
    try:
        user = user or pwd.getpwuid(os.getuid()).pw_name
        done = run(['loginctl', 'show-user', user, '-p', 'Linger', '--value'], stdin=subprocess.DEVNULL,
                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True, timeout=10)
    except (KeyError, OSError, subprocess.SubprocessError):   # KeyError: a user id with no name
        return None
    answer = done.stdout.strip()
    if done.returncode == 0 and answer in ('yes', 'no'):
        return answer
    # logind knows a user only while one is logged in or lingering ("... not logged in or lingering").
    return 'no' if 'lingering' in done.stderr else None


def pairs(path, comments_after_value=True):
    """The "key = value" lines of a file, in order, as visual_lab/talk/talk_text.c reads them: a
    line that starts with # is a comment, and so is the rest of a line after a # when
    comments_after_value (config/talk.conf); double quotes around a value are dropped. Empty when
    the file is missing."""
    try:
        lines = Path(path).read_text(errors='replace').splitlines()
    except OSError:
        return []
    found = []
    for line in lines:
        if line.lstrip().startswith('#'):
            continue
        key, equals, value = line.partition('=')
        value = value.split('#', 1)[0].strip() if comments_after_value else value.strip()
        if len(value) >= 2 and value[0] == value[-1] == '"':
            value = value[1:-1]
        if equals and key.strip():
            found.append((key.strip(), value))
    return found


def stored_search(root):
    """One line about the talk's stored search (config/talk.conf "session", made on this machine by
    make talk_session): the label, depth, time and machine its session.txt names."""
    folder = dict(pairs(Path(root) / 'config' / 'talk.conf')).get('session') or 'talk_session'
    path = Path(root) / folder / 'session.txt'
    if not path.is_file():
        return 'no stored search (%s/session.txt; make talk_session records one)' % folder
    values = dict(pairs(path, comments_after_value=False))   # a label may hold a #
    when = ' '.join(name + ' ' + values[key] for key, name in (('recorded', 'recorded'), ('machine', 'on'))
                    if values.get(key))
    parts = [values.get('label', ''), 'depth ' + values['depth'] if values.get('depth') else '', when]
    return 'stored search: %s/session.txt: %s' % (folder, ', '.join(filter(None, parts))
                                                  or 'no label, depth or machine in it')


def status_lines(root, cfg, linger):
    """What make status adds on a Pi: the mode, lingering, the deploy's stamp, the stored search."""
    generated = Path(root) / 'platform' / 'generated'
    mode, where = chosen(cfg, generated)
    lines = ['shows: %s (%s)' % (mode, where),
             'lingering: ' + {'yes': 'yes', 'no': 'no (make show-mode turns it on)'}.get(linger, 'unknown (no loginctl)')]
    try:
        stamp = (generated / STAMP).read_text(errors='replace').strip().splitlines()[0]
    except (OSError, IndexError):
        stamp = 'no stamp (platform/generated/deployed.txt: tools/deploy.sh writes it)'
    lines.append('deployed: ' + stamp)
    lines.append(stored_search(root))
    return lines


def settings(path):
    """display.ini as the launcher reads it (configparser); empty when the file is missing."""
    cfg = configparser.ConfigParser()
    cfg.read(path)
    return cfg


def main(argv, platform_dir=HERE):
    """The command line of the module notes. platform_dir is platform/ (a test gives another)."""
    cfg = settings(Path(platform_dir) / 'display.ini')
    generated = Path(platform_dir) / 'generated'
    try:
        if len(argv) == 2 and argv[0] == '--set':
            mode = keep(generated, argv[1])
            print('Mode: %s from now on (platform/generated/mode; make status says it).' % mode)
        elif argv == ['--status']:
            print('\n'.join(status_lines(Path(platform_dir).parent, cfg, lingering())))
        elif not argv and cfg.get('phase2', 'role', fallback='primary') == 'secondary':
            print('none (role = secondary: this Pi shows what the primary sends)')   # the Pi 3B+'s copy
        elif not argv:
            print('%s (%s)' % chosen(cfg, generated))
        else:
            print(__doc__.split('\n\n')[-1].rstrip(), file=sys.stderr)
            return 2
    except ValueError as error:
        print('phase2_mode:', error, file=sys.stderr)
        return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
