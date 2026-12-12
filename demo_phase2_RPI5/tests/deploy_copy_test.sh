#!/bin/bash
# deploy_copy_test.sh - tools/deploy.sh between folders of this Mac, with no Pi (make check_deploy).
#
# A deploy must never change the user's settings files on a Pi, must still rebuild an edit that
# carries an old date, must delete a renamed page's old file and nothing else, must never send
# the stored search or a machine's engine results, and must restart nothing when either Pi
# failed. This test proves each rule on two small projects made here, deployed with the script's
# own functions, rsync and make to folders that stand in for the Pis' homes ("local:DIR" hosts).
# It also runs the jobs that "run" and "record" leave on a Pi, here, with stand-ins for make,
# flock, timeout, pkill, systemctl and the launcher, so the trap that brings the show back is
# proven, and sends, watches and fetches them from this Mac's side as on a Pi. It checks media's
# copies (stand-ins for the Pi 5's file server and the Pi 3B+'s curl: no port is opened), status,
# the pure decisions (the source viewer check's verdict, the clock), and that every dry run prints
# its steps without contacting a host. No SSH, no network, no window: all in build/deploy_test.
cd "$(dirname "$0")/.." || exit 2          # demo_phase2_RPI5
PROJECT=$PWD
T=$PROJECT/build/deploy_test
rm -rf "$T" && mkdir -p "$T" || exit 2
TAB=$'\t'
passed=0; failed=0

check() {   # DESCRIPTION COMMAND...: one check; the command's success is the pass
    local what=$1
    shift
    if "$@"; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAIL: $what"; fi
}
has() { grep -q -- "$2" "$1"; }                               # FILE TEXT
lacks() { ! grep -q -- "$2" "$1" 2>/dev/null; }               # FILE TEXT (a missing file lacks it)
has_line() { grep -Eq -- "$2" "$1"; }                         # FILE REGEX
holds() { [ "$(cat "$1" 2>/dev/null)" = "$2" ]; }             # FILE TEXT: exactly this one line
absent() { [ ! -e "$1" ]; }
put() { mkdir -p "$(dirname "$1")" && printf '%s\n' "$2" > "$1"; }
mtime() { stat -f %m "$1" 2>/dev/null || stat -c %Y "$1"; }
# A Pi's objects are from an earlier deploy. This test deploys within seconds, and this Mac's
# make 3.81 compares whole seconds (CONTRACT.md 4.3 rule 6), so the objects are dated back first.
age_objects() { find "$1/build" -type f -exec touch -t 202601010000 {} + 2>/dev/null; }
settings_snapshot() {   # PROJECT_FOLDER: this test's own checksums of the four settings files
    local f
    for f in vga.conf curves.conf curves_peer.conf tree.conf; do
        if [ -f "$1/config/$f" ]; then shasum -a 256 < "$1/config/$f"; else echo "absent $f"; fi
    done
}
# A command that must end: stopped after SECONDS, so that a bug fails this test, not hangs it.
bounded() {   # SECONDS COMMAND...
    local limit=$1 pid guard status
    shift
    "$@" &
    pid=$!
    ( sleep "$limit" & nap=$!
      trap 'kill $nap 2>/dev/null; exit 0' TERM
      wait $nap
      echo "STOPPED after $limit s: $*"; kill "$pid" 2>/dev/null ) &
    guard=$!
    wait "$pid"; status=$?
    kill "$guard" 2>/dev/null; wait "$guard" 2>/dev/null
    return $status
}
in_order() {   # FILE FIRST SECOND: FIRST's first line comes before SECOND's
    local a b
    a=$(grep -n -- "$2" "$1" | head -n 1 | cut -d: -f1)
    b=$(grep -n -- "$3" "$1" | head -n 1 | cut -d: -f1)
    [ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ]
}

# ---- this Mac: a checkout with both projects ---------------------------------------------------
MAC=$T/checkout; P5=$MAC/demo_phase2_RPI5; P3=$MAC/demo_phase2_RPI3B
H5=$T/pi5home; H3=$T/pi3bhome
D5=$H5/Desktop/demo_phase2_RPI5; D3=$H3/Desktop/demo_phase2_RPI3B
ORDER=$T/restarts.txt

