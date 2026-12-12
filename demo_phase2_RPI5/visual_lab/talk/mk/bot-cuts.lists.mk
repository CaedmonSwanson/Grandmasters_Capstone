# bot-cuts.lists.mk - what the bot cuts add to the build's lists (CONTRACT.md 4.3; lanes bot-cuts-a, -b).
#
# Read before any rule (only "+=" here). bot_cuts.c itself is in the foundation's lists and the pages
# are found by the pages wildcard; this fragment registers the cuts' test (no window) in make check, and
# in the Linux check, as the Pi 5 runs it on its own stored search.
CHECKS += check_bot_cuts
LINUX_CHECK_TARGETS += build/bot_cuts_test
