#!/bin/bash
# The show's interlude and its cuts on both CRTs at once, direct to display: a
# master on the Pi 5 and the secondary on the Pi 3B+, on a private port.
#
#   tools/show_test.sh title cut1 end2       these scenarios, in this order
#   tools/show_test.sh -j 20 join            the secondary starts 20 s after the master
#   tools/show_test.sh -c title              also save one PNG of each display's title and video
#   tools/show_test.sh -n tree turn4x        the master alone (no secondary, Pi 3B+ untouched)
#   tools/show_test.sh -e "NAME=VALUE ..."   extra environment for the secondary (-m: the master),
#                                            e.g. -e LAB_FRAME_BUSY=1 (CPU+GPU time per frame)
#   tools/show_test.sh -b ...                first copy this project (and the Pi 3B+ one) to the
#                                            Pis and build them inside this run's own locks
#   PI5_TARGET=Desktop/<copy> PI3B_TARGET=Desktop/<copy> tools/show_test.sh ...
#                                            the copies to run (default: the show lane's)
#
# Scenarios (the master's arguments; the secondary only follows the link). --start 217.5 is 15 s
# before the end of SYSTEM before the first depth loads: the tree phase is then the 12 s flight plus
# the show segments' 11.5 s (FINAL; tree_show.inc: the 15 s FLY-BY only with tree.show_flyby = 1,
# then use 232.5), RFID 64 s, SCAN 23 s.
#   title   the interlude from its start: black, "Color Test 1/2", 21 s of part 1   (32 s)
#   part2   the same for part 2 (from 4:20)                                        (32 s)
#   cut1    a loop ends, the interlude starts 19 s before 4:20, the next turn is
#           searched and laid out during the video, the cut into it is measured  (75 s)
#   end2    the last 9 s of part 2 (the end of the file), then the presentation   (30 s)
#   tree    the end of SYSTEM and the cut into the next turn, no interlude        (40 s)
#   turn4x  a whole turn at 4x speed (its tree drawn), then the cut into the next (85 s)
#   join    part 1 from its start for 45 s (with -j the secondary joins mid-video)(45 s)
#
# How it runs (as tools/bench_secondary.sh): both Pis' locks are held for the
# whole run (the Pi 5's first; the Pi 3B+'s within 2 minutes or it gives up),
# every show copy and both desktops are stopped, the secondary runs through its
# launcher for the whole run and the master once per scenario, both with
# --backend drm on port 45391. Afterwards both desktops are started again (the
# Pi 3B+'s with its colour table) and the locks released.
#
# Reported per scenario: the master's log lines (Show, Video, CUT, Cut, Tree
# upload/install, Live tree, Next turn), each display's per-part video report
# (frames decoded, shown, skipped, late refreshes, decoder busy, texture upload),
# both displays' frames a second, and how closely the two CRTs showed each video
# frame: the master-clock times at which each display put frame k on screen,
# secondary minus primary.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH="ssh -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10"
SCP="scp -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -q"
PI5="${PI5_HOST:-crt-pi5}"; PI3B="${PI3B_HOST:-crt-pi3b}"
DIR5="${PI5_TARGET:-Desktop/p2_show}"; DIR3="${PI3B_TARGET:-Desktop/p2_show_rpi3b}"
PORT="${SHOW_TEST_PORT:-45391}"; JOIN=0; CAPTURE=0; ALONE=0; BUILD=0; ENV3=""; ENV5=""
while getopts "j:cnbe:m:" option; do
  case "$option" in j) JOIN="$OPTARG";; c) CAPTURE=1;; n) ALONE=1;; b) BUILD=1;; e) ENV3="$OPTARG";; m) ENV5="$OPTARG";; *) sed -n 2,38p "$0"; exit 2;; esac
done
shift $((OPTIND - 1))
[ $# -gt 0 ] || { sed -n 2,34p "$0"; exit 2; }
scenario() { # name -> "seconds|arguments"
  case "$1" in
    title)  echo "32|--show-now --show-part 1 --show-at 0";;
    part2)  echo "32|--show-now --show-part 2 --show-at 0";;
    cut1)   echo "75|--start 217.5 --show-force --show-loops 1 --show-part 1 --show-at 250";;
    end2)   echo "30|--show-now --show-part 2 --show-at 239";;
    tree)   echo "40|--start 217.5";;
    turn4x) echo "85|--start 0 --speed 4";;
    join)   echo "45|--show-now --show-part 1 --show-at 0";;
    *) return 1;;
  esac
}
TOTAL=$(( JOIN + 40 ))
for name in "$@"; do
  spec=$(scenario "$name") || { echo "unknown scenario: $name" >&2; exit 2; }
  TOTAL=$(( TOTAL + ${spec%%|*} + 30 ))