# A Pi project's Makefile, standing in: "all" makes an object of each source (a source that holds
# FAIL does not build); "restart" leaves a mark and, as the Pi 5's program does, a line of
# statistics that says link=up.
stand_in_makefile() {   # NAME
    cat <<EOF
SOURCES := \$(wildcard *.c)
all: \$(patsubst %.c,build/obj/%.o,\$(SOURCES))
build/obj/%.o: %.c
${TAB}@mkdir -p build/obj
${TAB}@if grep -q FAIL \$<; then echo "\$< does not build"; exit 1; fi
${TAB}cp \$< \$@
restart:
${TAB}@echo $1 >> "$ORDER"
${TAB}@mkdir -p \$(HOME)/shm && echo "\$\$(date -u +%s) 1.000 70 14.29 14.50 15.00 2.00 20.0 100.0 page refresh=70 link=up" > \$(HOME)/shm/ece453-crt-primary.stats
status:
${TAB}@echo "a stand-in project: nothing runs"
EOF
}
put "$P5/a.c" "a2"
touch -t 202501010000 "$P5/a.c"                              # an edit that carries an old date
put "$P5/b.c" "b1"
stand_in_makefile pi5 > "$P5/Makefile"
put "$P5/config/quality.conf" "quality: in git, sent"
for f in vga.conf curves.conf curves_peer.conf tree.conf engine_bench.txt; do put "$P5/config/$f" "this Mac's $f"; done
put "$P5/talk_session/session.txt" "this Mac's stored search"
put "$P5/talk_session_old/x.bin" "an older stored search"
put "$P5/visual_lab/talk/pages/page_new.c" "the page under its new name"
put "$P5/visual_lab/talk/mk/x.lists.mk" "a fragment"
put "$P5/build/obj/junk.o" "this Mac's object"
put "$P5/platform/generated/launcher.log" "this Mac's log"
put "$P5/.DS_Store" "Finder"
put "$P5/__pycache__/x.pyc" "a cache"
put "$P3/s.c" "s1"
stand_in_makefile pi3b > "$P3/Makefile"
put "$P3/config/vga.conf" "this Mac's vga.conf of the Pi 3B+"
put "$P3/visual_lab/talk/companion.c" "the companion registry"
git -C "$MAC" init -q && git -C "$MAC" add -A &&
    git -C "$MAC" -c user.name=deploy-test -c user.email=deploy-test@localhost -c commit.gpgsign=false \
        -c core.hooksPath=/dev/null commit -q --no-verify -m "a stand-in checkout" || { echo "deploy copy test: git failed"; exit 2; }
COMMIT=$(git -C "$MAC" rev-parse --short=12 HEAD)

# ---- the two Pis, as they were before the deploy ------------------------------------------------
put "$D5/a.c" "a1"
put "$D5/b.c" "b1"; touch -t 202602010000 "$D5/b.c"
put "$D5/build/obj/a.o" "a1"; put "$D5/build/obj/b.o" "b1"
touch -t 202603010000 "$D5/build/obj/a.o" "$D5/build/obj/b.o"   # newer than the edit's date here
put "$D5/config/vga.conf" "board = corrected (the Pi's own)"
put "$D5/config/curves_peer.conf" "the Pi's own peer curves"
put "$D5/config/tree.conf" "MAX_EDGES = 2.33"
put "$D5/config/engine_bench.txt" "the Pi 5's own engine results"
put "$D5/talk_session/session.txt" "the Pi 5's own stored search"
put "$D5/visual_lab/talk/pages/page_old.c" "the page under its old name"
put "$D5/visual_lab/assets/rfid_bake/field_L2.rfb" "the baked field (not in git)"
put "$D5/local/bench/pi5.txt" "the Pi's own file"
put "$D5/old_tool.py" "a file this Mac no longer has"
put "$D5/platform/generated/launcher.log" "the Pi's own log"
put "$D3/s.c" "s0"
put "$D3/config/vga.conf" "board = reversed (the Pi's own)"

# ---- the deploy's functions, aimed at the folders ------------------------------------------------
source "$PROJECT/tools/deploy.sh"
ROOT=$P5; LOG_DIR=$T/logs; LOCK=$T/test.lock
PI5_HOST=local:$H5; PI3B_HOST=local:$H3
mac_checks() { echo "== this Mac: (the checks are not run by this test)"; }

# 1. The first deploy of the Pi 5.
before5=$(settings_snapshot "$D5")
b_date=$(mtime "$D5/b.c")
( deploy_one rpi5 ) > "$T/1_deploy.txt" 2>&1
check "the first deploy ends with status 0" [ $? = 0 ]
check "the settings files are byte for byte as before (this test's sha256)" [ "$(settings_snapshot "$D5")" = "$before5" ]
check "the deploy proved it too" has "$T/1_deploy.txt" "the settings files are unchanged (sha256 before and after"
check "an edit with an old date is copied" holds "$D5/a.c" a2
check "... and rebuilt, though its object on the Pi was newer than that date" holds "$D5/build/obj/a.o" a2
check "an unchanged file is not copied again (its date on the Pi stays)" [ "$(mtime "$D5/b.c")" = "$b_date" ]
check "a renamed page's old file is deleted" absent "$D5/visual_lab/talk/pages/page_old.c"
check "... and its new file is there" holds "$D5/visual_lab/talk/pages/page_new.c" "the page under its new name"
check "... and the delete is listed with its whole path" has_line "$T/1_deploy.txt" '^   \*deleting +visual_lab/talk/pages/page_old\.c$'
for kept in visual_lab/assets/rfid_bake/field_L2.rfb local/bench/pi5.txt old_tool.py; do
    check "nothing else is deleted: $kept" [ -f "$D5/$kept" ]
