#!/bin/bash
# Measure the Pi 3B+ secondary display, view by view, without the Pi 5.
#
#   tools/secondary_bench.sh                     every standard point
#   tools/secondary_bench.sh rfid_b scope_r      only these points
#   tools/secondary_bench.sh -t 150              an ad-hoc point at show time 150 s
#   tools/secondary_bench.sh -s 20 ...           seconds per point (default 10)
#   tools/secondary_bench.sh -b x11 ...          in the X desktop instead (default: the
#                                                copy's display.ini [phase2] backend, drm or x11)
#   tools/secondary_bench.sh -c ...              CPU only: nothing drained (the rate as shown)
#   tools/secondary_bench.sh -e "NAME=VALUE ..." extra environment (e.g. LAB_QUALITY=...,
#                                                LAB_QUALITY_PRESET=original)
#   tools/secondary_bench.sh -a "--fps 0" ...    extra program arguments
#   tools/secondary_bench.sh -l "label" ...      label the run in the log
#   tools/secondary_bench.sh -C DIR ...          no timing: hold each point still (link_replay
#                                                --freeze) and save the canvas as DIR/NAME.png,
#                                                to compare two builds pixel for pixel
#                                                (tools/pngdiff.py A.png B.png)
#   tools/secondary_bench.sh -W DIR ...          the same, but what the window receives
#                                                (--window-capture: also when drawn straight into it)
#   PI3B_TARGET=Desktop/other_copy tools/secondary_bench.sh ...   measure another copy
#
# Each point plays a recording of the master's link traffic (build/link_replay,
# visual_lab/link/link_replay.c) into the real program, fullscreen on the CRT
# through the launcher (direct to display: build/phase2_secondary_drm; x11:
# build/phase2_secondary), from that point of the recorded show, with
# LAB_FRAME_TIMING=1: per view, the render thread's CPU time per frame, the GPU
# time (drained after each pass), busy = CPU+GPU, and refreshes missed. The
# recording is made once with "link_replay record" against a master playing
# the recorded show (see optlog/pi3b_p2.txt). Results are appended to
# tools/secondary_bench_results.txt. The device lock is held for the whole run
# (keep it under ~5 minutes: about 16 s a point); the X desktop is started
# again at the end if it was running before.
#
# Points are show times of the recorded show (224 s): tree 0-15, RFID 15-79,
# scan 79-102, system 102-224 (control 102-124, sensor 124-138, power 138-154,
# host 154-170, VGA scope 170-212, host 212-224); "link" has no master; the
# explorer points open the PCB viewer over the tree.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HOST="${PI3B_HOST:-crt-pi3b}"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH="ssh -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10"
DIR="${PI3B_TARGET:-Desktop/demo_phase2_RPI3B}"
RECORDING="${SECONDARY_RECORDING:-ece453_link_recordings/recorded_show.e453rec}"
SECONDS_EACH=10; LABEL=""; EXTRA=""; ARGS=""; ADHOC=""; MODE=1; CAPTURE=""; BACKEND=""; CAPFLAG=--capture
POINTS="link=- search=3 rfid_a=20 rfid_b=45 rfid_c=70 scan=90 control=112 sensor=130 power=145 host=158 scope_r=176 scope_g=189 scope_b=199 scope_rgb=207 crt=216 pcb=3:pcb schematic=3:schematic pcb_orbit=3:orbit"
while getopts "s:l:e:a:t:cC:W:b:" option; do
  case "$option" in
    s) SECONDS_EACH="$OPTARG";; l) LABEL="$OPTARG";; e) EXTRA="$OPTARG";; a) ARGS="$OPTARG";;
    t) ADHOC="$ADHOC at_$OPTARG=$OPTARG";; c) MODE=cpu;; C) CAPTURE="$OPTARG"; mkdir -p "$CAPTURE";;
    W) CAPTURE="$OPTARG"; CAPFLAG=--window-capture; mkdir -p "$CAPTURE";;
    b) BACKEND="$OPTARG"; [ "$BACKEND" = drm ] || [ "$BACKEND" = x11 ] || { echo "-b drm|x11" >&2; exit 2; };;
    *) sed -n 2,20p "$0"; exit 2;;
  esac