done
WORK="$(mktemp -d)"
trap 'exec 7>&- 8>&- 2>/dev/null; rm -rf "$WORK"' EXIT
hold() { # host fifo fd-number timeout: a remote "cat" under flock that ends when our end of the FIFO closes
  mkfifo "$2"
  $SSH "$1" "flock -w $4 /tmp/ece453-pi5.lock sh -c 'echo held; cat >/dev/null' || echo busy" <"$2" >"$2.out" 2>&1 &
  eval "exec $3>\"$2\""
  for i in $(seq $(( $4 + 30 ))); do
    grep -q held "$2.out" 2>/dev/null && return 0
    grep -q busy "$2.out" 2>/dev/null && return 1
    sleep 1
  done
  return 1
}
if [ $ALONE = 1 ]; then who="master alone"; elif [ "$JOIN" = 0 ]; then who="secondary from the start"; else who="secondary joins after $JOIN s"; fi
echo "== $(date '+%Y-%m-%d %H:%M:%S')  show test: $*  ($who)"
if [ $BUILD = 1 ]; then  # copy now (no lock needed), build once the locks are held
  RSYNC_EXCLUDES="--exclude build/ --exclude __pycache__/ --exclude generated/ --exclude .git --exclude .gitignore --exclude *.o --exclude *.a --exclude *.pyc --exclude *.dSYM --exclude .DS_Store --exclude .chess-build-platform --exclude opponents/"
  # Every file sent is touched on the Pi: rsync keeps the Mac's times, and a file edited
  # before the Pi's last build (but sent after it) would otherwise look older than its object.
  copy_to() { # source host dir
    local sent; sent=$(rsync -az -e "$SSH" --out-format='%n' $RSYNC_EXCLUDES "$1" "$2:$3/") || return 1
    sent=$(printf '%s\n' "$sent" | grep -v '/$' || true)   # directories are not touched
    [ -z "$sent" ] && return 0
    printf '%s\n' "$sent" | $SSH "$2" "cd \$HOME/$3 && xargs -d '\n' touch --"
  }
  copy_to "$HERE/../" "$PI5" "$DIR5" || exit 1
  if [ $ALONE = 0 ]; then python3 "$HERE/sync_rpi3b.py" >/dev/null && copy_to "$HERE/../../demo_phase2_RPI3B/" "$PI3B" "$DIR3" || exit 1; fi