done
check "the Pi's own log stays (generated/ is never sent)" holds "$D5/platform/generated/launcher.log" "the Pi's own log"
check "the Pi's own engine results stay (config/engine_*.txt is never sent)" holds "$D5/config/engine_bench.txt" "the Pi 5's own engine results"
check "the Pi's own stored search stays (talk_session*/ is never sent)" holds "$D5/talk_session/session.txt" "the Pi 5's own stored search"
check "no other stored search is sent" absent "$D5/talk_session_old"
check "no build product is sent" absent "$D5/build/obj/junk.o"
check "no Finder file is sent" absent "$D5/.DS_Store"
check "no Python cache is sent" absent "$D5/__pycache__"
check "an absent settings file stays absent" absent "$D5/config/curves.conf"
check "a config file in git is sent" holds "$D5/config/quality.conf" "quality: in git, sent"
check "the stamp names the commit" has "$D5/platform/generated/deployed.txt" "commit=$COMMIT "
check "... a clean folder and the checkout" has "$D5/platform/generated/deployed.txt" "dirty=0 from=checkout at="
check "the clock of a local stand-in is this Mac's" has "$T/1_deploy.txt" "clock: within a second of this Mac's"
check "the build ran on the Pi" has "$T/1_deploy.txt" "built in"
check "nothing is restarted without --restart" absent "$ORDER"

# 1b. The first deploy to a Pi that has no copy of the project yet (a new card).
mkdir -p "$T/freshhome/Desktop"
( PI5_HOST=local:$T/freshhome; deploy_one rpi5 ) > "$T/1b_fresh.txt" 2>&1
check "the first deploy to a new card ends with status 0" [ $? = 0 ]
check "... with every settings file absent before and after" has "$T/1b_fresh.txt" "present none; absent config/vga.conf, config/curves.conf, config/curves_peer.conf, config/tree.conf"
check "... and the project built there" holds "$T/freshhome/Desktop/demo_phase2_RPI5/build/obj/a.o" a2

# 2. The second deploy sends nothing and builds nothing.
( deploy_one rpi5 ) > "$T/2_again.txt" 2>&1
check "the second deploy ends with status 0" [ $? = 0 ]
check "... sends nothing (the copy and the mirror)" [ "$(grep -c 'nothing to send' "$T/2_again.txt")" = 2 ]
check "... and builds nothing" has "$T/2_again.txt" "Nothing to be done"

# 3. A dry run lists what it would send and delete, and changes nothing.
mv "$P5/visual_lab/talk/pages/page_new.c" "$P5/visual_lab/talk/pages/page_newer.c"
put "$P5/b.c" "b2"
tree_sums() { (cd "$D5" && find . -type f | sort | xargs shasum -a 256); }
snapshot=$(tree_sums)
( DRY_RUN=1; deploy_one rpi5 ) > "$T/3_dry_run.txt" 2>&1
check "a dry run ends with status 0" [ $? = 0 ]
check "a dry run changes nothing on the Pi" [ "$(tree_sums)" = "$snapshot" ]
check "a dry run lists the file it would send" has_line "$T/3_dry_run.txt" '^   [<>]f[^ ]* +b\.c$'
check "a dry run lists the delete with its whole path" has_line "$T/3_dry_run.txt" 'deleting +visual_lab/talk/pages/page_new\.c$'
check "every delete line of the dry run is under visual_lab/talk/" [ -z "$(grep 'deleting' "$T/3_dry_run.txt" | grep -v 'deleting \{1,\}visual_lab/talk/')" ]
check "a dry run stops before the stamp and the build" has "$T/3_dry_run.txt" "a dry run stops here"
age_objects "$D5"
( deploy_one rpi5 ) > "$T/3_deploy.txt" 2>&1
check "the deploy after it ends with status 0" [ $? = 0 ]
check "the stamp says dirty=1 for uncommitted changes" has "$D5/platform/generated/deployed.txt" "dirty=1"

# 4. A settings file that changes during a deploy stops it before the build.
eval "original_$(declare -f copy_project)"
put "$P5/b.c" "b3"
( copy_project() { original_copy_project && put "$D5/config/vga.conf" "changed behind the deploy's back"; }
  deploy_one rpi5 ) > "$T/4_settings.txt" 2>&1
check "a settings file changed on the Pi: the deploy fails" [ $? = 1 ]
check "... and says so" has "$T/4_settings.txt" "FAIL: a settings file changed on the Pi"
check "... and builds nothing" holds "$D5/build/obj/b.o" b2
put "$D5/config/vga.conf" "board = corrected (the Pi's own)"

# 5. A Pi whose clock went back since its last build: its objects are removed and built again.
touch -t 203101010000 "$D5/build/obj/a.o"
( deploy_one rpi5 ) > "$T/5_clock.txt" 2>&1
check "the deploy after a clock went back ends with status 0" [ $? = 0 ]
check "... removes the objects" has "$T/5_clock.txt" "this Pi's clock is behind its last build: objects removed"
check "... and builds everything again" holds "$D5/build/obj/b.o" b3
check "... with objects of today" [ "$(mtime "$D5/build/obj/a.o")" -lt 1900000000 ]

# 6. The fall-back copy (DEPLOY_COPY=touch): this Mac's dates kept, every file sent touched.
put "$P5/a.c" "a4"; touch -t 202501010000 "$P5/a.c"
touch -t 202603010000 "$D5/build/obj/a.o"
mv "$P5/visual_lab/talk/pages/page_newer.c" "$P5/visual_lab/talk/pages/page_newest.c"
( COPY_MODE=touch; deploy_one rpi5 ) > "$T/6_touch.txt" 2>&1
check "the fall-back copy ends with status 0" [ $? = 0 ]
check "the fall-back copy: an edit with an old date is still rebuilt" holds "$D5/build/obj/a.o" a4
check "the fall-back copy mirrors visual_lab/talk/ too" [ -f "$D5/visual_lab/talk/pages/page_newest.c" ]
check "... and deletes the old name" absent "$D5/visual_lab/talk/pages/page_newer.c"
check "the fall-back copy leaves the settings files alone" [ "$(settings_snapshot "$D5")" = "$before5" ]

