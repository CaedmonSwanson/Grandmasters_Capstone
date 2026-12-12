#!/bin/bash
# Measure the Pi 5 primary display at fixed points of the recorded show.
#
#   tools/bench.sh                    every standard point
#   tools/bench.sh rfid_mid system_a  only these points
#   tools/bench.sh -l "after far cull" tree_pv    label the run in the log
#   tools/bench.sh -t 37.5            an ad-hoc point at 37.5 s of the recorded show
#   tools/bench.sh -r ...             afterwards start again the show that was running
#                                     before (the show service, or the X show); without
#                                     -r nothing is restarted except the desktop, if the
#                                     run had to stop it
#   tools/bench.sh -e "NAME=VALUE ..." ...   extra environment for the program
#   tools/bench.sh -a "--speed 2" ... extra arguments for the program
#   tools/bench.sh -s 20 ...          seconds to run each point (default 7)
#   tools/bench.sh -v ...             also print every one-second sample
#   tools/bench.sh -b x11 ...         measure in the X desktop instead (default: the
#                                     copy's display.ini [phase2] backend, drm or x11)
#   tools/bench.sh -L -t 10 -s 40     a LIVE game (real engine) instead of the
#                                     recorded show, played from 10 s for 40 s
#   PI5_TARGET=Desktop/other_copy tools/bench.sh ...   measure another copy of
#                                     the project on the Pi (see deploy.sh)
#
# Each point runs the real program fullscreen on the CRT through the launcher,
# exactly as the show does (direct to display: build/phase2_primary_drm, the X
# desktop stopped for the run; x11: in the desktop with the colour compositor),
# with the recorded search and no network link, playing from that point for a
# few seconds. Reported, over the run's seconds after the first:
#   fps / frame ms (worst)   frames actually presented, from the program's own statistics
#   cpu  ms/frame            the whole process (all threads)
#   rcpu ms/frame            the render thread alone (the frame's CPU work)
#   gpu  %                   how busy the GPU's pixel stage was (V3D counters; with
#                            frames paced at 70 Hz this, not fps, shows the headroom)
#   jobs/frame               GPU jobs per presented frame (each reloads and stores
#                            the whole picture on this tile-based GPU)
#   missed                   refreshes that showed an old frame again (direct to display)
# Results are appended to tools/bench_results.txt. Every copy of the
# presentation on the Pi is stopped for the measurement. The X desktop, if the
# run stopped it, is started again; the show itself only with -r.
#
# Points are seconds on the --recorded timeline (224 s): tree 0-15, RFID 15-79,
# scan 79-102, system 102-224 (see POINTS; edit freely).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HOST="${PI5_HOST:-crt-pi5}"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH="ssh -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10"
DIR="${PI5_TARGET:-Desktop/demo_phase2_RPI5}"   # another copy of the project on the Pi can be measured
SECONDS_EACH="${BENCH_SECONDS:-7}"
POINTS="tree_a=3 tree_b=8 tree_c=13 rfid_a=20 rfid_b=45 rfid_c=70 scan=90 system_a=106 system_b=135 system_c=170 system_d=205"

LABEL=""; RESTART=0; EXTRA=""; ADHOC=""; ARGS=""; VERBOSE=0; SOURCE="--recorded"; BACKEND=""
while getopts "l:rkt:e:a:s:vLb:" option; do
  case "$option" in
    l) LABEL="$OPTARG";; r) RESTART=1;; k) ;; t) ADHOC="$ADHOC at_$OPTARG=$OPTARG";; e) EXTRA="$OPTARG";;
    a) ARGS="$OPTARG";; s) SECONDS_EACH="$OPTARG";; v) VERBOSE=1;; L) SOURCE="";;
    b) BACKEND="$OPTARG"; [ "$BACKEND" = drm ] || [ "$BACKEND" = x11 ] || { echo "-b drm|x11" >&2; exit 2; };;
    *) sed -n 2,25p "$0"; exit 2;;
  esac
