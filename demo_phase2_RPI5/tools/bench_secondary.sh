#!/bin/bash
# Measure the Pi 3B+ secondary display in each of its views, driven by a master on the Pi 5.
#
#   tools/bench_secondary.sh                 every view
#   tools/bench_secondary.sh rfid scope      only these views
#   tools/bench_secondary.sh -s 20 ...       seconds per view (default 15)
#   tools/bench_secondary.sh -e "NAME=VALUE ..." ...   extra environment for the secondary
#   tools/bench_secondary.sh -m "NAME=VALUE ..." ...   extra environment for the master
#   tools/bench_secondary.sh -l "label" ...  label the run in the log
#   PI5_TARGET=Desktop/<copy> PI3B_TARGET=Desktop/<copy> tools/bench_secondary.sh ...
#                                            the copies to run (default: the live ones)
#
# The secondary's views and where the recorded show (224 s) has them:
#   board   tree 0-15 and scan 79-102     rfid    15-79
#   system  102-170 and 212-224           scope   170-212 (the raster inspection)
# How it runs: both Pis' locks are held for the whole run (a few minutes; the
# Pi 5's is taken first, the Pi 3B+'s within 2 minutes or the run gives up).
# Each Pi's shows and desktop are stopped. The Pi 3B+ runs its secondary
# through its launcher (its display.ini backend) with LAB_FRAME_BUSY=1 for the
# whole run; the Pi 5 runs its master (recorded show, link on, a private port,
# --backend drm) from each view's point in turn, and the secondary reconnects
# to each. Then both desktops are started again (the Pi 3B+'s with its colour
# table, as its launcher used to give it). The secondary's own statistics,
# one sample a second, are grouped by view by their time stamps:
#   fps, frame ms (worst)  frames presented and the interval between them
#   rcpu ms                the render thread's CPU time per frame
#   busy ms                CPU work plus GPU work per frame (the frame waits for the GPU)
#   missed                 refreshes that showed an old frame again
# Results are appended to tools/bench_results.txt.
set -uo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH="ssh -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10"
PI5="${PI5_HOST:-crt-pi5}"; PI3B="${PI3B_HOST:-crt-pi3b}"
DIR5="${PI5_TARGET:-Desktop/demo_phase2_RPI5}"; DIR3="${PI3B_TARGET:-Desktop/demo_phase2_RPI3B}"
SECONDS_EACH=15; EXTRA3="LAB_FRAME_BUSY=1"; EXTRA5=""; LABEL=""; PORT="${BENCH_PORT:-45372}"
VIEWS="board_tree=1 rfid=30 board_scan=82 system=120 scope=176 system_end=212"
while getopts "s:e:m:l:" option; do
  case "$option" in
    s) SECONDS_EACH="$OPTARG";; e) EXTRA3="LAB_FRAME_BUSY=1 $OPTARG";; m) EXTRA5="$OPTARG";; l) LABEL="$OPTARG";;
    *) sed -n 2,32p "$0"; exit 2;;
  esac
done
shift $((OPTIND - 1))
CHOSEN="$VIEWS"
if [ $# -gt 0 ]; then
  CHOSEN=""
  for want in "$@"; do
    for view in $VIEWS; do case "${view%%=*}" in "$want"|"${want}_"*) CHOSEN="$CHOSEN $view";; esac; done
  done
  [ -n "$CHOSEN" ] || { echo "unknown view (have: $VIEWS)" >&2; exit 2; }
fi
COUNT=$(echo $CHOSEN | wc -w | tr -d ' ')
TOTAL=$(( COUNT * (SECONDS_EACH + 8) + 25 ))
WORK="$(mktemp -d)"
trap 'exec 7>&- 8>&- 2>/dev/null; rm -rf "$WORK"' EXIT