# 7. both --restart: the Pi 3B+ in the background, both built, then the Pi 3B+ restarted, then the
#    Pi 5, then link=up, and the two stamps name one commit.
before3=$(settings_snapshot "$D3")
age_objects "$D5"; age_objects "$D3"
( RESTART=1; deploy_both ) > "$T/7_both.txt" 2>&1
check "both --restart ends with status 0" [ $? = 0 ]
check "... restarts the Pi 3B+ first, then the Pi 5" [ "$(tr '\n' ' ' < "$ORDER")" = "pi3b pi5 " ]
check "... waits for link=up from the restarted Pi 5" has "$T/7_both.txt" "link=up after"
check "... and both stamps name one commit" [ "$(commit_of "$(cat "$D5/platform/generated/deployed.txt")")" = "$(commit_of "$(cat "$D3/platform/generated/deployed.txt")")" ]
check "the Pi 3B+'s settings files are untouched" [ "$(settings_snapshot "$D3")" = "$before3" ]
check "the Pi 3B+ built its project" holds "$D3/build/obj/s.o" s1
check "the Pi 3B+'s output follows the Pi 5's" in_order "$T/7_both.txt" "== Pi 5: building" " | == Pi 3B+: copying"
check "a build with no second_feed rule says so" has "$T/7_both.txt" "build/second_feed: no rule for it in this build yet"

# 8. both, and the Pi 3B+'s build fails: nothing is restarted.
rm -f "$ORDER"; put "$P3/s.c" "FAIL"
age_objects "$D5"; age_objects "$D3"
( RESTART=1; deploy_both ) > "$T/8_one_fails.txt" 2>&1
check "both with a failed build ends with status 1" [ $? = 1 ]
check "... restarts nothing" absent "$ORDER"
check "... and says which Pi failed" has "$T/8_one_fails.txt" "FAIL: the Pi 3B+ failed: nothing was restarted"

# 9. both, and the Pi 5 does not answer: nothing is deployed anywhere.
put "$P3/s.c" "s2"
( PI5_HOST=local:$T/no_such_pi; deploy_both ) > "$T/9_no_pi5.txt" 2>&1
check "both without the Pi 5 ends with status 1" [ $? = 1 ]
check "... and leaves the Pi 3B+ as it was" holds "$D3/s.c" FAIL
check "... and says why" has "$T/9_no_pi5.txt" "the Pi 3B+ is reached through the Pi 5"

# 10. The source viewer check's verdict (code.md 2.5, C4: a stale copy only warns).
put "$T/viewer_stale.err" "software_view: stale copy: chessboard:source/main.c changed in its tree (run make software_view)"
printf '%s\n' "software_view: stale copy: input:source/main.c changed in its tree (run make software_view)" \
    "software_view: visual_lab/x.c has 12 lines, the manifest says 10" > "$T/viewer_other.err"
: > "$T/viewer_empty.err"
check "the viewer check: status 0 passes" [ "$(viewer_verdict 0 "$T/viewer_empty.err")" = pass ]
check "the viewer check: only stale copies give a warning" [ "$(viewer_verdict 1 "$T/viewer_stale.err")" = stale ]
check "the viewer check: a stale copy and another problem fail" [ "$(viewer_verdict 1 "$T/viewer_other.err")" = fail ]
check "the viewer check: a failure that names nothing fails" [ "$(viewer_verdict 1 "$T/viewer_empty.err")" = fail ]

# 10b. The viewer check's wiring: tools/software_view.py when it exists (lane code-tool), else
#      today's tools/sync_software_view.py; only its standard error names problems.
mkdir -p "$LOG_DIR" "$P5/tools"
put "$P5/tools/sync_software_view.py" 'print("sync_software_view: 66 file records, 0 copied, 0 problems")'
( viewer_check ) > "$T/10_viewer_today.txt" 2>&1
check "the viewer check runs today's tool while there is no software_view.py" [ $? = 0 ]
check "... and says which" has "$T/10_viewer_today.txt" "in step (tools/sync_software_view.py --check)"
printf '%s\n' 'import sys' \
    'print("software_view: stale copy: chessboard:source/main.c changed in its tree (run make software_view)", file=sys.stderr)' \
    'sys.exit(1)' > "$P5/tools/software_view.py"
( viewer_check ) > "$T/10_viewer_stale.txt" 2>&1
check "a stale outside tree only warns: the deploy goes on" [ $? = 0 ]
check "... with make software_view to run" has "$T/10_viewer_stale.txt" "To refresh them: make software_view"
printf '%s\n' 'import sys' 'print("software_view: visual_lab/x.c has 12 lines, the manifest says 10", file=sys.stderr)' \
    'sys.exit(1)' > "$P5/tools/software_view.py"
