# script.rules.mk - lane script's own targets (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_talk_script       tests/talk_script_test.c: the talk's script runner without a window,
#                                every step and its frames of input, the checks at start, the waits,
#                                expect. raylib.h is read for its key numbers; nothing of raylib is linked.
#   make check_talk_script_runs  the lane's runs of the real program, hidden and bounded, with the
#                                environment of CONTRACT.md 10.3, each in its own folder under OUT
#                                (default build/captures/talk_script): spine.md T2 with the PCB header
#                                (status 0); the same with one wrong expect (status 3, TALK SCRIPT FAIL);
#                                until held on a looping slide (status 3 after 60 s); the SOURCE CODE
#                                window opened by a scripted click (script_code_open.png); every step of
#                                CONTRACT.md 5.11 through the program (status 0, three pictures of the
#                                pointer, the wheel and a drag in the SOURCE CODE window). About 2 minutes,
#                                so not in make check. Never a window, never the user's config files.
TALK_SCRIPT_TEST = tests/talk_script_test.c visual_lab/talk/talk_controls.c visual_lab/talk/talk_deck.c \
    visual_lab/talk/talk_engine.c visual_lab/talk/talk_text.c
build/talk_script_test: $(TALK_SCRIPT_TEST) visual_lab/talk/talk_script.c $(wildcard visual_lab/talk/*.h)
	@mkdir -p build
	$(CC) -I. -I$(RAYLIB_DIR) $(PLATFORM_DEFINES) $(CFLAGS) $(TALK_SCRIPT_TEST) -lm -o $@
.PHONY: check_talk_script check_talk_script_runs
check_talk_script: build/talk_script_test
	./build/talk_script_test

# spine.md T2 as one run, with the PCB header and the cover (LANES.md, lane script)
TALK_SCRIPT_T2 = expect slide=title; key SPACE; frames 2; expect slide=sys_overview; wait 9; click @next; frames 2; \
    expect slide=sys_blocks; link up; slide rfid_board; frames 2; key T; frames 2; expect second=slide; \
    slide rfid_field; frames 2; expect second=slide; slide rfid_smith; frames 2; expect second=slide; key T; frames 2; \
    expect second=player; \
    slide ctrl_board; until held; expect play=held; click @code; frames 3; expect tool.code=1; expect covered=1; \
    key ESC; frames 2; expect tool.code=0; tool color open; frames 2; expect tool.color=1; tool color close; \
    key CTRL+Q; frames 2; key ENTER
TALK_SCRIPT_T2_WRONG = $(subst expect second=slide; slide rfid_field,expect second=player; slide rfid_field,$(TALK_SCRIPT_T2))
TALK_SCRIPT_UNTIL = slide sys_overview; until held; quit
TALK_SCRIPT_CODE = slide bot_tt; frames 3; click @code; frames 3; expect tool.code=1; expect covered=1; \
    shot script_code_open.png; key ESC; frames 2; expect tool.code=0; quit
# every step through the program; its expects hold with today's stub windows and with the real ones
TALK_SCRIPT_EVERY = expect slide=title; expect play=run; next; frames 1; expect slide=sys_overview; prev; frames 1; \
    expect slide=title; section 4; frames 1; expect slide=ctrl_scan; section 0; frames 1; expect slide=title; \
    slide bot_tt; frames 1; expect slide=bot_tt; expect slide_n=20; pause; frames 1; expect play=paused; \
    resume; frames 1; expect play=run; seek 2.5; frames 1; expect play=paused; until held; expect play=held; \
    restart; frames 2; expect play=run; until ready; expect play!=warming; slide title; frames 2; \
    key RIGHT; frames 2; expect slide=sys_overview; key LEFT; frames 2; expect slide=title; \
    key PAGEDOWN; frames 2; expect slide=sys_overview; key PAGEUP; frames 2; expect slide=title; \
    key SPACE; frames 2; expect slide=sys_overview; key END; frames 2; expect slide=finale; \
    key HOME; frames 2; expect slide=title; key TAB; frames 2; expect slide=sys_overview; \
    key SHIFT+TAB; frames 2; expect slide=title; key 5; frames 2; expect slide=vga_adapter; \
    key 2; frames 2; expect slide=rfid_board; key 0; frames 2; expect slide=title; \
    key P; frames 2; expect play=paused; key P; frames 2; expect play=run; key R; frames 2; expect play=run; \
    key H; frames 2; key H; frames 2; key C; frames 3; expect tool.code=1; expect covered=1; \
    key C; frames 3; expect tool.code=0; expect covered=0; key G; frames 2; tool game close; frames 2; \
    expect tool.game=0; key B; frames 2; tool pcb close; frames 2; expect tool.pcb=0; \
    click @next; frames 2; expect slide=sys_overview; click @back; frames 2; expect slide=title; \
    click @tick:bot_tt; frames 2; expect slide=bot_tt; click @tick:finale; frames 2; expect slide=finale; \
    click @tick:title; frames 2; expect slide=title; click @pause; frames 2; expect play=paused; \
    click @pause; frames 2; expect play=run; click @auto; frames 2; expect auto=0; \
    SHIFT+click @auto; frames 2; expect auto=1; click @auto; frames 2; expect auto=0; \
    click @timer; frames 2; wait 1.2; expect timer>=1; SHIFT+click @timer; frames 2; expect timer=0; \
    link up; slide rfid_board; frames 2; expect available=1; click @slide; frames 2; expect second=slide; \
    click @player; frames 2; expect second=player; takeover on; frames 1; expect second=slide; \
    takeover off; frames 1; expect second=player; link down; frames 2; expect available=1; \
    click @color; frames 3; expect tool.color=1; key ESC; frames 2; expect tool.color=0; \
    tool color open; frames 2; expect tool.color=1; tool color close; frames 2; expect tool.color=0; \
    tool code open; frames 2; expect tool.code=1; expect covered=1; tool code close; frames 2; \
    expect tool.code=0; expect covered=0; tool pcb open; frames 2; tool pcb close; frames 2; expect tool.pcb=0; \
    tool game open; frames 2; tool game close; frames 2; expect tool.game=0; slide tree_real; frames 2; \
    click @detail; frames 3; expect tool.detail=1; key ESC; frames 2; expect tool.detail=0; \
    tool detail open; frames 2; expect tool.detail=1; tool detail close; frames 2; expect tool.detail=0; \
    timer start; wait 1.1; expect timer>=1; timer stop; frames 1; log; timer reset; frames 1; expect timer=0; \
    auto on; frames 1; expect auto=1; auto off; frames 1; expect auto=0; slide bot_tt; frames 2; \
    click @code; frames 3; expect tool.code=1; move 300 410; frames 3; shot every_code_hover.png; \
    wheel -10 1000 600; frames 3; shot every_code_wheel.png; drag 1565 245 1565 645 0.5; frames 3; \
    shot every_code_drag.png; rclick 1000 600; frames 2; key ESC; frames 2; expect tool.code=0; log; \
    key CTRL+Q; frames 2; key ESC; frames 2; key ENTER; frames 2; expect slide=bot_tt; \
    key CTRL+Q; frames 2; key ENTER
TALK_SCRIPT_OUT = $(abspath $(or $(OUT),build/captures/talk_script))

# $(call talk_script_run,NAME,STATUS,SECONDS,SCRIPT,LOG TEXT): one hidden run in OUT/NAME; it passes
# with that status and that text in its log.
define talk_script_run
	@d="$(TALK_SCRIPT_OUT)/$(1)"; rm -rf "$$d"; mkdir -p "$$d/cfg" "$$d/state" "$$d/shots" "$$d/live"; \
	began=$$(date +%s); \
	LAB_HIDDEN_WINDOW=1 LAB_DISPLAY_CONFIG_DIR="$$d/cfg" LAB_STATS_FILE=off LAB_BOARD_PORT=none \
	LAB_TALK_STATE_DIR="$$d/state" LAB_TALK_CAPTURE="$$d/shots" LAB_TREE_CONF="$$d/cfg/tree.conf" \
	LAB_LIVE_DIR="$$d/live" LAB_FONT_BODY=visual_lab/assets/fonts/LiberationSans-Regular.ttf \
	LAB_TALK_SCRIPT='$(4)' ./build/phase2_primary --talk --single --talk-fresh --seconds $(3) > "$$d/run.log" 2>&1; \
	rc=$$?; took=$$(( $$(date +%s) - began )); \
	if [ $$rc -eq $(2) ] && grep -q '$(5)' "$$d/run.log"; then echo "PASS $(1): status $$rc in $$took s ($$d/run.log)"; \
	else echo "FAIL $(1): status $$rc, wanted $(2) and \"$(5)\" in $$d/run.log"; tail -5 "$$d/run.log"; exit 1; fi
endef

check_talk_script_runs: build/phase2_primary
	@uptime
	$(call talk_script_run,t2,0,120,$(TALK_SCRIPT_T2),Talk: quit by the presenter)
	$(call talk_script_run,t2_wrong_expect,3,120,$(TALK_SCRIPT_T2_WRONG),TALK SCRIPT FAIL: expect second=player)
	$(call talk_script_run,until_looping,3,120,$(TALK_SCRIPT_UNTIL),TALK SCRIPT FAIL: until held not met within 60 s)
	$(call talk_script_run,code_open,0,60,$(TALK_SCRIPT_CODE),saved .*script_code_open.png)
	$(call talk_script_run,every_step,0,120,$(TALK_SCRIPT_EVERY),Talk: quit by the presenter)
	@echo "check_talk_script_runs: 5 runs passed; pictures in $(TALK_SCRIPT_OUT)/code_open/shots and $(TALK_SCRIPT_OUT)/every_step/shots"
