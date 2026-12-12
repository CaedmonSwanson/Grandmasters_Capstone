#!/usr/bin/env python3
"""make check_mode: what the Pi 5 shows, the talk, the earlier show or play mode, and how it starts.

platform/phase2_mode.py chooses the Pi 5's mode from four places, first to last: the launcher's
--mode, the word make talk / make show / make play keep in platform/generated/mode, display.ini's
[phase2] mode, and talk. This test checks each source and its order, what a word that is not a mode
does (refused on a command line, passed over and named in a file), each mode's program arguments
(the project's own display.ini among them), the kept choice, the lines make status adds, and how the
launcher (platform/phase2_launcher.py) and the Mac's show (platform/mac_show.py) use the module: the
option parsing, the log line, the talk's state folder, no Stockfish read-ahead for the talk, the
lingering warning. Last, make -n talk, show and play on a Pi must print the choice and the restart,
nothing else, and the Mac's make talk must stop the running show and start it with --mode talk.

Standard library only; no window, no display program started (only make -n and the module's own
command line run as subprocesses), no network. Files are written only in a scratch folder of the
system's temporary area (tempfile), never in the project; no bytecode is left beside the scripts. Prints one line per failure and a summary;
the status is 1 when anything failed.
"""
import configparser
import contextlib
import fcntl
import io
import os
from pathlib import Path
import pwd
import stat
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True               # no __pycache__ beside the platform scripts
PROJECT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(PROJECT / 'platform'))
import phase2_mode  # noqa: E402
import phase2_launcher  # noqa: E402
import mac_show  # noqa: E402

FAILED = []
CHECKED = [0]


def expect(label, got, want):
    CHECKED[0] += 1
    if got != want:
        FAILED.append(label)
        print('FAIL %s: got %r, want %r' % (label, got, want))


def raises(label, call, text):
    """call() must raise ValueError with TEXT in its message."""
    CHECKED[0] += 1
    try:
        call()
    except ValueError as error:
        if text in str(error):
            return
        FAILED.append(label)
        print('FAIL %s: message %r lacks %r' % (label, str(error), text))
        return
    FAILED.append(label)
    print('FAIL %s: no ValueError' % label)


def ini(text):
    cfg = configparser.ConfigParser()
    cfg.read_string(text)
    return cfg


def printed(call, *args, **kwargs):
    """(result, what call printed)."""
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        result = call(*args, **kwargs)
    return result, out.getvalue()


def sources(scratch):
    """The four sources and their order."""
    gen = scratch / 'generated'
    gen.mkdir()
    choice = gen / 'mode'
    none = ini('[phase2]\nrole = primary\n')
    talk, show = ini('[phase2]\nmode = talk\n'), ini('[phase2]\nmode = show\n')
    expect('no word anywhere: talk by default', phase2_mode.chosen(none, gen), ('talk', 'default'))
    expect('no [phase2] at all', phase2_mode.chosen(ini(''), gen), ('talk', 'default'))
    expect('a folder that does not exist', phase2_mode.chosen(show, scratch / 'nowhere'), ('show', 'display.ini'))
    expect('display.ini talk', phase2_mode.chosen(talk, gen), ('talk', 'display.ini'))
    expect('display.ini show', phase2_mode.chosen(show, gen), ('show', 'display.ini'))
    expect('display.ini play, a comment after it',
           phase2_mode.chosen(ini('[phase2]\nmode = Play   # the open day\n'), gen), ('play', 'display.ini'))
    expect('display.ini mode empty', phase2_mode.chosen(ini('[phase2]\nmode =\n'), gen), ('talk', 'default'))
    choice.write_text('play\n')
    expect('make play wins over display.ini', phase2_mode.chosen(show, gen), ('play', 'make play'))
    choice.write_text('  SHOW \n')
    expect('the kept word, blanks and case', phase2_mode.chosen(talk, gen), ('show', 'make show'))
    choice.write_text('talk\n')
    expect('make talk over display.ini show', phase2_mode.chosen(show, gen), ('talk', 'make talk'))
    expect('--mode wins over both', phase2_mode.chosen(talk, gen, 'show'), ('show', '--mode'))
    expect('--mode in capitals', phase2_mode.chosen(show, gen, 'PLAY'), ('play', '--mode'))
    choice.write_text('')
    expect('an empty kept word is no choice', phase2_mode.chosen(show, gen), ('show', 'display.ini'))
    choice.unlink()
    (gen / 'mode').mkdir()
    expect('a folder where the word should be', phase2_mode.chosen(show, gen), ('show', 'display.ini'))
    (gen / 'mode').rmdir()