( viewer_check ) > "$T/10_viewer_fail.txt" 2>&1
check "any other failure of the viewer check stops the deploy" [ $? = 1 ]
check "... and says so" has "$T/10_viewer_fail.txt" "FAIL: the source viewer's check (tools/software_view.py --check)"
rm -f "$P5/tools/software_view.py" "$P5/tools/sync_software_view.py"

# 10c. A long list of changes is cut at 25 lines, and says how many more; vendor/ is counted apart.
many=$(i=0; while [ $i -lt 30 ]; do echo "<f+++++++ visual_lab/x$i.c"; i=$((i + 1)); done
       echo "<f+++++++ vendor/raylib/src/rcore.c"; echo ".f..T.... unchanged.c")
( DRY_RUN=0; report_changes "$many" "" ) > "$T/10c_many.txt"
check "a long list: 25 lines shown" [ "$(grep -c '^   <f' "$T/10c_many.txt")" = 25 ]
check "... the rest counted" has "$T/10c_many.txt" "... and 5 more"
check "... with every file sent counted, vendor/ apart" has "$T/10c_many.txt" "(31 files sent, 1 of them under vendor/, 0 deleted)"
check "... and an unchanged file is not a change" lacks "$T/10c_many.txt" "unchanged.c"

# 11. The clock.
check "a clock 61 s behind is set from this Mac's" [ "$(clock_behind 1000 1061)" -gt 60 ]
check "a clock 60 s behind is left alone" [ "$(clock_behind 1000 1060)" -le 60 ]
check "the clock's words: behind" [ "$(clock_words 61)" = "61 s behind this Mac's" ]
check "the clock's words: ahead" [ "$(clock_words -5)" = "5 s ahead of this Mac's" ]
check "the clock's words: the same" [ "$(clock_words 1)" = "within a second of this Mac's" ]

