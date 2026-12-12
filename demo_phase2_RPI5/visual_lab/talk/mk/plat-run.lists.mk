# plat-run.lists.mk - what lane plat-run adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). make check gains the runner's own test,
# tests/talk_run_test.py (how tools/talk_run.py and tools/talk_preview.py read their files, the
# environment a run gets and the rules that keep a run away from the user's things; no program is
# started, no window), and on this Mac check_clean_config: neither project's config/ folder holds a
# settings file of the user's kind (vga.conf, curves.conf, curves_peer.conf, tree.conf), which only
# a run without the runner's settings could have written. The scripted runs themselves
# (make check_talk_run) start the whole program each, so they are not in make check.
CHECKS += check_talk_runner
CHECKS_MAC += check_clean_config
