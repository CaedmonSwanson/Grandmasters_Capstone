#!/bin/bash
# deploy.sh - one command for both Pis: copy and build, test runs, recordings, results, videos.
#
# This Mac holds the code; each Pi holds its own copy of its project and builds it itself: the
# Pi 5 ~/Desktop/demo_phase2_RPI5 (host crt-pi5), the Pi 3B+ ~/Desktop/demo_phase2_RPI3B (host
# crt-pi3b-link, reached through the Pi 5 and the Ethernet cable between them, which is also the
# only way the two Pis talk to each other). A deploy first checks the code here (the Pi 3B+
# copies in step, the compile check for the Pis' Linux, the source viewer's files), then copies
# only what changed, mirrors visual_lab/talk/ (the one place it deletes, so that a renamed page
# cannot stay behind), writes a stamp naming the commit, and builds under the lock both Pis
# share. It never sends or changes the user's own settings on a Pi (config/vga.conf, curves.conf,
# curves_peer.conf, tree.conf) and proves it by checksum, and it never sends what a machine
# makes for itself (talk_session*/, config/engine_*.txt). A copied file gets the Pi's clock, so
# the Pi rebuilds it whatever its date here; a Pi whose clock is far behind is set from this
# Mac's first. "both" updates the two Pis together, as a change of the link's schema needs.
#
# The other commands make work on a Pi safe to start from here. A scripted or timed run of the
# talk (run) and the stored search with the engine's measurements (record) run detached on the
# Pi with "make start" in a trap, so a failed step or a dropped connection never leaves a CRT
# dark; this Mac only watches their log and then fetches what they made. status looks at both
# Pis without changing anything; fetch brings back the Pi 5's measurements; media checks the
# two video files and copies one that is missing or different.
#
#   tools/deploy.sh rpi5|rpi3b|both [--restart] [--dry-run]
#                         check here, copy, build; --restart: then make restart (both: the Pi 3B+
#                         first, then the Pi 5, then wait for link=up); --dry-run: what would be
#                         sent and deleted, nothing changed, no build
#   tools/deploy.sh status
#                         each Pi: reachable, clock against this Mac's, the cable, free space, the
#                         settings files, the stamp, make status. Changes nothing
#   tools/deploy.sh run rpi5 --script FILE|'STEPS' [--env NAME=VALUE]... [--seconds N]
#                       [--fetch GLOB]... [--args 'WORDS'] [--dry-run]
#                         one run of the talk on the Pi 5's CRT, under the lock: make stop, one
#                         launcher (--backend drm --mode talk, LAB_NO_RESTART=1, the script as
#                         LAB_TALK_SCRIPT, shots into LAB_TALK_CAPTURE) for at most N seconds
#                         (default 300), then make start. The shots, the statistics, the log and
#                         the GLOB files come back to build/from_pi5/run-<time>/
#   tools/deploy.sh run rpi3b [--script takeover|player|offline | --hold VIEW] [the same options]
#                         one run of the second display: with --script or --hold build/second_feed
#                         is its master on 127.0.0.1, without them the Pi 5 is. Shots come from
#                         LAB_SECOND_SHOTS; results in build/from_pi3b/run-<time>/
#   tools/deploy.sh record [--bench] [--yes] [--dry-run]
#                         on the Pi 5, detached, LAB_WORKER_CPUS=3: make talk_session; --bench also
#                         make stop first, then engine_bench, engine_ladder and engine_python (the
#                         main CRT is dark for some minutes: it asks, or takes --yes)
#   tools/deploy.sh fetch
#                         the Pi 5's config/engine_*.txt, talk_session/session.txt and the last
#                         record's log into build/from_pi5/
#   tools/deploy.sh media [--dry-run]
#                         the two videos by size and SHA-256 against this Mac's; a missing or
#                         different file is sent (the Pi 3B+ takes it from the Pi 5 over the cable)
#
# Settings: PI5_HOST (crt-pi5), PI3B_HOST (crt-pi3b-link), PI5_TARGET, PI3B_TARGET (the project
# folders under the Pi's home), PI_KEY (~/.ssh/ece453_pi), MAC_MEDIA (~/Desktop/phase2_media),
# DEPLOY_COPY=touch (the fall-back copy: rsync -az keeps this Mac's dates, then each file sent is
# touched on the Pi). A host written "local:DIR" is a folder of this Mac standing in for the Pi's
# home (its statistics in DIR/shm), with no SSH: tests/deploy_copy_test.sh (make check_deploy)
# deploys between local folders that way.

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(dirname "$HERE")"                          # demo_phase2_RPI5 on this Mac
PI5_HOST="${PI5_HOST:-crt-pi5}"
PI3B_HOST="${PI3B_HOST:-crt-pi3b-link}"
PI5_TARGET="${PI5_TARGET:-Desktop/demo_phase2_RPI5}"
PI3B_TARGET="${PI3B_TARGET:-Desktop/demo_phase2_RPI3B}"
KEY="${PI_KEY:-$HOME/.ssh/ece453_pi}"
SSH_OPTIONS="-i $KEY -o IdentitiesOnly=yes -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
LOCK=/tmp/ece453-pi5.lock                          # the one lock on both Pis: deploys, benches, runs
SETTINGS="config/vga.conf config/curves.conf config/curves_peer.conf config/tree.conf"
MAC_MEDIA="${MAC_MEDIA:-$HOME/Desktop/phase2_media}"
PI_MEDIA=Desktop/phase2_media                      # under the Pi's home
CABLE_PI5=10.45.3.5                                # the Pi 5's address on the cable (the Pi 3B+ is .3)
MEDIA_PORT=8765                                    # a file server on the cable, for one copy only
FEED_PORT=45360                                    # build/second_feed on the Pi 3B+'s loopback
COPY_MODE="${DEPLOY_COPY:-checksum}"
LINK_WAIT=60                                       # seconds for link=up after "both --restart"
STEP_LIMIT=1800                                    # seconds for one step of a record
POLL_RUN=3; POLL_RECORD=10                         # seconds between two looks at a job's log
START_WAIT=30                                      # seconds for a job to write its pid
LOST_WAIT=180                                      # seconds without an answer before the watch ends
DRY_RUN=0; RESTART=0
LOG_DIR="$ROOT/build/deploy"                       # this Mac's logs of a deploy
PI=""; PI_NAME=""; HOST=""; TARGET=""; SOURCE=""; JOBS=1; ROLE=""; STATS=""; LOCAL_HOME=""

# Never copied: build products and caches, this Mac's own files, the user's settings on each Pi,
# and what each machine makes for itself (the stored search, its engine results).
EXCLUDES=(--exclude 'build/' --exclude '__pycache__/' --exclude 'generated/' --exclude '.git'
  --exclude '.gitignore' --exclude '*.o' --exclude '*.a' --exclude '*.pyc' --exclude '*.dSYM'
  --exclude '.DS_Store' --exclude '.chess-build-platform' --exclude 'opponents/'
  --exclude '/config/vga.conf' --exclude '/config/curves.conf' --exclude '/config/curves_peer.conf'
  --exclude '/config/tree.conf' --exclude '/talk_session*/' --exclude '/config/engine_*.txt')

# ---- the Pi a step works on ----------------------------------------------------------------------