# 12. The jobs a run and a record leave on a Pi, run here with stand-ins (never the real make,
#     flock, pkill or launcher: a real "pkill -x phase2_primary" would stop the Mac's own show).
H=$T/jobhome; SB=$H/Desktop/demo_phase2_RPI5; BIN=$T/stand_ins; CALLS=$T/job_calls.txt
mkdir -p "$BIN" "$SB/build"
stand_in() { printf '#!/bin/bash\n%s\n' "$2" > "$BIN/$1" && chmod +x "$BIN/$1"; }
stand_in make "echo \"make \$* (LAB_WORKER_CPUS=\${LAB_WORKER_CPUS:-})\" >> '$CALLS'
case \" \$* \" in *' engine_bench '*) echo 'engine_bench: a failing step'; exit 2;; esac
echo \"make \$*: done\""
stand_in flock 'exit ${STAND_IN_FLOCK:-0}'
stand_in timeout 'shift 3; exec "$@"'                         # -k 10 LIMIT COMMAND...
stand_in pkill "echo \"pkill \$*\" >> '$CALLS'"
stand_in systemctl 'echo inactive'
# The launcher's stand-in: what one talk run leaves (log lines, a shot, statistics).
stand_in python3 "echo \"launcher \$*\" >> '$CALLS'
env | grep '^LAB_' | sort | sed 's/^/env /' >> '$CALLS'
echo 'Talk script: '\"\${LAB_TALK_SCRIPT#@}\" >> platform/generated/launcher.log
echo 'Talk closed: 139 frames, 2.0 s; slide sys_blocks' >> platform/generated/launcher.log
mkdir -p \"\$LAB_TALK_CAPTURE\" && printf 'png' > \"\$LAB_TALK_CAPTURE/title.png\"
mkdir -p '$H/shm'; t=\$(date -u +%s)
{ echo '# ece453-crt 1 role=primary pid=1'
  echo \"\$t 1.000 70 14.29 14.50 15.10 2.00 20.0 100.0 page refresh=70 link=up mode=talk slide=title rcpu_ms=3.00 flips=70 missed=0\"
  echo \"\$((t + 1)) 1.000 69 14.40 14.60 18.00 2.10 20.0 100.0 page refresh=70 link=up mode=talk slide=sys_blocks rcpu_ms=3.20 flips=70 missed=1\"
} > '$H/shm/ece453-crt-primary.stats'
exit \${STAND_IN_STATUS:-0}"
put "$SB/platform/generated/launcher.log" "a line from an older run"
put "$SB/config/engine_bench.txt" "an engine result"
run_job() {   # the job of the last dry run, from the project folder as tools/deploy.sh starts it
    job=$(sed -n 's/^JOB=\([^ ]*\) .*/\1/p' "$LOG_DIR/dry_run/sent/job.sh")
    rm -rf "${SB:?}/$job" && mkdir -p "$SB/$job" && cp "$LOG_DIR"/dry_run/sent/* "$SB/$job/" || return 1
    J=$SB/$job
    rm -f "$CALLS"
    (cd "$SB" && env PATH="$BIN:$PATH" HOME="$H" bash "$job/job.sh" > "$job/job.log" 2>&1)
}
( PI5_HOST=local:$H; cmd_run rpi5 --script "slide title; wait 1; shot title.png; quit" --env LAB_FRAME_TIMING=1 \
    --seconds 30 --fetch 'config/engine_*.txt' --dry-run ) > "$T/12_run_dry.txt" 2>&1
check "the run's job is written" [ -f "$LOG_DIR/dry_run/sent/job.sh" ]
check "the run's job is valid bash" bash -n "$LOG_DIR/dry_run/sent/job.sh"
run_job
check "a run: the job writes its status last, 0" holds "$J/status" "status=0"
check "a run: make stop comes before the launcher" in_order "$CALLS" "make --no-print-directory stop" "launcher "
check "a run: make start comes after it" in_order "$CALLS" "launcher " "make --no-print-directory start"
check "a run: the launcher is the talk's, direct to display, bounded" has "$CALLS" "launcher platform/phase2_launcher.py --backend drm --mode talk --seconds 30"
check "a run: no restarts (LAB_NO_RESTART=1)" has "$CALLS" "env LAB_NO_RESTART=1"
check "a run: the given variables reach the program" has "$CALLS" "env LAB_FRAME_TIMING=1"
check "a run: the script is the job's own file" has "$CALLS" "env LAB_TALK_SCRIPT=@$J/script.talk"
check "a run: ... which holds the steps" holds "$J/script.talk" "slide title; wait 1; shot title.png; quit"
check "a run: the program's leftovers are stopped by name" has "$CALLS" "pkill -x live_game_worke"
check "a run: the shot is in the job's folder" [ -f "$J/shots/title.png" ]
check "a run: the statistics are kept, without their header" [ "$(wc -l < "$J/stats.txt" | tr -d ' ')" = 2 ]
check "a run: only this run's part of the launcher's log is kept" lacks "$J/launcher.log" "an older run"
check "a run: ... and it holds the run" has "$J/launcher.log" "Talk closed"
check "a run: the files asked for are fetched" holds "$J/fetched/config/engine_bench.txt" "an engine result"
check "a run: the log says the show comes back" has "$J/job.log" "make start: the show comes back on the CRT"
run_summary "$J" > "$T/12_summary.txt"
check "a run's summary: the shot" has "$T/12_summary.txt" "1 shot in"
check "a run's summary: each slide's rate" has_line "$T/12_summary.txt" 'title +1 s +70\.0 fps +worst frame +15\.1 ms +missed 0 +render thread 3\.00 ms'
check "a run's summary: a missed refresh" has_line "$T/12_summary.txt" 'sys_blocks +1 s +69\.0 fps +worst frame +18\.0 ms +missed 1'
check "a run's summary: the log's main lines" has "$T/12_summary.txt" "| Talk closed"
STAND_IN_STATUS=3 run_job
check "a run whose expect fails: status 3" holds "$J/status" "status=3"
check "... and the show still comes back" has "$CALLS" "make --no-print-directory start"
STAND_IN_FLOCK=1 run_job
check "a run that never gets the lock: status 1" holds "$J/status" "status=1"
check "... stops nothing" lacks "$CALLS" "make --no-print-directory stop"
check "... and starts nothing (another tool holds the Pi)" lacks "$CALLS" "make --no-print-directory start"
( PI5_HOST=local:$H; cmd_record --bench --dry-run ) > "$T/12_record_dry.txt" 2>&1
check "the record's job is valid bash" bash -n "$LOG_DIR/dry_run/sent/job.sh"
run_job
check "a record --bench with a failing step: status 1" holds "$J/status" "status=1"
check "... every step ran, in order" in_order "$CALLS" "make --no-print-directory stop" "make --no-print-directory talk_session"
check "... the step after the failing one still ran" in_order "$CALLS" "make --no-print-directory engine_bench" "make --no-print-directory engine_ladder"
check "... the show comes back after the last step" in_order "$CALLS" "make --no-print-directory engine_ladder" "make --no-print-directory start"
check "... the search runs on CPU 3" has "$CALLS" "talk_session (LAB_WORKER_CPUS=3)"
check "... and the show it starts again does not" has "$CALLS" "make --no-print-directory start (LAB_WORKER_CPUS=)"
check "... the failure is logged" has "$J/job.log" "step 3 of 4: status 2"
check "... python-chess is left out when it is not there, and the log says so" has "$J/job.log" "make engine_python is left out"

# 12b. run, record and fetch from this Mac's side, end to end: each job sent, started detached,
#      watched as its log grows and fetched back. Local jobs are allowed here only because the
#      stand-ins come first on the PATH.
stand_in setsid 'exec "$@"'
local_jobs_allowed() { return 0; }
POLL_RUN=1; POLL_RECORD=1
e2e_run() { export PATH="$BIN:$PATH"; PI5_HOST=local:$H; cmd_run rpi5 --script "slide title; wait 1; shot title.png; quit" --seconds 30; }
e2e_record() { export PATH="$BIN:$PATH"; PI5_HOST=local:$H; cmd_record; }
e2e_fetch() { PI5_HOST=local:$H; cmd_fetch; }
e2e_watch() { PI5_HOST=local:$H; select_pi rpi5; job_watch "$1" 1; }
bounded 60 e2e_run > "$T/12b_run.txt" 2>&1
check "run, end to end: status 0" [ $? = 0 ]
R=$(ls -1dt "$P5"/build/from_pi5/run-*/ 2>/dev/null | head -n 1)
check "run, end to end: the results come back to build/from_pi5/run-<time>/" [ -n "$R" ]
check "... with the shot" [ -f "${R}shots/title.png" ]
check "... the statistics" [ -s "${R}stats.txt" ]
check "... the launcher's log" has "${R}launcher.log" "Talk closed"
check "... the job's log, shown as it grew, each line once" [ "$(grep -c 'make stop: the show leaves the CRT' "$T/12b_run.txt")" = 1 ]
check "... and the summary" has "$T/12b_run.txt" "by slide (from the statistics"
check "... latest_run names the run" [ "$(readlink "$P5/build/from_pi5/latest_run")" = "$(basename "$R")" ]
put "$SB/talk_session/session.txt" "a stored search, depth 9"
bounded 60 e2e_record > "$T/12b_record.txt" 2>&1
check "record, end to end: status 0" [ $? = 0 ]
check "... watched to its end" has "$T/12b_record.txt" "1 of 1 steps passed"
bounded 60 e2e_fetch > "$T/12b_fetch.txt" 2>&1
check "fetch: status 0" [ $? = 0 ]
check "fetch: the engine results" holds "$P5/build/from_pi5/config/engine_bench.txt" "an engine result"
check "fetch: the stored search's summary" holds "$P5/build/from_pi5/talk_session/session.txt" "a stored search, depth 9"
check "fetch: the last record's log" [ -n "$(ls "$P5"/build/from_pi5/platform/generated/runs/record-*/job.log 2>/dev/null)" ]