done
shift $((OPTIND - 1))
if [ -n "$ADHOC" ]; then CHOSEN="$ADHOC"
elif [ $# -gt 0 ]; then
  CHOSEN=""
  for want in "$@"; do
    found=""; for point in $POINTS; do [ "${point%%=*}" = "$want" ] && found="$point"; done
    [ -n "$found" ] || { echo "unknown point: $want (have: $POINTS)" >&2; exit 2; }
    CHOSEN="$CHOSEN $found"
  done
else CHOSEN="$POINTS"; fi

REMOTE='
set -u
cd "$HOME/'"$DIR"'" || exit 1
[ -x build/link_replay ] || { echo "build/link_replay missing: deploy first"; exit 1; }
[ -f "$HOME/'"$RECORDING"'" ] || { echo "no recording at ~/'"$RECORDING"'"; exit 1; }
exec 9>/tmp/ece453-pi5.lock; flock 9   # one display user on this Pi at a time, for the whole run
backend="'"$BACKEND"'"
[ -n "$backend" ] || backend=$(python3 -c "import configparser;c=configparser.ConfigParser(inline_comment_prefixes=(\"#\",\";\"));c.read(\"platform/display.ini\");print(c.get(\"phase2\",\"backend\",fallback=\"x11\").strip())")
[ "$backend" = drm ] && [ ! -x build/phase2_secondary_drm ] && { echo "no build/phase2_secondary_drm in '"$DIR"' (run make)"; exit 1; }
desktop_was=$(systemctl is-active lightdm 2>/dev/null || true)
[ "$backend" = x11 ] && [ "$desktop_was" != active ] && { sudo -n systemctl start lightdm 9>&-; sleep 8; }
export DISPLAY=:0 XAUTHORITY=$HOME/.Xauthority
for copy in "$HOME"/Desktop/demo_phase2_RPI3B "$HOME"/Desktop/p2_*_rpi3b; do
  [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop >/dev/null 2>&1
done
for point in '"$CHOSEN"'; do
  name=${point%%=*}; spec=${point#*=}; at=${spec%%:*}; extra=""; [ "$spec" != "$at" ] && extra=${spec#*:}
  args="--master 127.0.0.1 --port 45360 --seconds '"$SECONDS_EACH"' '"$ARGS"'"; freeze=""
  [ -n "'"$CAPTURE"'" ] && { args="--master 127.0.0.1 --port 45360 '"$CAPFLAG"' /tmp/ece453-capture-$name.png '"$ARGS"'"; freeze="--freeze"; rm -f /tmp/ece453-capture-$name.png; }
  case "$extra" in
    pcb) args="$args --pcb-viewer rfid";;
    schematic) args="$args --pcb-viewer rfid --pcb-tab schematic";;
    orbit) args="$args --pcb-viewer rfid --pcb-orbit 0.6";;
  esac
  [ "$at" = "-" ] && args="--master 127.0.0.1 --port 45361 --seconds '"$SECONDS_EACH"' '"$ARGS"'"
  pkill -x link_replay 2>/dev/null
  if [ "$at" != "-" ]; then
    build/link_replay serve --in "$HOME/'"$RECORDING"'" --show "$at" --once --port 45360 $freeze > /tmp/ece453-replay.log 2>&1 &
    replay=$!; sleep 0.5
  fi
  mkdir -p platform/generated; before=$(wc -l < platform/generated/launcher.log 2>/dev/null || echo 0)
  timing_mode='"$MODE"'; [ -n "'"$CAPTURE"'" ] && timing_mode=0
  env LAB_NO_RESTART=1 LAB_FRAME_TIMING=$timing_mode '"$EXTRA"' timeout $(('"$SECONDS_EACH"' + 60)) \
      python3 platform/phase2_launcher.py --backend $backend $args >/dev/null 2>&1 9>&-
  status=$?
  [ "$at" != "-" ] && { kill $replay 2>/dev/null; wait $replay 2>/dev/null; }
  pkill -x phase2_secondar 2>/dev/null
  [ $status = 0 ] || echo "    (the program ended with status $status; see platform/generated/launcher.log)"
  tail -n +$((before + 1)) platform/generated/launcher.log | grep -E "^TIMING total" | sed "s/^TIMING total /  $name@$at /"
done
if [ "$desktop_was" = active ] && [ "$(systemctl is-active lightdm 2>/dev/null)" != active ]; then sudo -n systemctl start lightdm 9>&-; fi
if [ "$desktop_was" != active ] && [ "$(systemctl is-active lightdm 2>/dev/null)" = active ]; then sudo -n systemctl stop lightdm; fi
echo "  (backend $backend; X desktop was $desktop_was, now $(systemctl is-active lightdm 2>/dev/null))"
'
if [ -n "$CAPTURE" ]; then
  $SSH "$HOST" "$REMOTE"
  for point in $CHOSEN; do
    name=${point%%=*}
    scp -q -i "$KEY" -o IdentitiesOnly=yes -o BatchMode=yes "$HOST:/tmp/ece453-capture-$name.png" "$CAPTURE/$name.png" \
      && echo "  $CAPTURE/$name.png" || echo "  $name: no capture"
  done
  exit 0
fi
{
  echo "== $(date '+%Y-%m-%d %H:%M:%S')  ${LABEL:-unlabelled}  [${DIR}] ${EXTRA:+[env $EXTRA]} ${ARGS:+[args $ARGS]} timing=$MODE"
  $SSH "$HOST" "$REMOTE"
} | tee -a "$HERE/secondary_bench_results.txt"
