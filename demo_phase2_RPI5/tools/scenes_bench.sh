#!/bin/bash
# scenes_a lane's measurement script (phase 2, 2026-11-15). Same procedure as
# tools/bench.sh (device lock, every copy stopped, desktop stopped for the run
# and started again, launcher --backend drm, --single), and in addition, every
# second of each run:
#   rcpu     render-thread CPU ms per frame (program statistics)
#   gpu r/b  OUR process's GPU time per presented frame on the render and the
#            bin queue, from /sys/kernel/debug/dri/0/gpu_pid_usage
#   the program's own "Tree cost", "RFID cost", "Tree thinning" lines
#            (tree.cost_log / rfid.cost_log / tree.lod_log) from launcher.log
# Several settings in one lock:  -e "LAB_QUALITY=a=1" -e "LAB_QUALITY=a=1,b=2"
#   tools/scenes_bench.sh [-L] [-s seconds] [-e ENV]... [-l label] POINT_SECONDS...
# Output is appended to tools/scenes_bench_results.txt (not in git).
set -uo pipefail
HOST="${PI5_HOST:-crt-pi5}"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH="ssh -i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=10"
DIR="${PI5_TARGET:-Desktop/p2_scenes_a}"
SECONDS_EACH=7; CONFIGS=(); ARGS=""; SOURCE="--recorded"; LABEL=""
while getopts "s:e:a:Ll:" o; do
  case "$o" in s) SECONDS_EACH="$OPTARG";; e) CONFIGS+=("$OPTARG");; a) ARGS="$OPTARG";; L) SOURCE="";; l) LABEL="$OPTARG";; *) exit 2;; esac