# 12c. Watching a job: every line exactly once while the log grows, then the job's status.
W=platform/generated/runs/watch-test
mkdir -p "$SB/$W"
( for i in 1 2 3 4 5 6; do echo "line $i" >> "$SB/$W/job.log"; sleep 0.4; done; echo "status=7" > "$SB/$W/status" ) &
writer=$!
bounded 30 e2e_watch "$W" > "$T/12c_watch.txt" 2>&1
check "watching a job: the job's status comes back" [ $? = 7 ]
wait $writer
check "watching a job: every line once, in order" [ "$(sed 's/^ *//' "$T/12c_watch.txt" | tr '\n' ' ')" = "line 1 line 2 line 3 line 4 line 5 line 6 " ]
V=platform/generated/runs/vanished-test
mkdir -p "$SB/$V"; put "$SB/$V/job.log" "a job whose Pi restarted"
true & dead=$!; wait $dead; echo "$dead" > "$SB/$V/pid"
bounded 30 e2e_watch "$V" > "$T/12c_vanished.txt" 2>&1
check "watching a job that died without a status: status 1" [ $? = 1 ]
check "... and the words for it" has "$T/12c_vanished.txt" "ended without a status"
N=platform/generated/runs/never-started
mkdir -p "$SB/$N"; put "$SB/$N/job.log" "bash: job.sh: No such file or directory"
START_WAIT=2 bounded 30 e2e_watch "$N" > "$T/12c_never.txt" 2>&1
check "watching a job that never started: status 1" [ $? = 1 ]
check "... its log shown" has "$T/12c_never.txt" "No such file or directory"
check "... and the words for it" has "$T/12c_never.txt" "did not start"
e2e_watch_lost() { PI5_HOST=local:$T/no_such_pi; select_pi rpi5; job_watch "$1" 1; }
LOST_WAIT=2 bounded 30 e2e_watch_lost "$W" > "$T/12c_lost.txt" 2>&1
check "watching a job on a Pi that stops answering: the watch ends, status 1" [ $? = 1 ]
check "... and says the job goes on there" has "$T/12c_lost.txt" "has not answered for 2 s; the job goes on there by itself"

# 12d. media: the videos by size and sha256 against this Mac's; a missing one is sent, and the
#      Pi 3B+'s is taken from the Pi 5 over the cable. No port is opened here: stand-ins for the
#      Pi 5's file server (it records its arguments and its pid, then waits to be stopped) and for
#      the Pi 3B+'s curl (it copies from the Pi 5's folder).
MB=$T/media_stand_ins; MM=$T/mac_media; SERVER=$T/media_server.txt
mkdir -p "$MB" "$MM"
printf 'the big video' > "$MM/capstone_1600x1200.mp4"; printf 'the small video' > "$MM/capstone_1024x768.mp4"
printf '#!/bin/bash\nexec "$@"\n' > "$MB/setsid"
printf '#!/bin/bash\nwhile [ $# -gt 0 ]; do case $1 in -k) shift 2;; -*) shift;; *) break;; esac; done\nshift\nexec "$@"\n' > "$MB/timeout"
printf '#!/bin/bash\necho "$$ $*" > "%s"\nexec sleep 600\n' "$SERVER" > "$MB/python3"
printf '#!/bin/bash\nwhile [ $# -gt 0 ]; do case $1 in -o) out=$2; shift 2;; -*) shift;; *) url=$1; shift;; esac; done\necho "$url" >> "%s"\ncp "%s/${url##*/}" "$out"\n' \
    "$T/media_urls.txt" "$H5/Desktop/phase2_media" > "$MB/curl"