# Sets PI, PI_NAME, HOST, TARGET, SOURCE (this Mac's project), JOBS, ROLE, STATS, LOCAL_HOME.
select_pi() {
    case $1 in
        rpi5)  PI=rpi5; PI_NAME="Pi 5"; HOST=$PI5_HOST; TARGET=$PI5_TARGET; SOURCE=$ROOT
               JOBS=4; ROLE=primary;;
        rpi3b) PI=rpi3b; PI_NAME="Pi 3B+"; HOST=$PI3B_HOST; TARGET=$PI3B_TARGET
               SOURCE="$(dirname "$ROOT")/demo_phase2_RPI3B"; JOBS=2; ROLE=secondary;;
        *) echo "deploy.sh: no Pi called $1" >&2; return 2;;
    esac
    STATS=/dev/shm/ece453-crt-$ROLE.stats          # the statistics the program writes (tools/crt.py)
    LOCAL_HOME=""
    case $HOST in local:*) LOCAL_HOME=${HOST#local:}; STATS=$LOCAL_HOME/shm/ece453-crt-$ROLE.stats;; esac
}
is_local() { [ -n "$LOCAL_HOME" ]; }
where() { if is_local; then echo "$LOCAL_HOME/$TARGET"; else echo "$HOST:$TARGET"; fi; }
pi_path() { if is_local; then echo "$LOCAL_HOME/$1"; else echo "$HOST:$1"; fi; }

# Runs a bash script on the selected Pi, in FOLDER (under its home; "" is the home). The script
# is read whole before it runs, so no command in it can swallow the rest of it.
pi_sh() {   # FOLDER SCRIPT
    local prologue=":"
    [ -n "$1" ] && prologue="cd $(printf %q "$1") || exit 1"
    if is_local; then
        (cd "$LOCAL_HOME" && HOME="$LOCAL_HOME" bash -c "$prologue
$2" </dev/null)
    else
        printf '%s\n%s\n' "$prologue" "$2" | ssh $SSH_OPTIONS "$HOST" 'bash -c "$(cat)"'
    fi
}
pi_rsync() { if is_local; then rsync "$@"; else rsync -e "ssh $SSH_OPTIONS" "$@"; fi; }

reach() {
    if pi_sh "" true >/dev/null 2>&1; then return 0; fi
    echo "FAIL: the $PI_NAME ($HOST) does not answer"
    if [ "$PI" = rpi3b ]; then echo "   (it is reached through the Pi 5 and the cable: is the Pi 5 up and the cable in?)"; fi
    return 1
}

# ---- the clock ---------------------------------------------------------------------------------

# Seconds the Pi's clock is behind this Mac's (negative: ahead), and the words for it.
clock_behind() { echo $(( $2 - $1 )); }            # PI_SECONDS MAC_SECONDS
clock_words() {
    if [ "$1" -ge -1 ] && [ "$1" -le 1 ]; then echo "within a second of this Mac's"
    elif [ "$1" -gt 0 ]; then echo "$1 s behind this Mac's"
    else echo "$(( -$1 )) s ahead of this Mac's"; fi
}
# The Pi 3B+ has no clock of its own and can boot without network time. A clock more than 60 s
# behind is set from this Mac's, so that copied files and new objects get true dates.
clock_check() {
    local pi behind
    pi=$(pi_sh "" 'date -u +%s' | tail -n 1)
    case "$pi" in ''|*[!0-9]*) echo "FAIL: the $PI_NAME's clock could not be read"; return 1;; esac
    behind=$(clock_behind "$pi" "$(date -u +%s)")
    if [ "$behind" -le 60 ]; then echo "   clock: $(clock_words "$behind")"; return 0; fi
    if [ $DRY_RUN = 1 ] || is_local; then
        echo "   clock: $(clock_words "$behind") (a deploy sets it from this Mac's clock)"; return 0
    fi
    if pi_sh "" "sudo -n date -u -s @$(date -u +%s) >/dev/null"; then
        echo "   clock: was $(clock_words "$behind"); set from this Mac's clock"
    else
        echo "   clock: $(clock_words "$behind"), and it could not be set (sudo -n date failed);"
        echo "          the build removes the objects if the clock is behind its last build"
    fi
}

# ---- step 1: the checks on this Mac --------------------------------------------------------------

# What the source viewer's check says: pass, stale (only "stale copy:" lines, the C4 check of
# code.md 2.5: an outside tree such as the chessboard firmware moved on, so the copies here are
# older than it but still what was synced) or fail. Problems are read from its standard error;
# a failure that names nothing there is a failure.
viewer_verdict() {   # STATUS STDERR_FILE
    local stale other
    if [ "$1" = 0 ]; then echo pass; return; fi
    stale=$(grep -c 'stale copy:' "$2")
    other=$(grep -v 'stale copy:' "$2" | grep -c '[^[:space:]]')
    if [ "$stale" -gt 0 ] && [ "$other" = 0 ]; then echo stale; else echo fail; fi
}
viewer_check() {
    local tool=tools/sync_software_view.py status
    if [ -f "$ROOT/tools/software_view.py" ]; then tool=tools/software_view.py; fi
    (cd "$ROOT" && python3 "$tool" --check) >"$LOG_DIR/viewer.out" 2>"$LOG_DIR/viewer.err"
    status=$?
    case $(viewer_verdict "$status" "$LOG_DIR/viewer.err") in
        pass)  echo "   the source viewer's files: in step ($tool --check)";;
        stale) echo "   WARNING: the source viewer's copies are older than their trees (the deploy goes on"
               echo "            with the copies as committed). To refresh them: make software_view, commit."
               sed 's/^/            /' "$LOG_DIR/viewer.err";;
        *)     echo "FAIL: the source viewer's check ($tool --check):"
               cat "$LOG_DIR/viewer.out" "$LOG_DIR/viewer.err" | sed 's/^/   /' | tail -n 30
               return 1;;
    esac
}
mac_checks() {   # rpi5 | rpi3b | both
    mkdir -p "$LOG_DIR" || return 1
    echo "== this Mac: the checks before a deploy"
    if [ "$1" != rpi5 ]; then
        if [ $DRY_RUN = 1 ]; then
            # A dry run changes nothing here either: it only checks the copies.
            if (cd "$ROOT" && python3 tools/sync_rpi3b.py --check) >"$LOG_DIR/sync.log" 2>&1; then
                echo "   the Pi 3B+ copies: $(tail -n 1 "$LOG_DIR/sync.log")"
            else
                echo "   the Pi 3B+ copies are NOT in step: a deploy syncs them first (the list below"
                echo "   is what is sent from the folder as it is now)"
            fi
        elif (cd "$ROOT" && python3 tools/sync_rpi3b.py && python3 tools/sync_rpi3b.py --check) >"$LOG_DIR/sync.log" 2>&1; then
            echo "   the Pi 3B+ copies: $(tail -n 1 "$LOG_DIR/sync.log")"
        else
            echo "FAIL: tools/sync_rpi3b.py:"; sed 's/^/   /' "$LOG_DIR/sync.log" | tail -n 30; return 1
        fi
    fi
    if (cd "$ROOT" && make --no-print-directory check_linux STRICT=1) >"$LOG_DIR/linux_check.log" 2>&1; then
        echo "   the Linux check (both projects compiled for the Pis): passed"
        grep 'units checked' "$LOG_DIR/linux_check.log" | sed 's/^/     /'
    else
        echo "FAIL: make check_linux STRICT=1 (log: $LOG_DIR/linux_check.log):"
        sed 's/^/   /' "$LOG_DIR/linux_check.log" | tail -n 30; return 1
    fi
    viewer_check
}