done
[ ${#CONFIGS[@]} -gt 0 ] || CONFIGS=("X=0")
CONFLIST=""; for c in "${CONFIGS[@]}"; do CONFLIST="$CONFLIST '$c'"; done
shift $((OPTIND-1))
POINTS="$*"
OUT="$(dirname "$0")/scenes_bench_results.txt"
REMOTE='
set -u
exec 9>/tmp/ece453-pi5.lock; flock 9
cd "$HOME/'"$DIR"'" || exit 1
[ -x build/phase2_primary_drm ] || { echo "no build/phase2_primary_drm"; exit 1; }
service_was=$(systemctl is-active ece453-phase2 2>/dev/null || true)
desktop_was=$(systemctl is-active lightdm 2>/dev/null || true)
export DISPLAY=:0 XAUTHORITY=$HOME/.Xauthority
[ "$service_was" = active ] && sudo -n systemctl stop ece453-phase2
for pass in 1 2; do
  for copy in "$HOME"/Desktop/demo_phase2_RPI5 "$HOME"/Desktop/opt_* "$HOME"/Desktop/p2_*; do
    [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop >/dev/null 2>&1
  done
  [ $pass = 1 ] && sleep 1.5
done
stopped_desktop=0
if [ "$desktop_was" = active ]; then
  sudo -n systemctl stop lightdm && stopped_desktop=1
  for i in $(seq 50); do pgrep -x Xorg >/dev/null || break; sleep 0.2; done
fi
echo "backend drm (desktop was $desktop_was, service was $service_was)"
for conf in '"$CONFLIST"'; do
for at in '"$POINTS"'; do
  echo "== config [$conf] point $at"
  rm -f /dev/shm/ece453-crt-primary.stats
  logsize=$(stat -c %s platform/generated/launcher.log 2>/dev/null || echo 0)
  ( while :; do
      pid=0; n=0
      for p in $(pgrep -x phase2_primary) $(pgrep -x phase2_primary_); do n=$((n+1)); [ "$(readlink /proc/$p/cwd)" = "$HOME/'"$DIR"'" ] && pid=$p; done
      echo "T $(date +%s.%N) $pid $n"
      sudo -n cat /sys/kernel/debug/dri/0/gpu_pid_usage 2>/dev/null | grep -E "^v3d_(render|bin)" | sed "s/^/P /"
      sudo -n cat /sys/kernel/debug/dri/0/gpu_usage 2>/dev/null | grep -E "^v3d_(render|bin)" | sed "s/^/G /"
      sleep 0.25
    done ) > /tmp/sa-gpu.txt 2>/dev/null &
  sampler=$!
  env LAB_NO_RESTART=1 $conf timeout $(('"$SECONDS_EACH"' + 90)) python3 platform/phase2_launcher.py --backend drm '"$SOURCE"' --single --start "$at" --seconds '"$SECONDS_EACH"' '"$ARGS"' >/dev/null 2>&1
  status=$?
  kill $sampler 2>/dev/null; wait $sampler 2>/dev/null
  for leftover in phase2_primary phase2_primary_ live_game_worke; do pkill -x $leftover 2>/dev/null; done
  [ $status = 0 ] || echo "    (status $status)"
  tail -c +$((logsize+1)) platform/generated/launcher.log > /tmp/sa-log.txt
  python3 - "$at" <<"PY"
import sys, re
at = sys.argv[1]
rows = []
try:
    for line in open("/dev/shm/ece453-crt-primary.stats"):
        if line.startswith("#"): continue
        p = line.split()
        kv = dict(i.split("=", 1) for i in p[10:] if "=" in i)
        rows.append(dict(unix=float(p[0]), secs=float(p[1]), frames=int(p[2]), mean=float(p[3]), worst=float(p[5]),
                         submit=float(p[6]), cpu=float(p[7]), phase=p[9], show=kv.get("time", "?"),
                         rcpu=float(kv.get("rcpu_ms", "nan")), missed=kv.get("missed", "-"),
                         passes=" ".join("%s=%s" % (k[2:], v) for k, v in kv.items() if k.startswith("p_"))))
except OSError:
    pass
# GPU samples: per time, cumulative render/bin runtime (ns) of our pid and of the whole GPU.
samples = []; cur = None
for line in open("/tmp/sa-gpu.txt"):
    p = line.split()
    if not p: continue
    if p[0] == "T":
        cur = dict(t=float(p[1]), pid=p[2], n=int(p[3]) if len(p) > 3 else 1, our={"v3d_render": None, "v3d_bin": None}, all={}); samples.append(cur)
    elif p[0] == "P" and cur:
        f = p[1].split(";")
        # QUEUE;PID;JOBS;RUNTIME;ACTIVE (pid field may be separated by , or ;)
        f = re.split("[;,]", p[1])
        if len(f) >= 4 and f[1] == cur["pid"]:
            cur["our"][f[0]] = (cur["our"].get(f[0]) or 0) + int(f[3])
    elif p[0] == "G" and cur:
        f = p[1].split(";"); cur["all"][f[0]] = int(f[2])
def gpu_between(t0, t1, frames):
    inside = [s for s in samples if t0 <= s["t"] <= t1 and s["our"]["v3d_render"] is not None]
    if len(inside) < 2 or frames <= 0: return "   ?  /   ?  ", "  ?  "
    a, b = inside[0], inside[-1]; span = b["t"] - a["t"]; per = frames * span / (t1 - t0)
    r = (b["our"]["v3d_render"] - a["our"]["v3d_render"]) / 1e6 / per
    bn = ((b["our"].get("v3d_bin") or 0) - (a["our"].get("v3d_bin") or 0)) / 1e6 / per
    # the busiest quarter second, per frame at the frame rate of this second
    rate = frames / (t1 - t0); peak = 0.0
    for x, y in zip(inside, inside[1:]):
        dt = y["t"] - x["t"]
        if dt > 0.05: peak = max(peak, (y["our"]["v3d_render"] - x["our"]["v3d_render"]) / 1e6 / (dt * rate))
    return "%5.2f / %5.2f (peak 1/4 s %5.2f)" % (r, bn, peak), "%5.1f" % ((b["all"].get("v3d_render", 0) - a["all"].get("v3d_render", 0)) / 1e6 / per)
crowd = max([s["n"] for s in samples] or [0])
print("point %s%s" % (at, "   WARNING: %d phase2_primary processes were running at once" % crowd if crowd > 1 else ""))
for i, r in enumerate(rows):
    g, allr = gpu_between(r["unix"] - r["secs"], r["unix"], r["frames"]) if i else ("  (start-up)  ", "     ")
    print("  show %7s %-5s %5.1f fps  frame %5.1f (worst %6.1f)  rcpu %5.2f  missed %3s  cpu %5.1f ms  gpu ms/frame r/b %s  all r %s  %s" % (
        r["show"], r["phase"], r["frames"] / r["secs"], r["mean"], r["worst"], r["rcpu"], r["missed"],
        r["cpu"] / 100 * 1000 * r["secs"] / max(1, r["frames"]), g, allr, r["passes"]))
if len(rows) > 2:
    rr = rows[1:]; secs = sum(r["secs"] for r in rr); frames = sum(r["frames"] for r in rr)
    g, allr = gpu_between(rr[0]["unix"] - rr[0]["secs"], rr[-1]["unix"], frames)
    rc = [r["rcpu"] for r in rr if r["rcpu"] == r["rcpu"]]
    ms = [int(r["missed"]) for r in rr if r["missed"] not in ("-", None)]
    print("  SUMMARY %5.1f fps  frame %5.1f ms  worst %6.1f  rcpu %5.2f (worst s %5.2f)  missed %s  gpu ms/frame r/b %s  all r %s" % (
        frames / secs, 1000 * secs / frames, max(r["worst"] for r in rr), sum(rc) / len(rc) if rc else float("nan"), max(rc) if rc else float("nan"),
        sum(ms) if ms else "-", g, allr))
for line in open("/tmp/sa-log.txt", errors="replace"):
    if re.match(r"(Tree cost|RFID cost|Tree thinning|PASSES|PROFILE|Tree edges|RF bake|Tree:|SHADER|.*[Ee]rror)", line):
        print("  | " + line.rstrip()[:260])
PY
done
done
rm -f /tmp/sa-gpu.txt
[ "$stopped_desktop" = 1 ] && sudo -n systemctl start lightdm 9>&-
true
'
{
  echo "== $(date '+%Y-%m-%d %H:%M:%S')  ${LABEL:-unlabelled}  [${SOURCE:-live}] ${ARGS:+[args $ARGS]}"
  $SSH "$HOST" "$REMOTE"
} | tee -a "$OUT"