def bad_words(scratch):
    """A word that is not a mode: refused on a command line, passed over and named in a file."""
    gen = scratch / 'generated'
    gen.mkdir()
    show = ini('[phase2]\nmode = show\n')
    raises('--mode slides', lambda: phase2_mode.chosen(show, gen, 'slides'), '--mode "slides" is not a mode')
    raises('--mode empty', lambda: phase2_mode.chosen(show, gen, ''), 'is not a mode: talk, show or play')
    raises('--mode two words', lambda: phase2_mode.chosen(show, gen, 'talk show'), 'is not a mode')
    raises('check', lambda: phase2_mode.check('tlak', 'make'), 'make "tlak" is not a mode')
    (gen / 'mode').write_text('tlak\n')
    expect('a bad kept word falls to display.ini', phase2_mode.chosen(show, gen),
           ('show', 'display.ini; passed over platform/generated/mode "tlak": not talk, show or play'))
    (gen / 'mode').unlink()
    expect('a bad display.ini word falls to talk', phase2_mode.chosen(ini('[phase2]\nmode = shwo\n'), gen),
           ('talk', 'default; passed over display.ini mode "shwo": not talk, show or play'))
    (gen / 'mode').write_text('slides\n')
    expect('both bad: talk, both named', phase2_mode.chosen(ini('[phase2]\nmode = shwo\n'), gen),
           ('talk', 'default; passed over platform/generated/mode "slides" and display.ini mode "shwo": '
                    'not talk, show or play'))
    (gen / 'mode').write_text('x' * 200 + '\n\n\nmore')
    mode, where = phase2_mode.chosen(show, gen)
    expect('a long bad word is cut in the note', (mode, '"' + 'x' * 21 + '..."' in where, len(where) < 120),
           ('show', True, True))
    (gen / 'mode').unlink()


def arguments(scratch):
    """Each mode's program arguments: the project's display.ini, and the rules of the lines."""
    project = phase2_mode.settings(PROJECT / 'platform' / 'display.ini')
    expect('project: talk', phase2_mode.arguments(project, 'talk'), ['--talk'])
    expect('project: show (the old line)', phase2_mode.arguments(project, 'show'), ['--auto-restart', '12', '--show'])
    expect('project: play', phase2_mode.arguments(project, 'play'), ['--play'])
    expect('project: the secondary has no mode', phase2_mode.arguments(project, None), [])
    expect('project: display.ini says talk', phase2_mode.chosen(project, scratch / 'none'), ('talk', 'display.ini'))
    # The launcher reads display.ini with crtctl.settings, which checks the display lines too.
    checked = phase2_launcher.crtctl.settings(PROJECT / 'platform' / 'display.ini')
    expect('project: crtctl reads the same', phase2_mode.chosen(checked, scratch / 'none'), ('talk', 'display.ini'))
    extra = ini('[phase2]\narguments_talk = --talk --talk-fast\narguments_play =\narguments = --pointer shared # mouse\n')
    expect('extra arguments follow the mode', phase2_mode.arguments(extra, 'talk'),
           ['--talk', '--talk-fast', '--pointer', 'shared'])
    expect('a missing line: the default', phase2_mode.arguments(extra, 'show'),
           ['--auto-restart', '12', '--show', '--pointer', 'shared'])
    expect('an empty line stays empty', phase2_mode.arguments(extra, 'play'), ['--pointer', 'shared'])
    expect('the secondary: arguments alone', phase2_mode.arguments(extra, None), ['--pointer', 'shared'])
    expect('quotes', phase2_mode.arguments(ini('[phase2]\narguments = --talk-slide "rfid_smith"\n'), None),
           ['--talk-slide', 'rfid_smith'])
    percent = ini('[phase2]\nmode = talk 100%\narguments_talk = --talk --note 50%\n')
    expect('a % in the arguments is only a %', phase2_mode.arguments(percent, 'talk'), ['--talk', '--note', '50%'])
    expect('a % in the mode: a bad word, no error', phase2_mode.chosen(percent, scratch / 'none'),
           ('talk', 'default; passed over display.ini mode "talk 100%": not talk, show or play'))