# ---- steps 2 to 7 on one Pi ----------------------------------------------------------------------

# Step 2 and 6: the user's four settings files on the Pi, one line each (sha256, or absent; all
# absent on a Pi that has no copy of the project yet).
settings_sums() {
    pi_sh "" "for f in $SETTINGS; do p=$(printf %q "$TARGET")/\$f
    if [ -f \"\$p\" ]; then echo \"\$(sha256sum < \"\$p\" | cut -d ' ' -f 1)  \$f\"; else echo \"absent  \$f\"; fi
done"
}
settings_words() {   # the output of settings_sums
    local present absent
    present=$(printf '%s\n' "$1" | awk 'NF == 2 && $1 != "absent" { printf "%s%s", sep, $2; sep = ", " }')
    absent=$(printf '%s\n' "$1" | awk '$1 == "absent" { printf "%s%s", sep, $2; sep = ", " }')
    echo "== $PI_NAME: the user's settings files (never sent): present ${present:-none}; absent ${absent:-none}"
}

count() { if [ "$1" = 1 ]; then echo "1 $2"; else echo "$1 ${2}s"; fi; }   # N WORD: "1 file", "3 files"
# rsync's itemized changes: "<f" or ">f" a file sent, "c" a folder or link made, "*deleting" a
# delete. ".f..T...." (a date differs, nothing sent: no -t, on purpose) is not a change.
changes_of() { grep -E '^([<>]f|c|\*deleting)' || true; }
report_changes() {   # RSYNC_OUTPUT PREFIX (prefix: the mirror's folder, so each line is a full path)
    local all sent deleted vendor listed
    all=$(printf '%s\n' "$1" | changes_of)
    if [ -z "$all" ]; then echo "   nothing to send"; return 0; fi
    sent=$(printf '%s\n' "$all" | grep -c '^[<>]f')
    deleted=$(printf '%s\n' "$all" | grep -c '^\*deleting')
    vendor=$(printf '%s\n' "$all" | grep '^[<>]f' | grep -c ' vendor/')
    listed=$(printf '%s\n' "$all" | grep -v '^c' | grep -v -c ' vendor/')
    printf '%s\n' "$all" | grep -v '^c' | grep -v ' vendor/' | head -n 25 |
        sed -E "s#^(\*deleting +|[^ ]+ +)#   \1$2#"
    [ "$listed" -gt 25 ] && echo "   ... and $((listed - 25)) more"
    [ "$vendor" = 0 ] && vendor="" || vendor=", $vendor of them under vendor/"
    echo "   ($(count "$sent" file) sent$vendor, $deleted deleted$([ $DRY_RUN = 1 ] && echo '; a dry run: nothing changed'))"
}
# The fall-back copy (DEPLOY_COPY=touch): rsync -a kept this Mac's dates, so every file it sent
# is touched on the Pi, where make then rebuilds it.
touch_sent() {   # RSYNC_OUTPUT FOLDER
    local list
    list=$(printf '%s\n' "$1" | grep -E '^[<>]f' | sed -E 's/^[^ ]+ +//')
    [ -n "$list" ] || return 0
    pi_sh "$2" "while IFS= read -r f; do touch -- \"\$f\"; done <<'ECE453_SENT'
$list
ECE453_SENT"
}
copy_tree() {   # SOURCE_FOLDER PI_FOLDER PREFIX RSYNC_ARGS...: one copy, reported
    local from=$1 to=$2 prefix=$3 out dry=""
    shift 3
    [ $DRY_RUN = 1 ] && dry=-n
    if [ "$COPY_MODE" = touch ]; then
        out=$(pi_rsync -az -i $dry "$@" "$from/" "$(pi_path "$to")/" 2>&1)
    else
        out=$(pi_rsync -rlpz --checksum -i $dry "$@" "$from/" "$(pi_path "$to")/" 2>&1)
    fi || { printf '%s\n' "$out" | tail -n 20 | sed 's/^/   /'; echo "FAIL: rsync to $(where)"; return 1; }
    report_changes "$out" "$prefix"
    if [ "$COPY_MODE" = touch ] && [ $DRY_RUN = 0 ]; then touch_sent "$out" "$to"; fi
}
# Step 3: everything but the excludes, without deleting. Step 4: visual_lab/talk/ as a mirror.
copy_project() {
    local talk=""
    [ -d "$SOURCE/visual_lab/talk" ] && talk="--exclude /visual_lab/talk/"
    echo "== $PI_NAME: copying $(basename "$SOURCE") to $(where)"
    copy_tree "$SOURCE" "$TARGET" "" "${EXCLUDES[@]}" $talk
}
mirror_talk() {
    [ -d "$SOURCE/visual_lab/talk" ] || return 0
    echo "== $PI_NAME: mirroring visual_lab/talk/ (the only place a deploy deletes)"
    copy_tree "$SOURCE/visual_lab/talk" "$TARGET/visual_lab/talk" "visual_lab/talk/" --delete --exclude .DS_Store
}

# Step 5: platform/generated/deployed.txt on the Pi says which commit it holds.
stamp_text() {
    local commit branch dirty=0 top
    commit=$(git -C "$SOURCE" rev-parse --short=12 HEAD 2>/dev/null) || commit=unknown
    branch=$(git -C "$SOURCE" rev-parse --abbrev-ref HEAD 2>/dev/null) || branch=unknown
    [ -n "$(git -C "$SOURCE" status --porcelain -- . 2>/dev/null | head -n 1)" ] && dirty=1
    top=$(git -C "$SOURCE" rev-parse --show-toplevel 2>/dev/null) || top=$SOURCE
    echo "commit=$commit branch=$branch dirty=$dirty from=$(basename "$top") at=$(date -u +%Y-%m-%dT%H:%M:%SZ)"
}
write_stamp() {
    local stamp
    stamp=$(stamp_text)
    pi_sh "$TARGET" "mkdir -p platform/generated && printf '%s\n' $(printf %q "$stamp") > platform/generated/deployed.txt" || return 1
    echo "== $PI_NAME: stamped (what was copied) $stamp"
    [ "${stamp#*dirty=1}" = "$stamp" ] || echo "   (dirty=1: this Mac's folder has changes that are not committed)"
}
stamp_of() { pi_sh "$TARGET" 'cat platform/generated/deployed.txt 2>/dev/null'; }
commit_of() { printf '%s\n' "$1" | sed -n 's/^commit=\([^ ]*\).*/\1/p'; }

# Step 7, on the Pi: values first, then the fixed text.
build_script() {
    printf 'JOBS=%q LOCK=%q PI=%q\n' "$JOBS" "$LOCK" "$PI"
    cat <<'EOF'
mkdir -p platform/generated && touch platform/generated/.now || exit 1
# A Pi whose clock went back since its last build sees its objects as newer than any source:
# remove them, so that everything is built again.
if [ -n "$(find build -type f -newer platform/generated/.now -print -quit 2>/dev/null)" ]; then
    echo "   this Pi's clock is behind its last build: objects removed"
    rm -rf build/obj build/obj_drm build/worker build/tree build/gen
fi
if command -v flock >/dev/null 2>&1; then
    flock -n "$LOCK" true || echo "waiting for the lock: a run, a record or a bench is using this Pi"
    locked() { flock "$LOCK" "$@"; }
else locked() { echo "(no flock on this machine: built without the lock)"; "$@"; }; fi
locked make -j"$JOBS" all 2>&1 | tail -n 30 | sed 's/^/   /'
status=${PIPESTATUS[0]}
# The second display's test master is not part of its project's "all" (lane second-main).
if [ "$status" = 0 ] && [ "$PI" = rpi3b ]; then
    if make -n build/second_feed >/dev/null 2>&1; then
        locked make build/second_feed 2>&1 | tail -n 5 | sed 's/^/   /'
        status=${PIPESTATUS[0]}
    else
        echo "   build/second_feed: no rule for it in this build yet"
    fi
fi
exit "$status"
EOF
}
build_project() {
    local started status
    started=$(date +%s)
    echo "== $PI_NAME: building (make -j$JOBS all, under the lock $LOCK)"
    pi_sh "$TARGET" "$(build_script)"
    status=$?
    if [ $status != 0 ]; then echo "FAIL: the build on the $PI_NAME (status $status)"; return 1; fi
    echo "   built in $(( $(date +%s) - started )) s"
}
restart_pi() {
    echo "== $PI_NAME: make restart"
    pi_sh "$TARGET" 'make --no-print-directory restart 2>&1 | tail -n 5 | sed "s/^/   /"; exit ${PIPESTATUS[0]}' ||
        { echo "FAIL: make restart on the $PI_NAME"; return 1; }
}

# Steps 2 to 7 for the selected Pi (step 1 and the clock come before).
deploy_project() {
    local before after
    before=$(settings_sums) || { echo "FAIL: the settings files' checksums could not be read"; return 1; }
    settings_words "$before"
    copy_project || return 1
    mirror_talk || return 1
    if [ $DRY_RUN = 1 ]; then echo "   (a dry run stops here: nothing was copied, stamped or built)"; return 0; fi
    write_stamp || { echo "FAIL: the stamp could not be written"; return 1; }
    after=$(settings_sums) || { echo "FAIL: the settings files' checksums could not be read again"; return 1; }
    if [ "$before" != "$after" ]; then
        echo "FAIL: a settings file changed on the Pi"
        echo "   before:"; printf '%s\n' "$before" | sed 's/^/     /'
        echo "   after:";  printf '%s\n' "$after" | sed 's/^/     /'
        return 1
    fi
    echo "== $PI_NAME: the settings files are unchanged (sha256 before and after the copy)"
    build_project
}

# ---- rpi5, rpi3b, both ---------------------------------------------------------------------------

deploy_one() {   # rpi5 | rpi3b
    select_pi "$1" || return 2
    echo "== $PI_NAME ($(where))"
    reach || return 1
    clock_check || return 1
    deploy_project || return 1
    [ $DRY_RUN = 1 ] && return 0
    if [ $RESTART = 1 ]; then restart_pi || return 1; else echo "   not restarted: the CRT still shows the old build (--restart)"; fi
}
# The newest statistics line of the Pi 5 written after SINCE (its clock) says link=up.
wait_link_up() {   # SINCE
    local waited=0 line t
    echo "== waiting for the link (up to $LINK_WAIT s): link=up in the Pi 5's statistics"
    while [ $waited -le $LINK_WAIT ]; do
        line=$(pi_sh "" "awk '!/^#/ { l = \$0 } END { print l }' $STATS 2>/dev/null")
        t=${line%% *}
        case "$t" in ''|*[!0-9]*) t=0;; esac
        case " $line " in
            *" link=up "*) if [ "$t" -ge "$1" ]; then echo "   link=up after $waited s"; return 0; fi;;
        esac
        sleep 2; waited=$((waited + 2))
    done
    echo "FAIL: no link=up in the Pi 5's statistics within $LINK_WAIT s of the restart"
    return 1
}
deploy_both() {
    local s5 s3 pid log3 since stamp5 stamp3
    select_pi rpi5; echo "== Pi 5 ($(where))"
    reach || { echo "   nothing deployed: the Pi 3B+ is reached through the Pi 5"; return 1; }
    clock_check || return 1
    select_pi rpi3b; echo "== Pi 3B+ ($(where))"
    reach || { echo "   nothing deployed"; return 1; }
    clock_check || return 1
    log3="$LOG_DIR/rpi3b.log"
    mkdir -p "$LOG_DIR" || return 1
    echo "== Pi 3B+: deploying in the background (its build can take minutes; log $log3)"
    ( deploy_project ) >"$log3" 2>&1 &
    pid=$!
    ( select_pi rpi5; deploy_project ); s5=$?
    echo "== Pi 3B+: waiting for its deploy"
    wait $pid; s3=$?
    sed 's/^/ | /' "$log3"
    if [ $s5 != 0 ] || [ $s3 != 0 ]; then
        echo "FAIL: $([ $s5 != 0 ] && echo "the Pi 5")$([ $s5 != 0 ] && [ $s3 != 0 ] && echo " and ")$([ $s3 != 0 ] && echo "the Pi 3B+") failed: nothing was restarted"
        return 1
    fi
    [ $DRY_RUN = 1 ] && return 0
    select_pi rpi5; stamp5=$(stamp_of)
    select_pi rpi3b; stamp3=$(stamp_of)
    if [ -z "$(commit_of "$stamp5")" ] || [ "$(commit_of "$stamp5")" != "$(commit_of "$stamp3")" ]; then
        echo "FAIL: the two stamps differ (Pi 5: $stamp5; Pi 3B+: $stamp3)"; return 1
    fi
    if [ $RESTART = 0 ]; then
        echo "== both Pis hold commit $(commit_of "$stamp5"); not restarted, the CRTs still show the old build (--restart)"
        return 0
    fi
    select_pi rpi5; since=$(pi_sh "" 'date -u +%s') || return 1
    select_pi rpi3b; restart_pi || return 1
    select_pi rpi5; restart_pi || return 1
    wait_link_up "$since" || return 1
    echo "== both Pis run commit $(commit_of "$stamp5")"
    echo "   Pi 5:   $stamp5"
    echo "   Pi 3B+: $stamp3"
}
cmd_deploy() {   # rpi5 | rpi3b | both, then options
    local which=$1
    shift
    while [ $# -gt 0 ]; do
        case $1 in
            --restart) RESTART=1;;
            --dry-run) DRY_RUN=1;;
            *) usage_error "unknown option for $which: $1"; return 2;;
        esac
        shift
    done
    if [ $DRY_RUN = 1 ] && [ $RESTART = 1 ]; then echo "(a dry run: --restart is ignored)"; RESTART=0; fi
    mac_checks "$which" || return 1
    case $which in
        both) deploy_both;;
        *) deploy_one "$which";;
    esac
}