chmod +x "$MB"/*
media_test() { export PATH="$MB:$PATH"; MAC_MEDIA=$MM; PI5_HOST=local:$H5; PI3B_HOST=local:$H3; cmd_media "$@"; }
bounded 60 media_test > "$T/12d_media.txt" 2>&1
check "media, both Pis without the videos: status 0" [ $? = 0 ]
check "... the Pi 5 gets this Mac's big video" holds "$H5/Desktop/phase2_media/capstone_1600x1200.mp4" "the big video"
check "... and the small one" holds "$H5/Desktop/phase2_media/capstone_1024x768.mp4" "the small video"
check "... the Pi 3B+ takes the small one from the Pi 5 over the cable" holds "$H3/Desktop/phase2_media/capstone_1024x768.mp4" "the small video"
check "... from the Pi 5's address on the cable" holds "$T/media_urls.txt" "http://10.45.3.5:8765/capstone_1024x768.mp4"
check "... whose file server listens on that address only" has "$SERVER" "-m http.server 8765 --bind 10.45.3.5"
media_server_stopped() { ! kill -0 "$(cut -d ' ' -f 1 "$SERVER")" 2>/dev/null; }
check "... and is stopped by its pid afterwards" media_server_stopped
bounded 60 media_test > "$T/12d_media_again.txt" 2>&1
check "media again: status 0" [ $? = 0 ]
check "... all three match" [ "$(grep -c ' matches (' "$T/12d_media_again.txt")" = 3 ]
check "... and nothing is copied" lacks "$T/12d_media_again.txt" "copying"
printf 'a damaged copy' > "$H3/Desktop/phase2_media/capstone_1024x768.mp4"
bounded 60 media_test --dry-run > "$T/12d_media_dry.txt" 2>&1
check "media --dry-run with a different copy: status 0" [ $? = 0 ]
check "... names it" has "$T/12d_media_dry.txt" "capstone_1024x768.mp4 is different"
check "... and does not copy it" holds "$H3/Desktop/phase2_media/capstone_1024x768.mp4" "a damaged copy"

# 13. The command line: dry runs, usage errors, status; no host is ever contacted.
NOHOST=$T/no_host; HOST_CALLS=$T/host_calls.txt
mkdir -p "$NOHOST"
printf '#!/bin/sh\necho "ssh $*" >> "%s"; exit 255\n' "$HOST_CALLS" > "$NOHOST/ssh"
printf '#!/bin/sh\necho "rsync $*" >> "%s"; exit 255\n' "$HOST_CALLS" > "$NOHOST/rsync"
chmod +x "$NOHOST/ssh" "$NOHOST/rsync"
cli() { PATH="$NOHOST:$PATH" "$PROJECT/tools/deploy.sh" "$@"; }
put "$T/smoke.talk" "slide title; frames 3; quit"
cli run rpi5 --script "$T/smoke.talk" --seconds 20 --dry-run > "$T/13_run.txt" 2>&1
check "run --dry-run: status 0" [ $? = 0 ]
check "run --dry-run prints the trap" has "$T/13_run.txt" "trap finish EXIT"
check "run --dry-run prints make stop, the launcher and make start" has "$T/13_run.txt" "make --no-print-directory stop"
check "run --dry-run prints how it starts the job detached" has "$T/13_run.txt" "setsid nohup bash platform/generated/runs/run-"
check "run --dry-run prints the script file's text" has "$T/13_run.txt" "slide title; frames 3; quit"
cli record --dry-run > "$T/13_record.txt" 2>&1
check "record --dry-run: status 0" [ $? = 0 ]
check "record --dry-run prints the detached command" has "$T/13_record.txt" "setsid nohup bash platform/generated/runs/record-"
check "record --dry-run prints the search on CPU 3" has "$T/13_record.txt" "env LAB_WORKER_CPUS=3 timeout"
check "record --dry-run prints the trap" has "$T/13_record.txt" "trap finish EXIT"
cli record --bench < /dev/null > "$T/13_bench.txt" 2>&1
check "record --bench without --yes and without a terminal does not start" [ $? = 2 ]
cli rpi5 --frob > /dev/null 2>&1
check "an unknown option is a usage error" [ $? = 2 ]
cli > /dev/null 2>&1
check "no command is a usage error" [ $? = 2 ]
cli run rpi5 --dry-run > /dev/null 2>&1
check "run rpi5 without a script is a usage error" [ $? = 2 ]
check "no host was contacted by any of these" absent "$HOST_CALLS"
PI5_HOST=local:$H5 PI3B_HOST=local:$H3 cli status > "$T/13_status.txt" 2>&1
check "status with two reachable stand-ins: status 0" [ $? = 0 ]
check "status: the clock" has "$T/13_status.txt" "reachable; clock within a second of this Mac's"
check "status: a settings file present, with its checksum" has "$T/13_status.txt" "config/vga.conf: present, sha256"
check "status: a settings file absent" has "$T/13_status.txt" "config/curves.conf: absent"
check "status: the stamp" has "$T/13_status.txt" "deployed: commit="
check "status: make status" has "$T/13_status.txt" "a stand-in project: nothing runs"
check "bash -n tools/deploy.sh" bash -n "$PROJECT/tools/deploy.sh"

echo "deploy copy test: $((passed + failed)) checks, $failed failed (the logs: $T)"
[ $failed = 0 ]