fi
hold "$PI5" "$WORK/pi5" 7 1200 || { echo "Pi 5 lock not available"; exit 1; }
if [ $ALONE = 0 ]; then hold "$PI3B" "$WORK/pi3b" 8 120 || { echo "Pi 3B+ lock not available within 2 minutes; try again"; exit 1; }; fi
STOP='
for copy in "$HOME"/Desktop/demo_phase2_RPI* "$HOME"/Desktop/opt_* "$HOME"/Desktop/p2_*; do
  [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop >/dev/null 2>&1
done
systemctl is-active --quiet ece453-phase2 && sudo -n systemctl stop ece453-phase2
if systemctl is-active --quiet lightdm; then sudo -n systemctl stop lightdm; echo 1 >/tmp/ece453-show-test-desktop; else echo 0 >/tmp/ece453-show-test-desktop; fi
for i in $(seq 50); do pgrep -x Xorg >/dev/null || break; sleep 0.2; done'
$SSH "$PI5" "$STOP"; [ $ALONE = 0 ] && $SSH "$PI3B" "$STOP"
if [ $BUILD = 1 ]; then
  $SSH "$PI5" "cd \$HOME/$DIR5 && make -j4 all 2>&1 | grep -E ' error|Error ' | head -5; test -x build/phase2_primary_drm" || { echo "Pi 5 build failed"; exit 1; }
  if [ $ALONE = 0 ]; then $SSH "$PI3B" "cd \$HOME/$DIR3 && make -j2 all 2>&1 | grep -E ' error|Error ' | head -5; test -x build/phase2_secondary_drm" || { echo "Pi 3B+ build failed"; exit 1; }; fi
  echo "built"
fi
CAP3=""; CAP5=""
[ $CAPTURE = 1 ] && CAP3="LAB_SHOW_CAPTURE=/tmp/p2show_secondary" && CAP5="LAB_SHOW_CAPTURE=/tmp/p2show_primary"
start_secondary() {
  $SSH "$PI3B" "cd \$HOME/$DIR3 && rm -f /dev/shm/ece453-crt-secondary.stats /tmp/p2show_secondary_samples.txt /tmp/p2show_secondary_frames.txt /tmp/p2show_secondary_*.png && \
    wc -l < platform/generated/launcher.log > /tmp/p2show_secondary_mark 2>/dev/null; \
    (env LAB_NO_RESTART=1 LAB_SHOW_FRAME_LOG=/tmp/p2show_secondary_frames.txt $CAP3 $ENV3 timeout $TOTAL python3 platform/phase2_launcher.py --backend drm --port $PORT --seconds $(( TOTAL - 5 )) </dev/null >/dev/null 2>&1 &) && \
    (for i in \$(seq $(( TOTAL / 20 + 2 ))); do sleep 20; cat /dev/shm/ece453-crt-secondary.stats >> /tmp/p2show_secondary_samples.txt 2>/dev/null; done </dev/null >/dev/null 2>&1 &)"
}
if [ $ALONE = 0 ] && [ "$JOIN" = 0 ]; then start_secondary; sleep 12; fi
: > "$WORK/windows"
first=1
for name in "$@"; do
  spec=$(scenario "$name"); seconds=${spec%%|*}; args=${spec#*|}
  if [ $ALONE = 0 ] && [ "$JOIN" != 0 ] && [ $first = 1 ]; then ( sleep "$JOIN"; start_secondary ) & fi
  first=0
  begin=$($SSH "$PI5" date +%s)
  $SSH "$PI5" "cd \$HOME/$DIR5 && mark=\$(wc -l < platform/generated/launcher.log 2>/dev/null || echo 0); rm -f /tmp/p2show_primary_*.png; \
    env LAB_NO_RESTART=1 LAB_CUT_DETAIL=1 LAB_UPLOAD_LOG=1 LAB_SHOW_FRAME_LOG=/tmp/p2show_primary_frames.txt $CAP5 $ENV5 \
      timeout $(( seconds + 90 )) python3 platform/phase2_launcher.py --backend drm --port $PORT --seconds $seconds $args </dev/null >/dev/null 2>&1; \
    echo \"master exit \$?\"; for p in phase2_primary phase2_primary_ live_game_worke; do pkill -x \$p; done; \
    cp /dev/shm/ece453-crt-primary.stats /tmp/p2show_primary.stats 2>/dev/null; \
    tail -n +\$((mark+1)) platform/generated/launcher.log | grep -E 'CUT|Cut:|Live tree|Phase:|Completed|Next turn|Live prefetch|Tree upload|Tree install|^Show|^Video|^Slow frame|^PORTAL|rror' | cut -c1-60000" > "$WORK/$name.log" 2>&1
  end=$($SSH "$PI5" date +%s)
  $SCP "$PI5:/tmp/p2show_primary_frames.txt" "$WORK/$name.frames" 2>/dev/null || : > "$WORK/$name.frames"
  $SCP "$PI5:/tmp/p2show_primary.stats" "$WORK/$name.stats" 2>/dev/null || : > "$WORK/$name.stats"
  [ $CAPTURE = 1 ] && for kind in title video; do $SCP "$PI5:/tmp/p2show_primary_$kind.png" "$HERE/../build/show_test_primary_${name}_$kind.png" 2>/dev/null; done
  echo "$name $begin $end" >> "$WORK/windows"
done
sleep 3
if [ $ALONE = 0 ]; then
  $SSH "$PI3B" "pkill -x phase2_secondar; sleep 1; cat /dev/shm/ece453-crt-secondary.stats >> /tmp/p2show_secondary_samples.txt 2>/dev/null; \
    cd \$HOME/$DIR3 && tail -n +\$(( \$(cat /tmp/p2show_secondary_mark 2>/dev/null || echo 0) + 1 )) platform/generated/launcher.log | grep -E '^Show|^Video|rror' | cut -c1-600" > "$WORK/secondary.log" 2>&1
  $SCP "$PI3B:/tmp/p2show_secondary_samples.txt" "$WORK/secondary.samples" 2>/dev/null || : > "$WORK/secondary.samples"
  $SCP "$PI3B:/tmp/p2show_secondary_frames.txt" "$WORK/secondary.frames" 2>/dev/null || : > "$WORK/secondary.frames"
  [ $CAPTURE = 1 ] && for kind in title video; do $SCP "$PI3B:/tmp/p2show_secondary_$kind.png" "$HERE/../build/show_test_secondary_$kind.png" 2>/dev/null; done
fi
RESTORE='if [ "$(cat /tmp/ece453-show-test-desktop 2>/dev/null)" = 1 ]; then sudo -n systemctl start lightdm; fi; rm -f /tmp/ece453-show-test-desktop'
$SSH "$PI5" "$RESTORE"
[ $ALONE = 0 ] && $SSH "$PI3B" "$RESTORE; for i in \$(seq 30); do DISPLAY=:0 XAUTHORITY=\$HOME/.Xauthority xrandr --query >/dev/null 2>&1 && break; sleep 1; done; \
  cd \$HOME/$DIR3/platform && DISPLAY=:0 XAUTHORITY=\$HOME/.Xauthority python3 -c 'import dac_gamma; dac_gamma.apply(\"DPI-1\", True)' 2>/dev/null; true"
exec 7>&- 8>&-   # both locks released

python3 - "$WORK" "$@" <<'PY'
import os, statistics, sys
work, names = sys.argv[1], sys.argv[2:]
def frames(path):
    rows = []
    try:
        for line in open(path):
            p = line.split()
            if len(p) == 2: rows.append((int(p[0]), int(p[1])))
    except OSError: pass
    return rows
def stats(path, begin=None, end=None):
    rows = []
    try:
        for line in open(path):
            if line.startswith('#') or not line.strip(): continue
            p = line.split()
            if len(p) < 10: continue
            t = int(p[0])
            if begin is not None and not (begin + 2 <= t <= end): continue
            keys = dict(i.split('=', 1) for i in p[10:] if '=' in i)
            rows.append((t, float(p[1]), int(p[2]), float(p[5]), p[9], keys))
    except OSError: pass
    seen, unique = set(), []
    for r in rows:
        if r[0] in seen: continue
        seen.add(r[0]); unique.append(r)
    return unique
windows = {l.split()[0]: (int(l.split()[1]), int(l.split()[2])) for l in open(os.path.join(work, 'windows')) if l.strip()}
secondary = frames(os.path.join(work, 'secondary.frames'))
for name in names:
    print('\n--- %s' % name)
    log = open(os.path.join(work, name + '.log')).read().splitlines()
    for line in log:
        if line.startswith('CUT DETAIL'):
            cells = [c for c in line.split()[1:] if ':' in c and c.split(':')[0].lstrip('+-').isdigit()]
            slow = [c for c in cells if float(c.split(':')[1].split('/')[0]) > 20 or float(c.split(':')[1].split('/')[1].rstrip('w')) > 10]
            print('CUT DETAIL frames over 20 ms or over 10 ms of work: ' + (' '.join(slow[:40]) if slow else 'none'))
        else:
            print(line)
    for label, rows in (('primary', stats(os.path.join(work, name + '.stats'))), ('secondary', stats(os.path.join(work, 'secondary.samples'), *windows[name]))):
        if not rows: continue
        by = {}
        for t, sec, n, worst, phase, keys in rows: by.setdefault(phase, []).append((sec, n, worst, keys))
        parts = []
        for phase, items in by.items():
            secs = sum(i[0] for i in items); n = sum(i[1] for i in items)
            missed = [int(i[3]['missed']) for i in items if 'missed' in i[3]]
            rcpu = [float(i[3]['rcpu_ms']) for i in items if 'rcpu_ms' in i[3]]
            busy = [float(i[3]['busy_ms']) for i in items if 'busy_ms' in i[3]]
            parts.append('%s %.1f fps over %.0f s (worst frame %.1f ms%s%s%s)' % (phase, n / secs if secs else 0, secs, max(i[2] for i in items),
                ', missed refreshes %d' % sum(missed) if missed else '', ', render CPU %.2f ms/frame' % (sum(rcpu) / len(rcpu)) if rcpu else '',
                ', busy %.2f ms/frame (worst second %.2f)' % (sum(busy) / len(busy), max(busy)) if busy else ''))
        print('%s: %s' % (label, '; '.join(parts)))
    mine = frames(os.path.join(work, name + '.frames'))
    if mine and secondary:
        lo, hi = mine[0][0] - 1000000, mine[-1][0] + 1000000
        first_p, first_s = {}, {}
        for us, k in mine: first_p.setdefault(k, us)
        for us, k in secondary:
            if lo <= us <= hi: first_s.setdefault(k, us)
        common = sorted(set(first_p) & set(first_s))
        if common:
            d = [(first_s[k] - first_p[k]) / 1000 for k in common]; a = sorted(abs(x) for x in d)
            print('sync: %d frames on both CRTs (%d-%d); secondary minus primary %+.2f ms mean, %+.2f median; |difference| p95 %.2f ms, max %.2f ms' % (
                len(common), common[0], common[-1], statistics.mean(d), statistics.median(d), a[int(len(a) * .95)], a[-1]))
        else:
            print('sync: no frame shown by both in this window (primary %d frames, secondary %d)' % (len(first_p), len(first_s)))
if os.path.exists(os.path.join(work, 'secondary.log')):
    print('\n--- secondary (whole run)')
    print(open(os.path.join(work, 'secondary.log')).read().strip())
PY