# ---- status ------------------------------------------------------------------------------------

status_script() {
    printf 'SETTINGS=%q PROJECT=%q\n' "$SETTINGS" "$TARGET"
    cat <<'EOF'
date -u +%s
echo "   free space: $(df -h "$HOME" | awk 'NR == 2 { print $4 " of " $2 }')"
echo "   eth0 (the cable between the Pis): carrier $(cat /sys/class/net/eth0/carrier 2>/dev/null || echo '?')"
cd "$PROJECT" 2>/dev/null || { echo "   no project at ~/$PROJECT"; exit 0; }
for f in $SETTINGS; do
    if [ -f "$f" ]; then echo "   $f: present, sha256 $(sha256sum "$f" | cut -c 1-16)..."
    else echo "   $f: absent"; fi
done
status=$(make --no-print-directory status 2>&1)
case "$status" in      # make status prints the stamp itself on a build with lane plat-mode's targets
    *"deployed: "*) ;;
    *) echo "   deployed: $(cat platform/generated/deployed.txt 2>/dev/null || echo 'no stamp')";;
esac
echo "   make status:"
printf '%s\n' "$status" | sed 's/^/     /'
EOF
}
cmd_status() {
    local which out pi_time pi5_down=0 status=0
    for which in rpi5 rpi3b; do
        select_pi $which
        echo "== $PI_NAME ($(where))"
        if [ $which = rpi3b ] && [ $pi5_down = 1 ]; then
            echo "   not tried: the Pi 3B+ is reached through the Pi 5"; status=1; continue
        fi
        if ! out=$(pi_sh "" "$(status_script)" 2>/dev/null); then
            echo "   does not answer$([ $which = rpi3b ] && echo " (through the Pi 5 and the cable)")"
            [ $which = rpi5 ] && pi5_down=1
            status=1; continue
        fi
        pi_time=${out%%$'\n'*}
        case "$pi_time" in
            ''|*[!0-9]*) echo "   reachable; its clock could not be read";;
            *) echo "   reachable; clock $(clock_words "$(clock_behind "$pi_time" "$(date -u +%s)")")";;
        esac
        printf '%s\n' "${out#*$'\n'}"
    done
    return $status
}

