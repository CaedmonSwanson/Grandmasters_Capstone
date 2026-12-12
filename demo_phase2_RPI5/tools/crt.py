#!/usr/bin/env python3
"""crt: live frame-rate monitor for the ECE453 CRT presentation.

The display program writes one statistics sample a second to a small file in
RAM (/dev/shm/ece453-crt-<role>.stats, see visual_lab/tree3d/profile.c). This
tool redraws a text screen from it: the frame rate the CRT is really being
sent, refreshes that repeated an old frame ("dropped"), frame times, and a
graph of the last minute. On the Pi 5 it also shows what the Pi 3B+ reports
over the link. It only reads, so it cannot slow or change the presentation.

  crt              watch; q or Ctrl-C quits
  crt --once       print one screen and exit
  crt --no-color   plain text
"""
import glob
import os
import select
import shutil
import socket
import subprocess
import sys
import time

BLOCKS = ' ▁▂▃▄▅▆▇█'
PHASE_LETTER = {'tree': 't', 'rfid': 'r', 'scan': 's', 'system': 'y', 'title': 'c', 'video': 'v'}
FIXED = ('stamp', 'seconds', 'frames', 'mean_ms', 'p95_ms', 'worst_ms', 'render_ms', 'cpu', 'rss_mib')


class Paint:
    def __init__(self, enabled):
        self.enabled = enabled

    def __call__(self, code, text):
        return '\x1b[%sm%s\x1b[0m' % (code, text) if self.enabled else text

    def rate(self, ratio, text):
        """Green at the display's refresh rate, yellow above half of it, red below."""
        return self('32' if ratio >= .95 else '33' if ratio >= .5 else '31', text)


def number(text, default=0.0):
    try:
        return float(text)
    except (TypeError, ValueError):
        return default


def read_stats(path):
    """-> (header dict, list of sample dicts), oldest first."""
    header, samples = {}, []
    try:
        with open(path, encoding='utf-8', errors='replace') as stream:
            lines = stream.read().splitlines()
    except OSError:
        return header, samples
    for line in lines:
        parts = line.split()
        if line.startswith('#'):
            header.update(item.split('=', 1) for item in parts if '=' in item)
            continue
        if len(parts) < len(FIXED) + 1:
            continue
        sample = {name: number(value) for name, value in zip(FIXED, parts)}
        sample['phase'] = parts[len(FIXED)]
        sample.update(item.split('=', 1) for item in parts[len(FIXED) + 1:] if '=' in item)
        if sample['seconds'] > 0:
            sample['fps'] = sample['frames'] / sample['seconds']
            samples.append(sample)
    return header, samples


def graph(values, top, rows, paint):
    """Bar chart, one column a sample. values: numbers, or None where there is no data."""
    lines = []
    for row in range(rows - 1, -1, -1):
        cells = []
        for value in values:
            if value is None:
                cells.append(paint('2', '·') if row == 0 else ' ')
                continue
            eighths = max(1 if value > 0 else 0, round(min(value / top, 1.0) * rows * 8))
            cells.append(paint.rate(value / top, BLOCKS[max(0, min(8, eighths - row * 8))]))
        lines.append(''.join(cells))
    return lines


def framed_graph(values, top, rows, width, paint, strip=None):
    values = [None] * (width - len(values)) + values[-width:]
    out = []
    for index, line in enumerate(graph(values, top, rows, paint)):
        label = '%4.0f' % top if index == 0 else '%4.0f' % (top / 2) if index == rows // 2 and rows >= 4 else '    '
        out.append('  %s ┤%s' % (label, line))
    out.append('     0 └' + '─' * width)
    if strip is not None:
        strip = ' ' * (width - len(strip)) + strip[-width:]
        out.append('        ' + paint('2', strip))
    out.append('        ' + paint('2', '-%d s' % width + ' ' * (width - 7 - len(str(width))) + 'now'))
    return out


