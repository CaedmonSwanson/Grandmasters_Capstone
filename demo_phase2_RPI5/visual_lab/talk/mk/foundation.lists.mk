# foundation.lists.mk - what the talk's foundation adds to the build's lists (CONTRACT.md 4.3).
#
# Read by the Makefile before any rule (only "+=" here). The talk's own modules and the stubs
# the later lanes fill in are compiled into the primary; the kit, the texts and the companion
# registry also into the secondary, whose headers, run files and the list tool the Pi 3B+
# project gets through tools/sync_rpi3b.py. A file listed here is not listed again by the lane
# that makes it real; pages and companions are found by the Makefile's wildcard.
RENDER_SOURCES += visual_lab/talk/talk_deck.c visual_lab/talk/talk_engine.c visual_lab/talk/talk_controls.c \
    visual_lab/talk/talk_text.c visual_lab/talk/talk_script.c visual_lab/talk/talk_kit.c visual_lab/talk/talk_pages.c \
    visual_lab/talk/talk_gui.c visual_lab/talk/talk_game.c visual_lab/talk/bot_cuts.c \
    visual_lab/tree3d/pcb_view.c visual_lab/tree3d/pcb_view_boards.c visual_lab/play/game_window.c
SECONDARY_RENDER += visual_lab/talk/talk_kit.c visual_lab/talk/talk_text.c visual_lab/talk/companion.c
RPI3B_SHARED += visual_lab/talk/talk_kit.h visual_lab/talk/talk_text.h visual_lab/talk/talk_companions.h \
    visual_lab/talk/companion.h visual_lab/talk/mk/*.p3.mk tools/talk_registry.py config/talk.conf config/talk_text.conf
CHECKS += check_talk
LINUX_CHECK_TARGETS += build/talk_test