# ---- jobs on a Pi: run and record ----------------------------------------------------------------

# A job is a bash script that runs detached on the Pi (setsid nohup) from the project folder,
# in platform/generated/runs/<id>/, with its log job.log; it writes "status=N" there last.
# The part every job shares: the lock, the trap that brings the show back, old folders removed.
job_prologue() {
    cat <<'EOF'
set -u
PROJECT_DIR=$PWD
J=$PROJECT_DIR/$JOB                      # this job's folder: script, log, status, results
echo $$ > "$J/pid"                       # so that a watcher sees a job that died without a status
log() { printf '[%s] %s\n' "$(date +%H:%M:%S)" "$*"; }
status=1; have_lock=0
desktop_was=$(systemctl is-active lightdm 2>/dev/null || true)
job_end() { :; }                         # the kind's own clean-up; the body below may replace it
# On any exit (the end, a failed step, a signal, a dropped connection): the job's own clean-up,
# then "make start", so that the CRT is never left dark; the status file comes last.
finish() {
    trap - EXIT HUP INT TERM
    job_end
    if [ "$have_lock" = 1 ]; then
        log "make start: the show comes back on the CRT"
        make --no-print-directory start </dev/null 2>&1 9>&- | tail -n 4 | sed 's/^/  /'
        [ "${PIPESTATUS[0]}" = 0 ] || log "make start FAILED: the CRT may be dark (on the Pi: make start)"
        [ "$desktop_was" = active ] && log "the desktop ran before this job; make desktop-mode brings it back"
    fi
    log "the job ends with status $status"
    echo "status=$status" > "$J/status"
}
trap finish EXIT
trap 'status=129; exit 129' HUP
trap 'status=130; exit 130' INT
trap 'status=143; exit 143' TERM
exec 9>"$LOCK"
log "waiting for the lock $LOCK (deploys and benches take it too)"
if ! flock -w 900 9; then log "the lock stayed taken for 15 minutes: nothing was done"; exit 1; fi
have_lock=1
# Keep the newest 20 job folders.
ls -1dt platform/generated/runs/*/ 2>/dev/null | tail -n +21 | xargs -r rm -rf
EOF
}
# run: make stop; one launcher, bounded; the results gathered; make start (the trap).
run_body() {
    cat <<'EOF'
feed=""; sampler=""; stopped=0; log_from=""
mkdir -p "$J/shots"
job_end() {
    [ -n "$feed" ] && { kill "$feed"; wait "$feed"; } 2>/dev/null
    [ -n "$sampler" ] && { kill "$sampler"; wait "$sampler"; } 2>/dev/null
    if [ "$stopped" = 1 ]; then
        for name in phase2_primary phase2_primary_ phase2_secondar live_game_worke; do pkill -x "$name"; done
    fi
    # The statistics (one line a second, the newest 120 in the file: sampled every 5 s), the
    # part of the launcher's log this run wrote, and the files asked for.
    [ -f "$STATS" ] && cat "$STATS" >> "$J/stats_raw.txt"
    if [ -f "$J/stats_raw.txt" ]; then
        awk '!/^#/ && !seen[$1]++' "$J/stats_raw.txt" | sort -n > "$J/stats.txt"; rm -f "$J/stats_raw.txt"
    fi
    [ -n "$log_from" ] && tail -c +"$((log_from + 1))" platform/generated/launcher.log > "$J/launcher.log"
    for pattern in ${FETCH[@]+"${FETCH[@]}"}; do
        for f in $pattern; do [ -f "$f" ] && mkdir -p "$J/fetched/$(dirname "$f")" && cp "$f" "$J/fetched/$f"; done
    done
}
log "make stop: the show leaves the CRT for this run"
stopped=1
make --no-print-directory stop </dev/null 2>&1 9>&- | sed 's/^/  /'
# A launcher left running in another copy would restart its program in the middle of the run.
for copy in "$HOME"/Desktop/lane_* "$HOME"/Desktop/opt_* "$HOME"/Desktop/p2_*; do
    [ -f "$copy/Makefile" ] && make -C "$copy" --no-print-directory stop </dev/null >/dev/null 2>&1 9>&-
done
rm -f "$STATS"
mkdir -p platform/generated && touch platform/generated/launcher.log
log_from=$(( $(wc -c < platform/generated/launcher.log) ))
( while sleep 5; do cat "$STATS" 2>/dev/null; done ) >> "$J/stats_raw.txt" 9>&- &
sampler=$!
arguments=(--backend drm)
if [ "$ROLE" = primary ]; then
    environment=(LAB_NO_RESTART=1 "LAB_TALK_SCRIPT=@$J/script.talk" "LAB_TALK_CAPTURE=$J/shots")
    arguments+=(--mode talk --seconds "$RUN_SECONDS")
else
    environment=(LAB_NO_RESTART=1 "LAB_SECOND_SHOTS=$J/shots")
    arguments+=(--seconds "$RUN_SECONDS")
    if [ ${#FEED[@]} -gt 0 ]; then
        if [ ! -x build/second_feed ]; then log "no build/second_feed here (a deploy builds it): nothing was run"; exit 1; fi
        log "the master: build/second_feed --port $FEED_PORT ${FEED[*]} (on 127.0.0.1)"
        build/second_feed --port "$FEED_PORT" "${FEED[@]}" > "$J/feed.log" 2>&1 </dev/null 9>&- &
        feed=$!
        sleep 0.5
        arguments+=(--master 127.0.0.1 --port "$FEED_PORT")
    fi
fi
environment+=(${RUN_ENV[@]+"${RUN_ENV[@]}"})
arguments+=(${PROGRAM_ARGS[@]+"${PROGRAM_ARGS[@]}"})
log "the launcher, for at most $LIMIT s: ${environment[*]} python3 platform/phase2_launcher.py ${arguments[*]}"
env "${environment[@]}" timeout -k 10 "$LIMIT" python3 platform/phase2_launcher.py "${arguments[@]}" \
    </dev/null >/dev/null 2>&1 9>&-
status=$?
case $status in
    0) log "the program ended by itself (status 0)";;
    3) log "the script's expect failed (status 3: TALK SCRIPT FAIL in launcher.log)";;
    124|137) log "the time limit of $LIMIT s ended the run (status $status)";;
    *) log "the program ended with status $status (launcher.log says why)";;
esac
EOF
}
# record: each step is logged and the next one runs even when one fails; each step gets
# LAB_WORKER_CPUS=3 (the search on CPU 3, off the cores that draw the show), make start does not.
record_body() {
    cat <<'EOF'
steps=()
[ "$BENCH" = 1 ] && steps+=("make --no-print-directory stop")
steps+=("make --no-print-directory talk_session")
if [ "$BENCH" = 1 ]; then
    steps+=("make --no-print-directory engine_bench" "make --no-print-directory engine_ladder")
    if [ -d "$HOME/Desktop/phase2_bench/python_chess" ]; then steps+=("make --no-print-directory engine_python")
    else log "no ~/Desktop/phase2_bench/python_chess: make engine_python is left out (tools/engine_python_pack.sh)"; fi
fi
failed=0; n=0
for step in "${steps[@]}"; do
    n=$((n + 1)); started=$(date +%s)
    log "step $n of ${#steps[@]}: $step"
    env LAB_WORKER_CPUS=3 timeout -k 10 "$STEP_LIMIT" $step </dev/null 2>&1 9>&-
    s=$?
    log "step $n of ${#steps[@]}: status $s after $(( $(date +%s) - started )) s"
    [ "$s" = 0 ] || failed=$((failed + 1))
done
log "$(( ${#steps[@]} - failed )) of ${#steps[@]} steps passed"
[ "$failed" = 0 ] && status=0
EOF
}
# A job on a local stand-in would run make, pkill and the launcher on this Mac itself: refused,
# except by tests/deploy_copy_test.sh, which puts stand-ins for them first on its PATH.
local_jobs_allowed() { return 1; }
# A word list as a bash array assignment, each word quoted for the Pi's shell.
array_line() {   # NAME WORDS...
    local name=$1 word
    shift
    printf '%s=(' "$name"
    for word in "$@"; do printf ' %q' "$word"; done
    printf ' )\n'
}

# Starts the job in LOCAL_RUN/sent (job.sh, maybe script.talk) on the Pi, watches its log, then
# fetches its folder into LOCAL_RUN. Returns the job's status.
job_go() {   # JOB_ID LOCAL_RUN POLL_SECONDS
    local id=$1 here=$2 every=$3 dir="platform/generated/runs/$1" status
    pi_sh "$TARGET" "mkdir -p $(printf %q "$dir")" || { echo "FAIL: the job's folder on the $PI_NAME"; return 1; }
    pi_rsync -r "$here/sent/" "$(pi_path "$TARGET/$dir")/" || { echo "FAIL: the job could not be sent"; return 1; }
    pi_sh "$TARGET" "setsid nohup bash $dir/job.sh > $dir/job.log 2>&1 < /dev/null &" ||
        { echo "FAIL: the job did not start"; return 1; }
    echo "== $PI_NAME: job $id started, detached (its log: ~/$TARGET/$dir/job.log)"
    job_watch "$dir" "$every"
    status=$?
    echo "== fetching ~/$TARGET/$dir into $here"
    pi_rsync -rz "$(pi_path "$TARGET/$dir")/" "$here/" >/dev/null 2>&1 || echo "   (the fetch failed: tools/deploy.sh fetch, or copy it by hand)"
    return $status
}
# Prints the job's log as it grows until its status file exists. A connection that stays lost
# for LOST_WAIT seconds ends the watching, not the job.
job_watch() {   # DIR POLL_SECONDS
    local dir=$1 every=$2 shown=0 out head lines count done_as began answered
    began=$(date +%s); answered=$began                # the watch's start, the Pi's last answer
    trap 'echo; echo "stopped watching: the job goes on on the $PI_NAME (its log: ~/$TARGET/$dir/job.log)"; exit 130' INT
    while :; do
        # The status first: once it exists, the log holds every line the job wrote. A job whose
        # process is gone without one (the Pi restarted, a kill -9) is "vanished"; one that has
        # not written its pid yet is "starting".
        if out=$(pi_sh "$TARGET" "s=running
if [ -f $dir/status ]; then s=\$(cat $dir/status)
elif [ ! -f $dir/pid ]; then s=starting
elif ! kill -0 \$(cat $dir/pid) 2>/dev/null; then
    s=vanished; [ -f $dir/status ] && s=\$(cat $dir/status)
fi
n=0; [ -f $dir/job.log ] && n=\$((\$(wc -l < $dir/job.log)))
echo \"\$n \$s\"
[ \"\$n\" -gt $shown ] && tail -n +$((shown + 1)) $dir/job.log | head -n \$((n - $shown))
true"); then
            answered=$(date +%s)
            head=${out%%$'\n'*}
            lines=""; [ "$out" != "$head" ] && lines=${out#*$'\n'}
            [ -n "$lines" ] && printf '%s\n' "$lines" | sed 's/^/   /'
            read -r count done_as <<< "$head"
            case "$count" in ''|*[!0-9]*) ;; *) shown=$count;; esac
            case "$done_as" in
                status=*) trap - INT; return "${done_as#status=}";;
                vanished) trap - INT; echo "the job on the $PI_NAME ended without a status (did the Pi restart?)"; return 1;;
                starting) if [ $(( $(date +%s) - began )) -ge $START_WAIT ]; then
                              trap - INT; echo "the job on the $PI_NAME did not start (its log is above)"; return 1
                          fi;;
            esac
        else
            if [ $(( $(date +%s) - answered )) -ge $LOST_WAIT ]; then
                trap - INT
                echo "the $PI_NAME has not answered for $LOST_WAIT s; the job goes on there by itself"
                echo "   its log: ssh $HOST tail -n 40 $TARGET/$dir/job.log"
                return 1
            fi
        fi
        sleep "$every"
    done
}
# What a run made, in short: the shots, the statistics by slide, the log's main lines.
run_summary() {   # LOCAL_RUN
    local shots
    shots=$(ls "$1/shots" 2>/dev/null | grep -c '\.png$')
    echo "   $(count "$shots" shot) in $1/shots"
    if [ -s "$1/stats.txt" ]; then
        echo "   by slide (from the statistics, one line a second):"
        awk '{
            key = $10
            missed = 0; rcpu = ""
            for (i = 11; i <= NF; i++) {
                if ($i ~ /^slide=/) key = substr($i, 7)
                if ($i ~ /^missed=/) missed = substr($i, 8) + 0
                if ($i ~ /^rcpu_ms=/) rcpu = substr($i, 9) + 0
            }
            if (!(key in seconds)) order[++keys] = key
            seconds[key] += $2; frames[key] += $3; lost[key] += missed
            if ($6 > worst[key]) worst[key] = $6
            if (rcpu != "") { rsum[key] += rcpu; rn[key]++ }
        } END {
            for (k = 1; k <= keys; k++) {
                key = order[k]
                fps = 0
                if (seconds[key] > 0) fps = frames[key] / seconds[key]
                printf "     %-22s %5.0f s  %5.1f fps  worst frame %6.1f ms  missed %d", key, seconds[key], fps, worst[key], lost[key]
                if (rn[key]) printf "  render thread %.2f ms", rsum[key] / rn[key]
                printf "\n"
            }
        }' "$1/stats.txt"
    fi
    if [ -s "$1/launcher.log" ]; then
        grep -E 'TALK SCRIPT|Talk closed|^PROFILE|^TIMING|Slow frame|SLOW FRAME|launch failed|Program ' "$1/launcher.log" |
            head -n 30 | sed 's/^/   | /'
    fi
}
cmd_run() {   # rpi5 | rpi3b, then options
    local which=${1:-} script="" hold="" seconds=300 args="" envs="" globs="" id here words word
    [ "$which" = rpi5 ] || [ "$which" = rpi3b ] || { usage_error "run rpi5|rpi3b ..."; return 2; }
    shift
    while [ $# -gt 0 ]; do
        case $1 in
            --script)  [ $# -ge 2 ] || { usage_error "--script needs a value"; return 2; }; script=$2; shift;;
            --hold)    [ $# -ge 2 ] || { usage_error "--hold needs a view"; return 2; }; hold=$2; shift;;
            --env)     [ $# -ge 2 ] || { usage_error "--env needs NAME=VALUE"; return 2; }
                       case $2 in [A-Za-z_]*=*) ;; *) usage_error "--env $2: not NAME=VALUE"; return 2;; esac
                       case ${2%%=*} in *[!A-Za-z0-9_]*) usage_error "--env $2: not NAME=VALUE"; return 2;; esac
                       envs="$envs $(printf %q "$2")"; shift;;
            --seconds) case ${2:-} in ''|*[!0-9]*) usage_error "--seconds needs whole seconds"; return 2;; esac
                       seconds=$2; shift;;
            --fetch)   [ $# -ge 2 ] || { usage_error "--fetch needs a pattern"; return 2; }
                       globs="$globs $(printf %q "$2")"; shift;;
            --args)    [ $# -ge 2 ] || { usage_error "--args needs words"; return 2; }; args=$2; shift;;
            --dry-run) DRY_RUN=1;;
            *) usage_error "unknown option for run: $1"; return 2;;
        esac
        shift
    done
    select_pi "$which" || return 2
    if [ "$which" = rpi5 ]; then
        [ -n "$script" ] || { usage_error "run rpi5 needs --script FILE or --script 'STEPS'"; return 2; }
        [ -z "$hold" ] || { usage_error "--hold is for run rpi3b (a view of build/second_feed)"; return 2; }
    elif [ -n "$script" ] && [ -n "$hold" ]; then
        usage_error "run rpi3b takes --script or --hold, not both"; return 2
    fi
    id="run-$(date -u +%Y%m%d-%H%M%S)"
    here="$ROOT/build/from_${which#r}/$id"          # build/from_pi5/run-<time>, build/from_pi3b/...
    [ $DRY_RUN = 1 ] && here="$LOG_DIR/dry_run"
    rm -rf "$here/sent" && mkdir -p "$here/sent" || return 1
    {
        printf 'JOB=%q ROLE=%q LOCK=%q STATS=%q FEED_PORT=%q RUN_SECONDS=%q LIMIT=%q\n' \
            "platform/generated/runs/$id" "$ROLE" "$LOCK" "$STATS" "$FEED_PORT" "$seconds" "$((seconds + 120))"
        eval "array_line RUN_ENV $envs"
        eval "array_line FETCH $globs"
        words=(); read -r -a words <<< "$args"
        array_line PROGRAM_ARGS ${words[@]+"${words[@]}"}
        if [ "$which" = rpi5 ]; then array_line FEED
        elif [ -n "$script" ]; then array_line FEED --script "$script"
        elif [ -n "$hold" ]; then array_line FEED --hold "$hold"
        else array_line FEED; fi
        job_prologue
        run_body
    } > "$here/sent/job.sh"
    if [ "$which" = rpi5 ]; then
        # A file's text, or the steps themselves ("slide video; until ready; wait 12; quit").
        if [ -f "$script" ]; then cp "$script" "$here/sent/script.talk"
        else printf '%s\n' "$script" > "$here/sent/script.talk"; fi
    fi
    if [ $DRY_RUN = 1 ]; then
        echo "== a dry run: nothing is sent and the $PI_NAME is not contacted"
        echo "   would send $here/sent/ to $(where)/platform/generated/runs/$id/ and start it detached:"
        echo "   cd ~/$TARGET && setsid nohup bash platform/generated/runs/$id/job.sh > platform/generated/runs/$id/job.log 2>&1 < /dev/null &"
        if [ -f "$here/sent/script.talk" ]; then echo "== the script (script.talk):"; sed 's/^/   /' "$here/sent/script.talk"; fi
        echo "== the job (job.sh):"; sed 's/^/   /' "$here/sent/job.sh"
        return 0
    fi
    if is_local && ! local_jobs_allowed; then echo "deploy.sh: run needs a Pi; with a local host only --dry-run" >&2; return 2; fi
    reach || return 1
    job_go "$id" "$here" "$POLL_RUN"
    status=$?
    echo "== the run on the $PI_NAME ended with status $status"
    run_summary "$here"
    ln -sfn "$id" "$ROOT/build/from_${which#r}/latest_run"
    return $status
}
cmd_record() {
    local bench=0 yes=0 id here answer
    while [ $# -gt 0 ]; do
        case $1 in
            --bench) bench=1;;
            --yes) yes=1;;
            --dry-run) DRY_RUN=1;;
            *) usage_error "unknown option for record: $1"; return 2;;
        esac
        shift
    done
    select_pi rpi5
    if [ $bench = 1 ] && [ $DRY_RUN = 0 ] && [ $yes = 0 ]; then
        if [ -t 0 ]; then
            printf 'record --bench stops the show: the main CRT is dark for some minutes (the ladder alone\ntakes about 9). Go on? [y/N] '
            read -r answer
            case $answer in y|Y|yes) ;; *) echo "not started"; return 1;; esac
        else
            echo "deploy.sh: record --bench darkens the main CRT for minutes; with the user's word, add --yes" >&2
            return 2
        fi
    fi
    id="record-$(date -u +%Y%m%d-%H%M%S)"
    here="$ROOT/build/from_pi5/$id"
    [ $DRY_RUN = 1 ] && here="$LOG_DIR/dry_run"
    rm -rf "$here/sent" && mkdir -p "$here/sent" || return 1
    {
        printf 'JOB=%q LOCK=%q BENCH=%q STEP_LIMIT=%q\n' "platform/generated/runs/$id" "$LOCK" "$bench" "$STEP_LIMIT"
        job_prologue
        record_body
    } > "$here/sent/job.sh"
    if [ $DRY_RUN = 1 ]; then
        echo "== a dry run: nothing is sent and the Pi 5 is not contacted"
        echo "   would send $here/sent/job.sh to $(where)/platform/generated/runs/$id/ and start it detached:"
        echo "   cd ~/$TARGET && setsid nohup bash platform/generated/runs/$id/job.sh > platform/generated/runs/$id/job.log 2>&1 < /dev/null &"
        echo "== the job (job.sh):"; sed 's/^/   /' "$here/sent/job.sh"
        return 0
    fi
    if is_local && ! local_jobs_allowed; then echo "deploy.sh: record needs the Pi 5; with a local host only --dry-run" >&2; return 2; fi
    reach || return 1
    job_go "$id" "$here" "$POLL_RECORD"
    status=$?
    echo "== the record ended with status $status; its log is in $here/job.log"
    echo "   next: tools/deploy.sh fetch"
    return $status
}

# ---- fetch -------------------------------------------------------------------------------------

cmd_fetch() {
    local dest="$ROOT/build/from_pi5" list quoted="" f
    [ $# = 0 ] || { usage_error "fetch takes no options"; return 2; }
    select_pi rpi5
    reach || return 1
    list=$(pi_sh "$TARGET" 'for f in config/engine_*.txt talk_session/session.txt; do [ -f "$f" ] && echo "$f"; done
last=$(ls -1dt platform/generated/runs/record-*/ 2>/dev/null | head -n 1)
if [ -n "$last" ]; then for f in "${last}job.log" "${last}status"; do [ -f "$f" ] && echo "$f"; done; fi') ||
        { echo "FAIL: the list of files on the Pi 5"; return 1; }
    if [ -z "$list" ]; then echo "nothing to fetch: no config/engine_*.txt, session.txt or record log on the Pi 5"; return 1; fi
    while IFS= read -r f; do quoted="$quoted $(printf %q "$f")"; done <<< "$list"
    mkdir -p "$dest" || return 1
    pi_sh "$TARGET" "tar -cf - $quoted" | tar -xf - -C "$dest" || { echo "FAIL: the copy from the Pi 5"; return 1; }
    echo "== from the Pi 5 into $dest:"
    printf '%s\n' "$list" | sed 's/^/   /'
    echo "   next: commit build/from_pi5/config/engine_<kind>.txt as visual_lab/talk/data/engine_<kind>_pi5.txt"
}

