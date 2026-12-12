#!/bin/sh
# old_pictures.sh - did the old show and the old play mode keep their exact pictures?
#
#   tools/old_pictures.sh REF_SHOTS REF_QUALITY OUT        (make check_old_pictures)
#
# The talk is built inside the same program as the old show (--show, the default) and the
# old play mode (--play), and those must not change by a pixel. This makes the eight
# pictures the reference was made from, with this build, and compares each one byte for
# byte with the reference: the recorded show at T = 8 40 90 104 117 127 190 seconds
# against REF_SHOTS/run1/ref_T.png, and the play screen at rest against
# REF_SHOTS/play1/idle.png. The reference is phase2b_lanes/talk-ref, built at the base of
# the build, and its pictures phase2b_lanes/talk-ref-shots; only the coordinator remakes them.
#
# Every run is hidden and bounded, writes nothing into the project (its settings files go to
# OUT/cfg), and uses what the reference used: the reference's own config/quality.conf
# (REF_QUALITY: a knob added later cannot change these pictures), the Mac's Arial (no
# LAB_FONT_BODY), no tree.conf and no baked RFID field. One line a picture; status 1 when one
# differs or is missing (CONTRACT.md 10.5).
set -u
if [ $# -ne 3 ]; then echo "usage: tools/old_pictures.sh REF_SHOTS REF_QUALITY OUT" >&2; exit 2; fi
# The three paths as given (relative to where this was started), then the project folder.
folder() { (cd "$1" 2>/dev/null && pwd); }
REF_SHOTS=$(folder "$1") || { echo "no reference pictures at $1" >&2; exit 2; }
REF_QUALITY=$(folder "$(dirname "$2")")/$(basename "$2")
mkdir -p "$3/cfg" "$3/play" || exit 2
OUT=$(folder "$3")
cd "$(dirname "$0")/.." || exit 2
if [ ! -f "$REF_QUALITY" ]; then echo "no reference quality.conf at $2" >&2; exit 2; fi
if [ ! -x build/phase2_primary ]; then echo "build/phase2_primary is not built" >&2; exit 2; fi

status=0
compare() { # name new reference
    if [ ! -f "$2" ]; then echo "MISSING  $1  (no picture was saved; the logs are in $OUT)"; status=1
    elif [ ! -f "$3" ]; then echo "MISSING  $1  (no reference picture $3)"; status=1
    elif cmp -s "$2" "$3"; then echo "same     $1"
    else echo "DIFFERS  $1  ($2 against $3)"; status=1; fi
}
run() { # the reference's environment, then the program's arguments
    env -u LAB_FONT_BODY LAB_HIDDEN_WINDOW=1 LAB_DISPLAY_CONFIG_DIR="$OUT/cfg" LAB_STATS_FILE=off LAB_BOARD_PORT=none \
        LAB_TREE_CONF="$OUT/cfg/tree.conf" LAB_QUALITY_FILE="$REF_QUALITY" LAB_RF_BAKE=/nonexistent "$@"
}

for T in 8 40 90 104 117 127 190; do
    rm -f "$OUT/new_$T.png"
    run ./build/phase2_primary --recorded --single --at "$T" --capture "$OUT/new_$T.png" >"$OUT/log_$T.txt" 2>&1
    compare "T=$T" "$OUT/new_$T.png" "$REF_SHOTS/run1/ref_$T.png"
done
rm -f "$OUT/play/idle.png"
run LAB_PLAY_CAPTURE="$OUT/play" LAB_PLAY_SCRIPT='0.5 shot idle; 1 quit' ./build/phase2_primary --play --single >"$OUT/log_play.txt" 2>&1
compare "play" "$OUT/play/idle.png" "$REF_SHOTS/play1/idle.png"
[ $status = 0 ] && echo "old pictures: all eight byte-identical" || echo "old pictures: NOT the same (pictures and logs in $OUT)"
exit $status
