# loop-d.rules.mk - lane loop-d's target: the talk comes back after a crash (spine.md 2.10, test T5).
#
#   make check_talk_restart [OUT=DIR]
#                     eight hidden runs of the talk (visual_lab/tree3d/tests/talk_restart_check.py): killed by
#                     its pid on bot_tt with the talk timer running, it comes back there with the timer counted
#                     on; --talk-fast comes back without the warm-up; a third quick return to one slide moves on
#                     to the next; --talk-fresh starts at the title; the presenter's quit removes the state
#                     file; a start after one that stopped inside its warm-up leaves the warm-up out; without
#                     LAB_TALK_STATE_DIR nothing is written. The logs and the loading card's picture stay in
#                     OUT/talk_restart (default build/captures).
# Read at the end of the Makefile, when every list is complete.
.PHONY: check_talk_restart
check_talk_restart: build/phase2_primary
	$(PYTHON) visual_lab/tree3d/tests/talk_restart_check.py --primary build/phase2_primary \
	    --out $(abspath $(or $(OUT),build/captures))/talk_restart