# ---- media -------------------------------------------------------------------------------------

sha256_of() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$1"; else shasum -a 256 "$1"; fi; }
mac_media_sum() {   # FILE -> "SIZE SHA256"
    local sum
    sum=$(sha256_of "$MAC_MEDIA/$1") || return 1
    echo "$(wc -c < "$MAC_MEDIA/$1" | tr -d ' ') ${sum%% *}"
}
pi_media_sum() {   # FILE -> "SIZE SHA256" or "missing"
    pi_sh "" "f=\"\$HOME/$PI_MEDIA/$1\"
if [ -f \"\$f\" ]; then echo \"\$((\$(wc -c < \"\$f\"))) \$(sha256sum \"\$f\" | cut -d ' ' -f 1)\"; else echo missing; fi"
}
# The Pi 3B+ takes a file from the Pi 5 over the cable: a file server on the cable's address
# for this one copy (stopped by its pid, and by itself after 15 minutes at the latest).
cable_copy() {   # FILE
    local pid status
    select_pi rpi5
    pid=$(pi_sh "" "setsid nohup timeout 900 python3 -m http.server $MEDIA_PORT --bind $CABLE_PI5 --directory \"\$HOME/$PI_MEDIA\" \
> /dev/null 2>&1 < /dev/null & echo \$!") || { select_pi rpi3b; return 1; }
    sleep 1
    select_pi rpi3b
    pi_sh "" "mkdir -p \"\$HOME/$PI_MEDIA\" && curl -fsS --max-time 900 -o \"\$HOME/$PI_MEDIA/$1.part\" http://$CABLE_PI5:$MEDIA_PORT/$1 \
&& mv \"\$HOME/$PI_MEDIA/$1.part\" \"\$HOME/$PI_MEDIA/$1\""
    status=$?
    select_pi rpi5; pi_sh "" "kill $pid 2>/dev/null"
    select_pi rpi3b
    return $status
}
media_one() {   # FILE "SIZE SHA256" [cable]
    local have
    have=$(pi_media_sum "$1") || { echo "FAIL: $1 on the $PI_NAME could not be read"; return 1; }
    if [ "$have" = "$2" ]; then echo "   $PI_NAME: $1 matches ($(echo "$2" | cut -c 1-24)...)"; return 0; fi
    echo "   $PI_NAME: $1 is $([ "$have" = missing ] && echo missing || echo "different ($have)")"
    if [ $DRY_RUN = 1 ]; then echo "   (a dry run: not copied)"; return 0; fi
    if [ "${3:-}" = cable ]; then
        echo "   copying it from the Pi 5 over the cable ($CABLE_PI5)"
        cable_copy "$1" || { echo "FAIL: the copy over the cable"; return 1; }
    else
        echo "   sending this Mac's copy"
        pi_sh "" "mkdir -p \"\$HOME/$PI_MEDIA\"" || return 1
        pi_rsync --partial "$MAC_MEDIA/$1" "$(pi_path "$PI_MEDIA")/$1" || { echo "FAIL: the copy"; return 1; }
    fi
    have=$(pi_media_sum "$1")
    if [ "$have" = "$2" ]; then echo "   $PI_NAME: $1 matches now"; return 0; fi
    echo "FAIL: $1 on the $PI_NAME still differs ($have)"; return 1
}
cmd_media() {
    local big small status=0
    while [ $# -gt 0 ]; do
        case $1 in --dry-run) DRY_RUN=1;; *) usage_error "unknown option for media: $1"; return 2;; esac
        shift
    done
    echo "== this Mac's videos in $MAC_MEDIA (size and sha256)"
    big=$(mac_media_sum capstone_1600x1200.mp4) || { echo "FAIL: no capstone_1600x1200.mp4 here"; return 1; }
    small=$(mac_media_sum capstone_1024x768.mp4) || { echo "FAIL: no capstone_1024x768.mp4 here"; return 1; }
    echo "   (each Pi reads its copies to compare: about half a minute)"
    select_pi rpi5; reach || return 1
    media_one capstone_1600x1200.mp4 "$big" || status=1
    # The Pi 3B+'s copy comes from the Pi 5's, which must be right first.
    media_one capstone_1024x768.mp4 "$small" || return 1
    select_pi rpi3b; reach || return 1
    media_one capstone_1024x768.mp4 "$small" cable || status=1
    return $status
}

# ---- the command line ----------------------------------------------------------------------------

usage_error() {
    echo "deploy.sh: $1" >&2
    sed -n 's/^#   \(tools\/deploy.sh.*\)/  \1/p' "$HERE/deploy.sh" >&2
    echo "  (tools/deploy.sh --help says more)" >&2
}
main() {
    set -uo pipefail
    local command=${1:-}
    [ $# -gt 0 ] && shift
    case $command in
        rpi5|rpi3b|both) cmd_deploy "$command" "$@";;
        status) [ $# = 0 ] || { usage_error "status takes no options"; return 2; }; cmd_status;;
        run) cmd_run "$@";;
        record) cmd_record "$@";;
        fetch) cmd_fetch "$@";;
        media) cmd_media "$@";;
        -h|--help|help) sed -n '2,/^$/s/^# \{0,1\}//p' "$HERE/deploy.sh";;
        '') usage_error "no command"; return 2;;
        *) usage_error "unknown command: $command"; return 2;;
    esac
}
# Sourced (tests/deploy_copy_test.sh): the functions only.
if [ "${BASH_SOURCE[0]}" = "$0" ]; then main "$@"; exit $?; fi