class Gpu:
    """Pi 5 only: how busy the GPU is, from the V3D driver's run-time counters.

    The counters are in debugfs, which only root can read. One helper is started
    through sudo (only if sudo needs no password) and prints them every second;
    it ends by itself when this tool exits. No counters, or no sudo: no GPU line.
    """
    FILE = '/sys/kernel/debug/dri/0/gpu_usage'

    def __init__(self):
        self.process, self.pending, self.previous, self.busy, self.jobs_per_second = None, b'', None, None, 0.0
        if not os.path.isdir('/sys/kernel/debug'):
            return
        try:
            self.process = subprocess.Popen(
                ['sudo', '-n', 'sh', '-c', 'while cat %s 2>/dev/null; do echo END; sleep 1; done' % self.FILE],
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            os.set_blocking(self.process.stdout.fileno(), False)
        except OSError:
            self.process = None

    def line(self, paint, fps=None):
        if not self.process:
            return None
        try:
            while True:
                chunk = os.read(self.process.stdout.fileno(), 65536)
                if not chunk:
                    self.process = None  # the helper ended: no counters here
                    break
                self.pending += chunk
        except BlockingIOError:
            pass
        blocks = self.pending.split(b'END\n')
        self.pending = blocks[-1]
        for block in blocks[:-1]:
            fields = {}
            for row in block.decode('ascii', 'replace').splitlines():
                parts = row.strip().strip(';').split(';')
                if parts[0] == 'timestamp' and len(parts) > 1:
                    fields['timestamp'] = int(parts[1])
                elif parts[0].startswith('v3d_') and len(parts) > 2:
                    fields[parts[0]] = int(parts[2])
                    fields['jobs_' + parts[0]] = int(parts[1])
            if 'timestamp' not in fields:
                continue
            if self.previous and fields['timestamp'] > self.previous['timestamp']:
                span = fields['timestamp'] - self.previous['timestamp']
                self.busy = {name: 100 * (value - self.previous.get(name, value)) / span
                             for name, value in fields.items() if name.startswith('v3d_')}
                self.jobs_per_second = (fields.get('jobs_v3d_render', 0) - self.previous.get('jobs_v3d_render', 0)) / (span / 1e9)
            self.previous = fields
        if not self.busy:
            return None
        render = self.busy.get('v3d_render', 0)
        text = 'GPU     drawing pixels %s   geometry %.0f%%   copies %.0f%%' % (
            paint('31' if render > 90 else '33' if render > 70 else '32', '%3.0f%% busy' % render),
            self.busy.get('v3d_bin', 0), self.busy.get('v3d_tfu', 0))
        if fps and fps > 0:
            # Each job reloads and stores the whole picture on this tile-based GPU: few is good.
            per_frame = self.jobs_per_second / fps
            text += '   jobs per frame ' + paint('31' if per_frame > 40 else '33' if per_frame > 20 else '0', '%.0f' % per_frame)
        return text


class System:
    """Temperature, power flags, per-core load and free memory of this Pi."""

    def __init__(self):
        self.previous = self.cpu_times()
        self.flags, self.flags_at = None, 0
        self.gpu = Gpu()

    @staticmethod
    def cpu_times():
        cores = {}
        try:
            with open('/proc/stat') as stream:
                for line in stream:
                    parts = line.split()
                    if parts and parts[0].startswith('cpu') and parts[0] != 'cpu':
                        values = [int(v) for v in parts[1:9]]
                        cores[parts[0]] = (sum(values), values[3] + values[4])
        except (OSError, ValueError):
            pass
        return cores

    def lines(self, paint, fps=None):
        now = self.cpu_times()
        loads = []
        for core in sorted(now, key=lambda name: int(name[3:])):
            total, idle = now[core]
            before_total, before_idle = self.previous.get(core, (total, idle))
            span = total - before_total
            busy = 100 * (1 - (idle - before_idle) / span) if span > 0 else 0
            loads.append('%s %s' % (core, paint('31' if busy > 90 else '33' if busy > 60 else '0', '%3.0f%%' % busy)))
        self.previous = now
        parts = []
        try:
            with open('/sys/class/thermal/thermal_zone0/temp') as stream:
                degrees = int(stream.read()) / 1000
            parts.append('temp ' + paint('31' if degrees >= 80 else '33' if degrees >= 70 else '0', '%.1f C' % degrees))
        except (OSError, ValueError):
            pass
        if time.time() - self.flags_at > 5:
            self.flags_at = time.time()
            try:
                text = subprocess.run(['vcgencmd', 'get_throttled'], capture_output=True, text=True, timeout=2).stdout
                self.flags = int(text.strip().split('=')[1], 16)
            except (OSError, ValueError, IndexError, subprocess.SubprocessError):
                self.flags = None
        if self.flags is not None:
            current = [name for bit, name in ((0, 'UNDER-VOLTAGE'), (1, 'FREQUENCY CAPPED'), (2, 'THROTTLED'), (3, 'TEMPERATURE LIMIT'))
                       if self.flags & (1 << bit)]
            earlier = [name for bit, name in ((16, 'under-voltage'), (17, 'frequency cap'), (18, 'throttling'), (19, 'temperature limit'))
                       if self.flags & (1 << bit)]
            parts.append('power/heat ' + (paint('31', ', '.join(current) + ' NOW') if current
                                          else paint('33', 'ok now; earlier: ' + ', '.join(earlier)) if earlier else 'ok'))
        try:
            with open('/proc/meminfo') as stream:
                info = dict(line.split(':', 1) for line in stream)
            parts.append('free memory %.0f MiB' % (int(info['MemAvailable'].split()[0]) / 1024))
        except (OSError, KeyError, ValueError):
            pass
        out = ['SYSTEM  ' + '   '.join(parts)] if parts else []
        if loads:
            out.append('CPU     ' + '   '.join(loads))
        gpu = self.gpu.line(paint, fps)
        if gpu:
            out.append(gpu)
        return out


def display_block(header, samples, width, paint):
    role = header.get('role', 'display')
    last = samples[-1]
    refresh = number(last.get('refresh'), 60) or 60
    age = time.time() - last['stamp']
    pid = header.get('pid', '')
    alive = pid.isdigit() and os.path.exists('/proc/' + pid) if os.path.isdir('/proc') else age < 5
    title = '%s  %s @ %.0f Hz' % (paint('1', role.upper()), last.get('size', '?'), refresh)
    if not alive:
        return [title + '   ' + paint('31', 'NOT RUNNING') + '  (last sample %.0f s ago; start it with: make start)' % age]
    state = 'WAITING FOR ENGINE' if last.get('waiting', '0') not in ('0', '') else 'PAUSED' if last.get('paused') == '1' else 'PLAYING'
    link = last.get('link', '?')
    link_text = paint('32', 'UP') + ' to %s' % last.get('peer', '?') if link == 'up' else paint('31', link.upper())
    if link == 'up' and number(last.get('rtt_ms')) > 0:
        link_text += ' (%.1f ms)' % number(last.get('rtt_ms'))
    where = '   t %.0f / %.0f s' % (number(last.get('time')), number(last.get('total'))) if 'time' in last else ''
    out = [title + '   phase %s%s   %s   link %s' % (last['phase'].upper(), where, state, link_text)]
    if age > 3:
        out.append('  ' + paint('31', 'no new frame for %.0f s' % age) + ' (stalled or loading)')
    fps = last['fps']
    dropped = max(0.0, refresh - fps)
    out.append('  now    %s   frame %.1f ms  (p95 %.1f, worst %.1f)   build %.1f ms' % (
        paint.rate(fps / refresh, '%5.1f fps' % fps), last['mean_ms'], last['p95_ms'], last['worst_ms'], last['render_ms']))
    out.append('  dropped %.0f of %.0f refreshes a second (%.0f%%)   cpu %.0f%% of one core   memory %.0f MiB' % (
        dropped, refresh, 100 * dropped / refresh, last['cpu'], last['rss_mib']))
    if 'rcpu_ms' in last:
        # Direct to display the page flips pace the frames, so a full rate hides the headroom:
        # the render thread's CPU time per frame (and the GPU line below) show it.
        budget = 1000.0 / refresh
        rcpu = number(last.get('rcpu_ms'))
        # green within the 75 % target, yellow up to the whole frame, red beyond
        text = '  render thread %s of %.1f ms a frame' % (
            paint('32' if rcpu <= .75 * budget else '33' if rcpu <= budget else '31', '%.1f ms' % rcpu), budget)
        if 'missed' in last:
            text += '   refreshes missed %s' % paint('31' if number(last.get('missed')) else '32', '%.0f' % number(last.get('missed')))
        out.append(text)
    recent = samples[-60:]
    seconds = sum(s['seconds'] for s in recent)
    frames = sum(s['frames'] for s in recent)
    average = frames / seconds if seconds else 0
    out.append('  last %.0f s   average %s   low %.1f   high %.1f   dropped %.0f%%' % (
        seconds, paint.rate(average / refresh, '%.1f fps' % average), min(s['fps'] for s in recent),
        max(s['fps'] for s in recent), 100 * max(0.0, 1 - average / refresh)))
    totals = []
    for name in ('tree', 'rfid', 'scan', 'system', 'title', 'video'):
        frames_text, _, seconds_text = header.get(name, '').partition('/')
        if number(seconds_text) >= 1:
            ratio = number(frames_text) / number(seconds_text) / refresh
            totals.append('%s %s (%.0f s)' % (name, paint.rate(ratio, '%.1f' % (ratio * refresh)), number(seconds_text)))
    if totals:
        out.append('  since start, fps by phase:   ' + '   '.join(totals))
    out.append('')
    strip = ''.join((PHASE_LETTER.get(s['phase'], '-').upper() if s.get('paused') == '1' else PHASE_LETTER.get(s['phase'], '-'))
                    for s in recent)
    out += framed_graph([s['fps'] for s in recent], refresh, 6, width, paint, strip)
    out.append('        ' + paint('2', 'phase: t tree  r rfid  s scan  y system  c title card  v video  (capital = paused)'))
    if role == 'primary':
        out.append('')
        out += peer_block(samples, width, paint)
    return out


def peer_block(samples, width, paint):
    """The other display, from the health report it sends the master every second."""
    last = samples[-1]
    if last.get('link') != 'up':
        return [paint('1', 'SECONDARY') + '   ' + paint('31', 'not connected') + '  (Ethernet cable, or the Pi 3B+ is not running)']
    refresh = number(last.get('peer_refresh'), 60) or 60
    fps = number(last.get('peer_fps'))
    out = ['%s  %s  %s @ %.0f Hz   (as it reports over the link)' % (paint('1', 'SECONDARY'), last.get('peer', '?'),
                                                                   last.get('peer_size', '?'), refresh)]
    out.append('  now    %s   frame %.1f ms  (worst %.1f)   dropped %.0f%%   state age %.0f ms   memory %.0f MiB' % (
        paint.rate(fps / refresh, '%5.1f fps' % fps), number(last.get('peer_frame_ms')), number(last.get('peer_worst_ms')),
        100 * max(0.0, 1 - fps / refresh), number(last.get('peer_age_ms')), number(last.get('peer_rss_mib'))))
    values = [number(s.get('peer_fps')) if s.get('link') == 'up' else None for s in samples[-60:]]
    return out + framed_graph(values, refresh, 4, width, paint)


def screen(system, paint):
    columns = shutil.get_terminal_size((80, 24)).columns
    width = max(20, min(60, columns - 10))
    out = ['%s   %s   %s' % (paint('1', 'ECE453 CRT monitor'), socket.gethostname(), time.strftime('%a %H:%M:%S')), '']
    files = sorted(set(glob.glob('/dev/shm/ece453-crt-*.stats') + glob.glob('/tmp/ece453-crt-*.stats')))
    shown, fps = False, None
    for path in files:
        header, samples = read_stats(path)
        if samples:
            out += display_block(header, samples, width, paint) + ['']
            shown = True
            if time.time() - samples[-1]['stamp'] < 3:
                fps = samples[-1]['fps']
    if not shown:
        out += [paint('31', 'The presentation is not running on this Pi.'),
                'Start it from its project folder on the Desktop with:  make start', '']
    return out + system.lines(paint, fps)


def main():
    arguments = sys.argv[1:]
    if '-h' in arguments or '--help' in arguments:
        print(__doc__.strip())
        return 0
    once = '--once' in arguments
    paint = Paint(sys.stdout.isatty() and '--no-color' not in arguments and os.environ.get('TERM', 'dumb') != 'dumb')
    system = System()
    write = lambda text: (sys.stdout.buffer.write(text.encode('utf-8')), sys.stdout.buffer.flush())
    if once:
        time.sleep(2.5)  # one interval for the per-core load and GPU figures
        system.gpu.line(paint)
        time.sleep(.1)
        write('\n'.join(screen(system, paint)) + '\n')
        return 0
    saved = None
    keys = sys.stdin.isatty()
    if keys:
        import termios
        import tty
        saved = termios.tcgetattr(sys.stdin)
        tty.setcbreak(sys.stdin.fileno())
    write('\x1b[?25l\x1b[2J')
    try:
        while True:
            lines = screen(system, paint) + ['', paint('2', 'q or Ctrl-C quits')]
            write('\x1b[H' + ''.join(line + '\x1b[K\n' for line in lines) + '\x1b[J')
            if keys:
                ready, _, _ = select.select([sys.stdin], [], [], 1.0)
                if ready and sys.stdin.read(1).lower() == 'q':
                    return 0
            else:
                time.sleep(1.0)
    except KeyboardInterrupt:
        return 0
    finally:
        if saved is not None:
            termios.tcsetattr(sys.stdin, termios.TCSADRAIN, saved)
        write('\x1b[?25h\n')


if __name__ == '__main__':
    sys.exit(main())
