# plat-run.rules.mk - lane plat-run's targets: the test runner, scripted runs as files, previews of
# slides and companions (platform.md 2.3.1 to 2.3.5, 2.9). Every run goes through tools/talk_run.py:
# hidden, bounded, every file it writes in its own folder under OUT (default build/captures), the
# environment of CONTRACT.md 10.3, never a window, a user's settings file, a user's port or a beacon.
#
#   make talk_script FILE=tests/talk/x.talk | SCRIPT='step; step'   one run of the talk under the
#        script, in OUT/script; optional PAIR=1 (the second display too), BOARD=x.board (the
#        chessboard stand-in), SIM='turn 3' (the dial's stand-in), SECONDS=N, ENV='NAME=VALUE ...'
#        (NAME= removes one the runner sets), ARGS='--talk-session DIR' (more talk arguments)
#   make talk_pair FILE=...                  the same with PAIR=1
#   make check_talk_run                      every tests/talk/*.talk, each in OUT/check/<name>; a table
#   make talk_shot SLIDE=id AT=seconds       one picture: OUT/id/id_t0003.60.png
#   make talk_preview SLIDE=id TIMES="0 3.6 held" [PAIR=1]       a series from one start of the
#        program and OUT/id/id_sheet.png ("held": the slide's held frame)
#   make talk_preview COMPANION=name TIMES="0 2.5 held" [SLIDE=id] [HELD=1]    a second-display
#        companion from the Pi 3B+ build (OpenGL 2.1): OUT/name/..., name_sheet.png
#   make talk_tour [PAIR=1]                  every slide at its middle and held, every page companion,
#        and with PAIR=1 the second display's own pictures: OUT/tour (tour.txt lists them)
#   make check_clean_config                  neither project's config/ has vga.conf, curves.conf,
#        curves_peer.conf or tree.conf (this Mac's make check)
#   make check_talk_runner                   tests/talk_run_test.py: the runner's parts, no program run
TALK_RUN_OUT = $(abspath $(or $(OUT),build/captures))
TALK_RUN_P3 = ../demo_phase2_RPI3B
TALK_RUN_ENV = $(foreach setting,$(ENV),-e $(setting))
TALK_RUN_ARGS = $(if $(ARGS),-- --talk --talk-fresh $(ARGS))
# What a run needs besides this project's programs: the Pi 3B+ build for a pair, the stand-in for a board.
TALK_RUN_PAIR_FILES = $(if $(FILE),$(shell grep -l '^\#! *pair' $(FILE) 2>/dev/null))
TALK_RUN_BOARD_FILES = $(if $(FILE),$(shell grep -l '^\#! *board' $(FILE) 2>/dev/null))
TALK_RUN_BUILD_P3 = $(MAKE) -C $(TALK_RUN_P3) --no-print-directory all
TALK_RUN_BUILD_BOARD = $(MAKE) -C ../control_board_fw --no-print-directory pty-board
TALK_USER_SETTINGS = vga.conf curves.conf curves_peer.conf tree.conf
# The tools' arguments from the make variables: one run; one picture; a companion (and the slide it
# is taken over on) or a slide's series.
TALK_SCRIPT_WHAT = $(if $(FILE),--file $(FILE)) $(if $(SCRIPT),--script '$(SCRIPT)') $(if $(PAIR),--pair) \
    $(if $(BOARD),--board $(BOARD)) $(if $(SIM),--sim '$(SIM)') $(if $(SECONDS),--seconds $(SECONDS)) $(TALK_RUN_ENV) $(TALK_RUN_ARGS)
TALK_SHOT_WHAT = --slide $(SLIDE) --times '$(AT)' --no-sheet $(if $(PAIR),--pair) $(TALK_RUN_ENV) $(TALK_RUN_ARGS)
TALK_PREVIEW_WHAT = $(if $(COMPANION),--companion $(COMPANION) $(if $(SLIDE),--slide $(SLIDE)) $(if $(HELD),--held),--slide $(SLIDE) $(if $(PAIR),--pair) $(TALK_RUN_ENV) $(TALK_RUN_ARGS))
TALK_RUN_ANY_PAIR = $(shell grep -l '^\#! *pair' tests/talk/*.talk 2>/dev/null)
TALK_RUN_ANY_BOARD = $(shell grep -l '^\#! *board' tests/talk/*.talk 2>/dev/null)

.PHONY: talk_script talk_pair check_talk_run talk_shot talk_preview talk_tour check_clean_config check_talk_runner
talk_script: all
	@if [ -z "$(FILE)$(SCRIPT)" ]; then echo "talk_script: give FILE=tests/talk/x.talk or SCRIPT='step; step'"; exit 2; fi
	$(if $(PAIR)$(TALK_RUN_PAIR_FILES),$(TALK_RUN_BUILD_P3))
	$(if $(BOARD)$(TALK_RUN_BOARD_FILES),$(TALK_RUN_BUILD_BOARD))
	$(PYTHON) tools/talk_run.py --out $(TALK_RUN_OUT)/script $(strip $(TALK_SCRIPT_WHAT))
talk_pair:
	@$(MAKE) --no-print-directory talk_script PAIR=1
check_talk_run: all
	$(if $(PAIR)$(TALK_RUN_ANY_PAIR),$(TALK_RUN_BUILD_P3))
	$(if $(TALK_RUN_ANY_BOARD),$(TALK_RUN_BUILD_BOARD))
	$(PYTHON) tools/talk_run.py --all tests/talk --out $(TALK_RUN_OUT)/check $(if $(PAIR),--pair) $(TALK_RUN_ENV)
talk_shot: all
	@if [ -z "$(SLIDE)" ] || [ -z "$(AT)" ]; then echo "talk_shot: give SLIDE=id AT=seconds"; exit 2; fi
	$(PYTHON) tools/talk_preview.py --out $(TALK_RUN_OUT) $(strip $(TALK_SHOT_WHAT))
talk_preview: all build/talk_sheet
	@if [ -z "$(SLIDE)$(COMPANION)" ]; then echo "talk_preview: give SLIDE=id or COMPANION=name, and TIMES=\"0 3.6 held\""; exit 2; fi
	$(if $(COMPANION),$(TALK_RUN_BUILD_P3) build/companion_preview,$(if $(PAIR),$(TALK_RUN_BUILD_P3)))
	$(PYTHON) tools/talk_preview.py --out $(TALK_RUN_OUT) --times '$(or $(TIMES),0 held)' $(strip $(TALK_PREVIEW_WHAT))
talk_tour: all build/talk_sheet
	$(TALK_RUN_BUILD_P3) build/companion_preview
	$(PYTHON) tools/talk_preview.py --out $(TALK_RUN_OUT)/tour --tour $(if $(PAIR),--pair) $(TALK_RUN_ENV) $(TALK_RUN_ARGS)
check_clean_config:
	@found=""; for name in $(TALK_USER_SETTINGS); do for folder in config $(TALK_RUN_P3)/config; do \
	    if [ -e "$$folder/$$name" ]; then found="$$found $$folder/$$name"; fi; done; done; \
	if [ -n "$$found" ]; then \
	    echo "check_clean_config: FAIL: the user's kind of settings file in this copy:$$found"; \
	    echo "  A run without LAB_DISPLAY_CONFIG_DIR / LAB_TREE_CONF wrote it (tools/talk_run.py sets both). Remove it."; exit 1; \
	else echo "check_clean_config: no $(TALK_USER_SETTINGS) in config/ of either project"; fi
check_talk_runner:
	$(PYTHON) tests/talk_run_test.py