done
shift $((OPTIND - 1))
if [ -n "$ADHOC" ]; then CHOSEN="$ADHOC"
elif [ $# -gt 0 ]; then
  CHOSEN=""
  for want in "$@"; do
    found=""
    for point in $POINTS; do [ "${point%%=*}" = "$want" ] && found="$point"; done
    [ -n "$found" ] || { echo "unknown point: $want (have: $POINTS)" >&2; exit 2; }
    CHOSEN="$CHOSEN $found"
  done
else CHOSEN="$POINTS"; fi

REMOTE='
set -u
exec 9>/tmp/ece453-pi5.lock; flock 9   # one build or measurement on this Pi at a time
# (Anything started again at the end is started with this descriptor closed, "9>&-":
# it would otherwise inherit the lock and hold it for as long as it runs.)
cd "$HOME/'"$DIR"'" || exit 1
backend="'"$BACKEND"'"
[ -n "$backend" ] || backend=$(sed -n "s/^backend[ \t]*=[ \t]*//p" platform/display.ini | tail -n 1)
[ -n "$backend" ] || backend=x11
[ "$backend" = drm ] && [ ! -x build/phase2_primary_drm ] && { echo "no build/phase2_primary_drm in '"$DIR"' (run make)"; exit 1; }
# What runs now, so that exactly that is started again afterwards.
service_was=$(systemctl is-active ece453-phase2 2>/dev/null || true)
desktop_was=$(systemctl is-active lightdm 2>/dev/null || true)
x_show_was=0; pgrep -x phase2_primary >/dev/null && x_show_was=1
export DISPLAY=:0 XAUTHORITY=$HOME/.Xauthority
# Every copy of the project on this Pi is stopped first: a launcher left running
# anywhere would restart its program in the middle of the measurement.
# Twice, a moment apart: a show that another measurement has just restarted may
# not have recorded its launcher yet the first time round.
[ "$service_was" = active ] && sudo -n systemctl stop ece453-phase2
for pass in 1 2; do
  for copy in "$HOME"/Desktop/demo_phase2_RPI5 "$HOME"/Desktop/opt_* "$HOME"/Desktop/p2_*; do
    [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop >/dev/null 2>&1
  done
  [ $pass = 1 ] && sleep 1.5
done
stopped_desktop=0
if [ "$backend" = drm ] && [ "$desktop_was" = active ]; then
  pkill -f "interlude[.]py director" 2>/dev/null   # the desktop show loop; the desktop brings it back
  sudo -n systemctl stop lightdm && stopped_desktop=1
  for i in $(seq 50); do pgrep -x Xorg >/dev/null || break; sleep 0.2; done
fi
# The v3d device is not always dri/0 (without a desktop it is dri/1): find it by name.
V3D=$(for d in /sys/kernel/debug/dri/*; do sudo -n grep -qs "^v3d" $d/name && { echo $d; break; }; done)
gpu() { sudo -n cat ${V3D:-/sys/kernel/debug/dri/0}/gpu_usage 2>/dev/null | awk -F";" "/^timestamp/{t=\$2} /^v3d_render/{j=\$2; r=\$3} /^v3d_bin/{b=\$3} END{print t+0, r+0, j+0, b+0}"; }
echo "backend $backend"
for point in '"$CHOSEN"'; do
  name=${point%%=*}; at=${point#*=}
  rm -f /dev/shm/ece453-crt-primary.stats
  ( while :; do echo "$(date +%s.%N) $(gpu)"; sleep 0.5; done ) > /tmp/ece453-bench-gpu.txt 2>/dev/null &
  sampler=$!
  # LAB_NO_RESTART: a build that crashes must end the run, not be restarted or replaced by the
  # fallback demo. The time limit covers a program that hangs; leftovers are removed by name.
  env LAB_NO_RESTART=1 '"$EXTRA"' timeout $(('"$SECONDS_EACH"' + 90)) python3 platform/phase2_launcher.py --backend $backend '"$SOURCE"' --single --start "$at" --seconds '"$SECONDS_EACH"' '"$ARGS"' >/dev/null 2>&1
  status=$?
  kill $sampler 2>/dev/null; wait $sampler 2>/dev/null
  for leftover in phase2_primary phase2_primary_ live_game_worke; do pkill -x $leftover 2>/dev/null; done
  [ $status = 0 ] || echo "    (the program ended with status $status: crashed, or hit the time limit; see the launcher log)"
  python3 - "$name" "$at" '"$VERBOSE"' <<"PY"
import sys
name, at, verbose = sys.argv[1], sys.argv[2], sys.argv[3] == "1"
rows = []
try:
    for line in open("/dev/shm/ece453-crt-primary.stats"):
        if not line.startswith("#"):
            p = line.split()
            keys = dict(i.split("=", 1) for i in p[10:] if "=" in i)
            rows.append((float(p[1]), int(p[2]), float(p[4]), float(p[5]), float(p[7]), p[9], float(p[0]),
                         float(keys.get("rcpu_ms", "nan")), keys.get("missed"), keys.get("flips"), float(keys.get("busy_ms", "nan"))))
            if verbose:
                print("    show %7s s  %-6s %6.1f fps   frame %6.1f ms (worst %6.1f)   cpu %3.0f%%   rcpu %5.2f ms   missed %s" % (
                    keys.get("time", "?"), p[9], int(p[2]) / float(p[1]), float(p[3]), float(p[5]), float(p[7]),
                    float(keys.get("rcpu_ms", "nan")), keys.get("missed", "-")))
except OSError:
    pass
rows = rows[1:] if len(rows) > 2 else rows   # the first second includes start-up
if not rows:
    print("%-10s %7s   no statistics (did the program start? see make log)" % (name, at))
else:
    seconds = sum(r[0] for r in rows); frames = sum(r[1] for r in rows)
    # GPU load over the same seconds the frame statistics cover.
    samples = []
    try:
        for line in open("/tmp/ece453-bench-gpu.txt"):
            p = line.split()
            if len(p) == 5 and float(p[1]) > 0:
                samples.append((float(p[0]), float(p[1]), float(p[2]), float(p[3]), float(p[4])))
    except (OSError, ValueError):
        pass
    window = [g for g in samples if rows[0][6] - rows[0][0] <= g[0] <= rows[-1][6] + 1]
    ok = len(window) > 1 and window[-1][1] > window[0][1]
    gpu = "%3.0f%%" % (100 * (window[-1][2] - window[0][2]) / (window[-1][1] - window[0][1])) if ok else "  ?"
    gpu_bin = "%3.0f%%" % (100 * (window[-1][4] - window[0][4]) / (window[-1][1] - window[0][1])) if ok else "  ?"
    jobs = "%5.1f" % ((window[-1][3] - window[0][3]) / max(1e-9, (window[-1][0] - window[0][0]) * frames / seconds)) if len(window) > 1 else "    ?"
    cpu = sum(r[4] for r in rows) / len(rows)
    rcpu = [r[7] for r in rows if r[7] == r[7]]
    missed = [int(r[8]) for r in rows if r[8] is not None]
    busy = [r[10] for r in rows if r[10] == r[10]]
    print("%-10s %6s  %-6s %6.1f fps   frame %6.1f ms (worst %6.1f)   cpu %3.0f%% = %5.1f ms/frame   rcpu %5.2f ms (worst s %5.2f)   gpu %s (bin %s)   jobs/frame %s   missed %s" % (
        name, at, rows[-1][5], frames / seconds, 1000 * seconds / frames, max(r[3] for r in rows),
        cpu, cpu / 100 * 1000 * seconds / frames, sum(rcpu) / len(rcpu) if rcpu else float("nan"), max(rcpu) if rcpu else float("nan"),
        gpu, gpu_bin, jobs, ("%d in %.0f s" % (sum(missed), seconds)) if missed else "-")
          + ("   busy %5.2f ms (worst s %5.2f)" % (sum(busy) / len(busy), max(busy)) if busy else ""))
PY
done
rm -f /tmp/ece453-bench-gpu.txt
# The desktop comes back if this run stopped it; the show only with -r (the lock is not passed on: 9>&-).
if [ "$stopped_desktop" = 1 ]; then
  sudo -n systemctl start lightdm 9>&-
fi
if [ '"$RESTART"' = 1 ] && [ "$service_was" = active ]; then
  sudo -n systemctl start ece453-phase2 9>&-
elif [ '"$RESTART"' = 1 ] && [ "$x_show_was" = 1 ] && [ "$(systemctl is-active lightdm)" = active ]; then
  ( cd "$HOME/Desktop/demo_phase2_RPI5" && setsid -f python3 platform/phase2_launcher.py --backend x11 </dev/null >/dev/null 2>&1 9>&- )
fi
true
'
{
  echo "== $(date '+%Y-%m-%d %H:%M:%S')  ${LABEL:-unlabelled}  ${EXTRA:+[env $EXTRA]}"
  echo "point      at(s)  phase    rate"
  $SSH "$HOST" "$REMOTE"
} | tee -a "$HERE/bench_results.txt"