def kept_choice(scratch):
    """make talk / make show / make play keep their word; the command line."""
    platform = scratch / 'platform'
    platform.mkdir()
    (platform / 'display.ini').write_text('[phase2]\nmode = talk\n')
    gen = platform / 'generated'
    expect('keep makes the folder', phase2_mode.keep(gen, 'show'), 'show')
    expect('the word on disk', (gen / 'mode').read_text(), 'show\n')
    expect('then it is chosen', phase2_mode.chosen(ini('[phase2]\nmode = talk\n'), gen), ('show', 'make show'))
    expect('keep play over show', phase2_mode.keep(gen, 'Play'), 'play')
    expect('no half-written file left', sorted(p.name for p in gen.iterdir()), ['mode'])
    raises('keep refuses a bad word', lambda: phase2_mode.keep(gen, 'slides'), 'make "slides" is not a mode')
    expect('a refused word changes nothing', (gen / 'mode').read_text(), 'play\n')
    status, out = printed(phase2_mode.main, ['--set', 'talk'], platform_dir=platform)
    expect('--set talk', (status, out), (0, 'Mode: talk from now on (platform/generated/mode; make status says it).\n'))
    status, out = printed(phase2_mode.main, [], platform_dir=platform)
    expect('no arguments: the choice', (status, out), (0, 'talk (make talk)\n'))
    with contextlib.redirect_stderr(io.StringIO()) as err:
        expect('--set a bad word', printed(phase2_mode.main, ['--set', 'tlak'], platform_dir=platform), (2, ''))
        expect('an unknown option', printed(phase2_mode.main, ['--talk'], platform_dir=platform), (2, ''))
    expect('the bad word is named', 'make "tlak" is not a mode' in err.getvalue(), True)
    (gen / 'mode').unlink()
    status, out = printed(phase2_mode.main, [], platform_dir=platform)
    expect('back to display.ini', (status, out), (0, 'talk (display.ini)\n'))
    (platform / 'display.ini').write_text('[phase2]\nrole = secondary\n')
    status, out = printed(phase2_mode.main, [], platform_dir=platform)
    expect('the Pi 3B+\'s copy: no mode', (status, out),
           (0, 'none (role = secondary: this Pi shows what the primary sends)\n'))
    # The real command line, as make status runs it, against this project's own files.
    real = phase2_mode.chosen(phase2_mode.settings(PROJECT / 'platform' / 'display.ini'), PROJECT / 'platform' / 'generated')
    done = subprocess.run([sys.executable, '-B', str(PROJECT / 'platform' / 'phase2_mode.py')], cwd=str(scratch),
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
    expect('python3 platform/phase2_mode.py', (done.returncode, done.stdout), (0, '%s (%s)\n' % real))


def status_lines(scratch):
    """The lines make status adds on a Pi."""
    root = scratch / 'project'
    (root / 'platform').mkdir(parents=True)
    cfg = ini('[phase2]\nmode = talk\n')
    expect('status, nothing yet', phase2_mode.status_lines(root, cfg, 'yes'),
           ['shows: talk (display.ini)', 'lingering: yes',
            'deployed: no stamp (platform/generated/deployed.txt: tools/deploy.sh writes it)',
            'no stored search (talk_session/session.txt; make talk_session records one)'])
    (root / 'platform' / 'generated').mkdir()
    (root / 'platform' / 'generated' / 'mode').write_text('show\n')
    stamp = 'commit=0123456789ab branch=talk-v1 dirty=0 from=talk-main at=2026-12-06T12:00:00Z'
    (root / 'platform' / 'generated' / 'deployed.txt').write_text(stamp + '\n')
    (root / 'config').mkdir()
    (root / 'config' / 'talk.conf').write_text('session = talk_session          # the folder\n'
                                               'session = my_session   # a later line wins\n')
    (root / 'my_session').mkdir()
    (root / 'my_session' / 'session.txt').write_text(
        '# written by make talk_session\nmoves    = e2e4 e7e5\ndepth    = 9\nlabel    = GAME #9, MOVE 16\n'
        'machine  = Raspberry Pi 5 Model B Rev 1.0\nrecorded = 2026-12-06T04:10:00\n')
    expect('status, all there', phase2_mode.status_lines(root, cfg, 'no'),
           ['shows: show (make show)', 'lingering: no (make show-mode turns it on)', 'deployed: ' + stamp,
            'stored search: my_session/session.txt: GAME #9, MOVE 16, depth 9, recorded 2026-12-06T04:10:00 '
            'on Raspberry Pi 5 Model B Rev 1.0'])
    (root / 'my_session' / 'session.txt').write_text('depth = 8\nmachine = MacBook Air\n')
    expect('a session.txt with two of the fields', phase2_mode.stored_search(root),
           'stored search: my_session/session.txt: depth 8, on MacBook Air')
    (root / 'my_session' / 'session.txt').write_text('something else\n')
    expect('a session.txt of another kind', phase2_mode.stored_search(root),
           'stored search: my_session/session.txt: no label, depth or machine in it')
    expect('lingering unknown', phase2_mode.status_lines(root, cfg, None)[1], 'lingering: unknown (no loginctl)')


class Done:
    def __init__(self, code, out='', err=''):
        self.returncode, self.stdout, self.stderr = code, out, err


def lingering(scratch):
    """loginctl's answers, read without a Pi (a stand-in for subprocess.run)."""
    asked = []

    def answer(code, out='', err=''):
        def run(command, **kwargs):
            asked.append(command)
            return Done(code, out, err)
        return run

    def missing(command, **kwargs):
        raise FileNotFoundError('loginctl')

    def nameless(uid):
        raise KeyError('getpwuid(): uid not found: %d' % uid)
    expect('linger yes', phase2_mode.lingering('caedmon', answer(0, 'yes\n')), 'yes')
    expect('the question', asked[-1], ['loginctl', 'show-user', 'caedmon', '-p', 'Linger', '--value'])
    expect('linger no', phase2_mode.lingering('caedmon', answer(0, 'no\n')), 'no')
    expect('not logged in or lingering', phase2_mode.lingering(
        'caedmon', answer(1, '', 'Failed to get user: User ID 1000 is not logged in or lingering\n')), 'no')
    expect('no bus', phase2_mode.lingering('caedmon', answer(1, '', 'Failed to connect to bus\n')), None)
    expect('no loginctl', phase2_mode.lingering('caedmon', missing), None)
    phase2_mode.lingering(None, answer(0, 'yes'))
    expect('this user by default', asked[-1][2], pwd.getpwuid(os.getuid()).pw_name)
    real_getpwuid = phase2_mode.pwd.getpwuid
    try:
        phase2_mode.pwd.getpwuid = nameless
        expect('a user id with no name: no answer, no error', phase2_mode.lingering(None, answer(0, 'yes')), None)
    finally:
        phase2_mode.pwd.getpwuid = real_getpwuid


def launcher(scratch):
    """The launcher's part: options, the mode's log line, the state folder, Stockfish, lingering."""
    L = phase2_launcher
    expect('options: all of them', L.options(['--backend', 'drm', '--mode', 'show', '--talk-fresh', '--preview']),
           (True, 'drm', 'show', ['--talk-fresh']))
    expect('options: none', L.options(['--recorded', '--start', '125']), (False, None, None, ['--recorded', '--start', '125']))
    expect('options: a backend that is not one passes through', L.options(['--backend', 'kms']),
           (False, None, None, ['--backend', 'kms']))
    raises('options: --mode without a word', lambda: L.options(['--talk-fresh', '--mode']), '--mode needs a mode')
    cfg = ini('[phase2]\nmode = talk\n')
    gen = L.HERE / 'generated'
    want = phase2_mode.chosen(cfg, gen)        # this project's own kept word, if a Pi has one
    expect('primary: the mode and its log line', printed(L.choose_mode, cfg, 'primary', None),
           (want[0], 'Mode: %s (%s)\n' % want))
    expect('primary: --mode', printed(L.choose_mode, cfg, 'primary', 'play'), ('play', 'Mode: play (--mode)\n'))
    expect('secondary: no mode, no line', printed(L.choose_mode, cfg, 'secondary', None), (None, ''))
    expect('secondary: --mode only noted', printed(L.choose_mode, cfg, 'secondary', 'show'),
           (None, 'Mode: --mode is for the primary; the secondary shows what the primary sends.\n'))
    raises('secondary: a bad --mode', lambda: L.choose_mode(cfg, 'secondary', 'slides'), '"slides" is not a mode')
    raises('primary: a bad --mode', lambda: L.choose_mode(cfg, 'primary', 'slides'), '"slides" is not a mode')
    # The talk's state folder: in the base, named after the project folder, mode 0700.
    base = scratch / 'shm'
    base.mkdir()
    env = {}
    _, out = printed(L.talk_state_folder, env, base)
    folder = base / ('ece453-talk-' + PROJECT.name)
    expect('state folder: the variable', env, {'LAB_TALK_STATE_DIR': str(folder)})
    expect('state folder: made, mode 0700', (folder.is_dir(), stat.S_IMODE(folder.stat().st_mode)), (True, 0o700))
    expect('state folder: logged', out, 'Talk state folder: %s\n' % folder)
    folder.chmod(0o755)
    printed(L.talk_state_folder, {}, base)
    expect('state folder: made private again', stat.S_IMODE(folder.stat().st_mode), 0o700)
    for given in ('/somewhere/else', ''):
        env = {'LAB_TALK_STATE_DIR': given}
        expect('state folder: the caller\'s %r stands' % given, printed(L.talk_state_folder, env, base),
               (None, ''))
        expect('state folder: untouched %r' % given, env, {'LAB_TALK_STATE_DIR': given})
    blocked = scratch / 'not_a_folder'
    blocked.write_text('')
    env = {}
    _, out = printed(L.talk_state_folder, env, blocked)
    expect('state folder: cannot be made, said so', 'the talk starts again at its title' in out, True)
    # Stockfish: no read-ahead and no warning in the talk; both in the show.
    started = []
    real_find, real_popen = L.find_stockfish, L.subprocess.Popen
    try:
        L.find_stockfish = lambda cfg: '/opt/stockfish'
        L.subprocess.Popen = lambda command, **kwargs: started.append(command)
        expect('talk: no read-ahead', (L.prefetch_stockfish(cfg, 'primary', 'talk'), started), ('/opt/stockfish', []))
        expect('show: read ahead', (L.prefetch_stockfish(cfg, 'primary', 'show'), started),
               ('/opt/stockfish', [['cat', '/opt/stockfish']]))
        expect('secondary: no Stockfish', L.prefetch_stockfish(cfg, 'secondary', None), None)
    finally:
        L.find_stockfish, L.subprocess.Popen = real_find, real_popen
    project = phase2_mode.settings(PROJECT / 'platform' / 'display.ini')
    env = {}
    _, out = printed(L.program_environment, project, 'primary', env, None, 'talk')
    expect('talk without Stockfish: no warning', ('Stockfish' in out, 'LAB_STOCKFISH' in env), (False, False))
    _, out = printed(L.program_environment, project, 'primary', {}, None, 'show')
    expect('show without Stockfish: the warning', 'No Stockfish executable found' in out, True)
    env = {}
    printed(L.program_environment, project, 'primary', env, '/opt/stockfish', 'talk')
    expect('talk with Stockfish: still passed on', env.get('LAB_STOCKFISH'), '/opt/stockfish')
    real_lingering = L.phase2_mode.lingering
    try:
        for answer, said in (('no', True), ('yes', False), (None, False)):
            L.phase2_mode.lingering = lambda answer=answer: answer
            _, out = printed(L.warn_lingering)
            expect('lingering %s: warned %s' % (answer, said), ('make show-mode' in out, out.count('\n')),
                   (said, 1 if said else 0))
    finally:
        L.phase2_mode.lingering = real_lingering


def mac(scratch):
    """The Mac's show: --mode on its command line, the talk's state folder."""
    M = mac_show
    expect('split: --mode first', M.split_mode(['--mode', 'show', '--talk-fresh']), ('show', ['--talk-fresh']))
    expect('split: --mode last', M.split_mode(['--show-now', '--mode', 'TALK']), ('talk', ['--show-now']))
    expect('split: none', M.split_mode(['--talk-fresh']), (None, ['--talk-fresh']))
    raises('split: no word', lambda: M.split_mode(['--mode']), '--mode needs a mode')
    raises('split: a bad word', lambda: M.split_mode(['--mode', 'slides']), '"slides" is not a mode')
    saved = os.environ.pop('LAB_TALK_STATE_DIR', None)
    try:
        expect('primary: the talk state folder', M.environment('primary', None).get('LAB_TALK_STATE_DIR'),
               '/tmp/ece453-mac-show/talk')
        expect('secondary: none', 'LAB_TALK_STATE_DIR' in M.environment('secondary', None), False)
        os.environ['LAB_TALK_STATE_DIR'] = str(scratch / 'mine')
        expect('primary: the caller\'s stands', M.environment('primary', None).get('LAB_TALK_STATE_DIR'),
               str(scratch / 'mine'))
    finally:
        os.environ.pop('LAB_TALK_STATE_DIR', None)
        if saved is not None:
            os.environ['LAB_TALK_STATE_DIR'] = saved
    # make status on the Mac, with the show's runtime folder moved to scratch (never the user's
    # /tmp/ece453-mac-show): not running, then a launcher (this process holds its lock) in a mode.
    names = ('RUNTIME', 'LOCK', 'CHILDREN', 'SHOWS', 'TALK_STATE')
    kept = {name: getattr(M, name) for name in names}
    runtime = scratch / 'runtime'
    runtime.mkdir()
    try:
        M.RUNTIME, M.LOCK, M.CHILDREN, M.SHOWS, M.TALK_STATE = (runtime, runtime / 'launcher.lock', runtime / 'running',
                                                               runtime / 'mode', runtime / 'talk')
        _, out = printed(M.status)
        lines = out.splitlines()
        nxt = 'make start shows: %s (%s)' % phase2_mode.chosen(M.settings(), M.GENERATED)
        expect('mac status, not running', (lines[:1], nxt in lines), (['Not running.'], True))
        with open(str(M.LOCK), 'a+') as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            lock.write('%d %s\n' % (os.getpid(), M.ROOT))
            lock.flush()
            M.SHOWS.write_text('show (--mode)\n')
            expect('mac status, running', printed(M.status)[1].splitlines()[:2],
                   ['launcher running, launcher pid %d' % os.getpid(), 'shows: show (--mode)'])
            M.SHOWS.unlink()
            expect('mac status, an older launcher', printed(M.status)[1].splitlines()[1],
                   'shows: not recorded by its launcher')
    finally:
        for name, value in kept.items():
            setattr(M, name, value)


def make_dry_runs(scratch):
    """make -n on a Pi (UNAME=Linux) and on the Mac: what make talk, show, play and status do."""
    env = {name: value for name, value in os.environ.items() if name not in ('MAKEFLAGS', 'MFLAGS', 'MAKELEVEL')}
    choice = PROJECT / 'platform' / 'generated' / 'mode'
    before = choice.read_bytes() if choice.is_file() else None

    def dry(*words):
        done = subprocess.run(['make', '-n', '--no-print-directory', '-C', str(PROJECT)] + list(words), env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True)
        return done.returncode, [line.rstrip() for line in done.stdout.splitlines()], done.stderr   # $(ARGS) empty
    for mode in phase2_mode.MODES:
        code, lines, err = dry('UNAME=Linux', mode)
        expect('make -n %s on a Pi: two lines' % mode, (code, len(lines), err), (0, 2, ''))
        if len(lines) == 2:
            expect('make -n %s: the choice' % mode, lines[0].split(None, 1)[-1], 'platform/phase2_mode.py --set ' + mode)
            expect('make -n %s: the restart' % mode, lines[1].split(None, 1)[-1], '--no-print-directory restart')
    code, lines, err = dry('UNAME=Linux', 'status')
    expect('make -n status on a Pi asks the module', (code, any(line.strip().endswith('platform/phase2_mode.py --status; \\')
                                                               for line in lines)), (0, True))
    for mode in ('talk', 'show'):
        code, lines, err = dry('UNAME=Darwin', mode)
        expect('make -n %s on the Mac: stop, then start --mode %s' % (mode, mode),
               (code, [line.split(None, 1)[-1] for line in lines[-2:]]),
               (0, ['platform/mac_show.py stop', 'platform/mac_show.py start --mode ' + mode]))
    after = choice.read_bytes() if choice.is_file() else None
    expect('make -n wrote nothing', after, before)
    lists = subprocess.run(['make', '-s', '--no-print-directory', '-C', str(PROJECT), 'print-RPI3B_SHARED', 'print-CHECKS'],
                           env=env, stdout=subprocess.PIPE, universal_newlines=True).stdout.split()
    expect('the Pi 3B+ gets the module (its launcher imports it)', 'platform/phase2_mode.py' in lists, True)
    expect('check_mode is in make check', 'check_mode' in lists, True)


def main():
    with tempfile.TemporaryDirectory(prefix='mode_test.') as folder:
        for part in (sources, bad_words, arguments, kept_choice, status_lines, lingering, launcher, mac, make_dry_runs):
            scratch = Path(folder) / part.__name__
            scratch.mkdir()
            part(scratch)
    print('mode test: %d checks, %d failed' % (CHECKED[0], len(FAILED)))
    return 1 if FAILED else 0


if __name__ == '__main__':
    sys.exit(main())