# Hold a Pi's lock: a remote "cat" under flock that ends when our end of the FIFO closes.
hold() { # host fifo fd-number timeout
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
echo "== $(date '+%Y-%m-%d %H:%M:%S')  secondary views ${LABEL:+ $LABEL}  [secondary env $EXTRA3${EXTRA5:+; master env $EXTRA5}]" | tee -a "$HERE/bench_results.txt"
hold "$PI5" "$WORK/pi5" 7 900 || { echo "Pi 5 lock not available"; exit 1; }
hold "$PI3B" "$WORK/pi3b" 8 120 || { echo "Pi 3B+ lock not available within 2 minutes; try again"; exit 1; }

# Both locks held. Stop what shows on both; remember which desktop to start again.
STOP='
for copy in "$HOME"/Desktop/demo_phase2_RPI* "$HOME"/Desktop/opt_* "$HOME"/Desktop/p2_*; do
  [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop >/dev/null 2>&1
done
systemctl is-active --quiet ece453-phase2 && sudo -n systemctl stop ece453-phase2
if systemctl is-active --quiet lightdm; then sudo -n systemctl stop lightdm; echo 1 >/tmp/ece453-bench-desktop; else echo 0 >/tmp/ece453-bench-desktop; fi
for i in $(seq 50); do pgrep -x Xorg >/dev/null || break; sleep 0.2; done'
$SSH "$PI5" "$STOP"; $SSH "$PI3B" "$STOP"

# The secondary for the whole run, its statistics file saved every 20 s (it keeps 120 s).
$SSH "$PI3B" "cd \$HOME/$DIR3 && rm -f /dev/shm/ece453-crt-secondary.stats /tmp/ece453-secondary-samples.txt && \
  (env LAB_NO_RESTART=1 $EXTRA3 timeout $TOTAL python3 platform/phase2_launcher.py --port $PORT --seconds $(( TOTAL - 5 )) </dev/null >/dev/null 2>&1 &) && \
  (for i in \$(seq $(( TOTAL / 20 + 2 ))); do sleep 20; cat /dev/shm/ece453-crt-secondary.stats >> /tmp/ece453-secondary-samples.txt 2>/dev/null; done </dev/null >/dev/null 2>&1 &)"
sleep 6
# The master, from each view's point in turn; the time window of each is noted.
: > "$WORK/windows"
for view in $CHOSEN; do
  name=${view%%=*}; at=${view#*=}
  begin=$($SSH "$PI5" date +%s)
  $SSH "$PI5" "cd \$HOME/$DIR5 && env LAB_NO_RESTART=1 $EXTRA5 timeout $(( SECONDS_EACH + 60 )) python3 platform/phase2_launcher.py --backend drm --recorded --start $at --seconds $SECONDS_EACH --port $PORT </dev/null >/dev/null 2>&1; \
    for p in phase2_primary phase2_primary_ live_game_worke; do pkill -x \$p; done"
  end=$($SSH "$PI5" date +%s)
  echo "$name $at $begin $end" >> "$WORK/windows"
done
sleep 3
$SSH "$PI3B" "pkill -x phase2_secondar; sleep 1; cat /dev/shm/ece453-crt-secondary.stats >> /tmp/ece453-secondary-samples.txt 2>/dev/null; cat /tmp/ece453-secondary-samples.txt" > "$WORK/samples"
# Start the desktops again where this run stopped them (the Pi 3B+'s with its colour table).
RESTORE='if [ "$(cat /tmp/ece453-bench-desktop 2>/dev/null)" = 1 ]; then sudo -n systemctl start lightdm; fi; rm -f /tmp/ece453-bench-desktop'
$SSH "$PI5" "$RESTORE"
$SSH "$PI3B" "$RESTORE; for i in \$(seq 30); do DISPLAY=:0 XAUTHORITY=\$HOME/.Xauthority xrandr --query >/dev/null 2>&1 && break; sleep 1; done; \
  cd \$HOME/$DIR3/platform && DISPLAY=:0 XAUTHORITY=\$HOME/.Xauthority python3 -c 'import dac_gamma; dac_gamma.apply(\"DPI-1\", True)' 2>/dev/null; true"
exec 7>&- 8>&-   # both locks released

python3 - "$WORK/windows" "$WORK/samples" <<'PY' | tee -a "$HERE/bench_results.txt"
import sys
windows = [l.split() for l in open(sys.argv[1]) if l.strip()]
seen, samples = set(), []
for line in open(sys.argv[2]):
    if line.startswith('#') or not line.strip():
        continue
    p = line.split()
    if len(p) < 10 or (p[0], p[1]) in seen:
        continue
    seen.add((p[0], p[1]))
    keys = dict(i.split('=', 1) for i in p[10:] if '=' in i)
    samples.append(dict(t=int(p[0]), sec=float(p[1]), frames=int(p[2]), mean=float(p[3]), worst=float(p[5]),
                        cpu=float(p[7]), phase=p[9], link=keys.get('link'), rcpu=float(keys.get('rcpu_ms', 'nan')),
                        busy=float(keys.get('busy_ms', 'nan')), missed=keys.get('missed')))
print('view          at(s)  samples   fps    frame ms (worst)   rcpu ms (worst)   busy ms (worst)   missed   cpu')
for name, at, begin, end in windows:
    rows = [s for s in samples if int(begin) + 6 <= s["t"] <= int(end) - 2 and s['link'] == 'up']
    if not rows:
        print('%-12s %6s   no samples with the link up' % (name, at)); continue
    secs = sum(r['sec'] for r in rows); frames = sum(r['frames'] for r in rows)
    rc = [r['rcpu'] for r in rows if r['rcpu'] == r['rcpu']]; bz = [r['busy'] for r in rows if r['busy'] == r['busy']]
    missed = [int(r['missed']) for r in rows if r['missed'] is not None]
    print('%-12s %6s   %4d   %6.1f   %6.1f (%5.1f)    %5.2f (%5.2f)     %5.2f (%5.2f)    %5s   %3.0f%%' % (
        name, at, len(rows), frames / secs, 1000 * secs / frames, max(r['worst'] for r in rows),
        sum(rc) / len(rc) if rc else float('nan'), max(rc) if rc else float('nan'),
        sum(bz) / len(bz) if bz else float('nan'), max(bz) if bz else float('nan'),
        str(sum(missed)) if missed else '-', sum(r['cpu'] for r in rows) / len(rows)))
PY
