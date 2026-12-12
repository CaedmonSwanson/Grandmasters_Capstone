# ECE453 phase 2 / Raspberry Pi 5 master display (primary 1600x1200).
# Builds on the Pi (Linux, X11) and on the development Mac. Every source is
# listed explicitly, but for the talk's pages and second-display companions: one
# file each in visual_lab/talk/pages and visual_lab/talk/companions, found by
# wildcard and listed for the programs by tools/talk_registry.py. The talk's lanes
# name their other files in their own fragments, visual_lab/talk/mk/<lane>.lists.mk
# (read before any rule) and <lane>.rules.mk (read last); no lane edits this file.
#
#   make            build build/phase2_primary and build/live_game_worker; on
#                   Linux also build/phase2_primary_drm (direct to display, no X)
#   make run        build and run in a window (development)
#   make check      every check of $(CHECKS) (headless: the link, the control board link,
#                   the sensor history, the CODE window's parser, play mode, the talk...);
#                   on the Mac also $(CHECKS_MAC) (hidden windows)
#   make colour_check   (Pi) prove the direct-to-display colour encoding on the GPU
#   make clean
CC ?= cc
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra
UNAME := $(shell uname -s)
PYTHON ?= python3

ifeq ($(UNAME),Darwin)
# Development: reuse the laptop project's raylib (OpenGL 3.3) when present.
RAYLIB_DIR ?= $(if $(wildcard ../chess_engine/vendor/raylib/src/libraylib.a),../chess_engine/vendor/raylib/src,vendor/raylib/src)
RAYLIB_GRAPHICS ?= GRAPHICS_API_OPENGL_33
PLATFORM_DEFINES =
LDLIBS = -framework Cocoa -framework IOKit -framework OpenGL -framework CoreVideo
WORKER_LIBS = -lm
else
RAYLIB_DIR ?= vendor/raylib/src
# The Pi 5's Mesa driver offers OpenGL 3.1. The presentation's shaders are
# GLSL 3.30, so raylib is built for 3.3 and platform/launcher.py starts the
# program with MESA_GL_VERSION_OVERRIDE=3.3 (see README.txt, "OpenGL").
RAYLIB_GRAPHICS ?= GRAPHICS_API_OPENGL_33
PLATFORM_DEFINES = -D_GNU_SOURCE
LDLIBS = -lGL -lm -lpthread -ldl -lrt -lX11
# A stock Raspberry Pi OS desktop image has Xlib and OpenGL headers but not the
# Xrandr/Xinerama/XInput2/Xcursor ones raylib's window layer needs, and a Pi on
# the bench has no network to install them. The bundled Debian headers
# (vendor/linux_headers) are searched AFTER the system's own, so they only fill
# gaps; the libraries themselves are already on the image.
ifneq ($(wildcard vendor/linux_headers/include/X11/extensions/Xrandr.h),)
BUNDLED_HEADERS := $(abspath vendor/linux_headers/include)
CPPFLAGS += -idirafter $(BUNDLED_HEADERS)
export RAYLIB_EXTRA_CFLAGS = -idirafter $(BUNDLED_HEADERS)
endif
WORKER_LIBS = -lm -lpthread
endif
RAYLIB = $(RAYLIB_DIR)/libraylib.a
CPPFLAGS += -I$(RAYLIB_DIR) -I. $(PLATFORM_DEFINES)
# Renderer sources read input through visual_lab/link/lab_input.c (see lab_input_redirect.h)
# and place drawing on targets through visual_lab/display.c (see display_redirect.h).
REDIRECT = -include visual_lab/link/lab_input_redirect.h -include visual_lab/display_redirect.h

.DEFAULT_GOAL := all
.PHONY: all run check check_link check_board clean distclean deps
all: build/phase2_primary build/live_game_worker

# ---- primary display program -------------------------------------------------
RENDER_SOURCES = \
    visual_lab/tree3d/main.c \
    visual_lab/tree3d/acquisition_model.c \
    visual_lab/tree3d/camera_control.c \
    visual_lab/tree3d/chess_models.c \
    visual_lab/tree3d/circuit_model.c \
    visual_lab/tree3d/crt_model.c \
    visual_lab/tree3d/curves_ui.c \
    visual_lab/tree3d/full_board.c \
    visual_lab/tree3d/live_view.c \
    visual_lab/tree3d/postfx.c \
    visual_lab/tree3d/profile.c \
    visual_lab/tree3d/rfid.c \
    visual_lab/tree3d/rfid_bake.c \
    visual_lab/tree3d/rfid_diagnostics.c \
    visual_lab/tree3d/rfid_model.c \
    visual_lab/tree3d/rfid_physics.c \
    visual_lab/tree3d/rfid_slice.c \
    visual_lab/tree3d/search_context.c \
    visual_lab/tree3d/show.c \
    visual_lab/tree3d/static_geometry.c \
    visual_lab/tree3d/system_scene.c \
    visual_lab/tree3d/sensor_live.c \
    visual_lab/tree3d/tree_ui.c \
    visual_lab/tree3d/code_view.c \
    visual_lab/tree3d/eval_view.c \
    piece_tables.c \
    visual_lab/tree3d/inspect_position.c \
    chess.c \
    search.c \
    bot_fight/rules.c \
    visual_lab/tree3d/vga_signal.c \
    visual_lab/live/live_io.c \
    visual_lab/video.c \
    visual_lab/pcb/data.c \
    visual_lab/pcb/render.c \
    visual_lab/schematic/schematic.c \
    visual_lab/play/play_game.c \
    visual_lab/play/play_rules.c \
    visual_lab/play/play_position.c \
    visual_lab/play/chessboard.c \
    visual_lab/play/piece_tags.c \
    visual_lab/play/play_screen.c
# Not redirected: these talk to the real window system and sockets.
PLATFORM_SOURCES = \
    visual_lab/display.c \
    visual_lab/quality.c \
    visual_lab/link/lab_input.c \
    visual_lab/link/lab_paths.c \
    visual_lab/link/link_net.c \
    visual_lab/link/link_proto.c \
    visual_lab/link/link_timeline.c \
    visual_lab/link/link_vga.c \
    visual_lab/output_map.c \
    visual_lab/output_control.c \
    visual_lab/test_patterns.c
# The control board's serial link (board3d lane): the primary only, not redirected.
BOARD_SOURCES = visual_lab/board_io/board_link.c
# make TREE_DETAIL_STUB=1: a development stand-in for the renderer's side of
# visual_lab/tree3d/tree_detail.h (tree_detail_stub.c: four sliders, a made-up
# read-out), for the TREE DETAIL panel before the real one is in tree_geometry.inc.
# Never in a default build; changing the switch relinks (the mark file).
ifeq ($(TREE_DETAIL_STUB),1)
RENDER_SOURCES += visual_lab/tree3d/tree_detail_stub.c
DETAIL_STUB_MARK = build/obj/tree_detail_stub.on
else
DETAIL_STUB_MARK = build/obj/tree_detail_stub.off
endif
$(DETAIL_STUB_MARK):
	@mkdir -p $(@D); rm -f build/obj/tree_detail_stub.on build/obj/tree_detail_stub.off; touch $@
RENDER_OBJECTS = $(patsubst %.c,build/obj/%.o,$(sort $(RENDER_SOURCES)))
PLATFORM_OBJECTS = $(patsubst %.c,build/obj/%.o,$(PLATFORM_SOURCES))
BOARD_OBJECTS = $(patsubst %.c,build/obj/%.o,$(BOARD_SOURCES))
HEADERS = $(wildcard visual_lab/*.h visual_lab/tree3d/*.h visual_lab/tree3d/*.inc visual_lab/live/*.h \
            visual_lab/pcb/*.h visual_lab/schematic/*.h visual_lab/link/*.h visual_lab/board_io/*.h \
            visual_lab/play/*.h visual_lab/play/*.inc)
# The engine's headers (read only): the primary links chess.c, search.c and rules.c for the inspector,
# the secondary piece_tables.c for the evaluation view; a change to them rebuilds every object that
# could carry their layouts.
ENGINE_HEADERS = chess.h search.h piece_tables.h bot_fight/rules.h tree_view/trace.h

# ---- lists the final software's lanes extend (above every rule) -------------------
# They stand here, above every rule, so that the lane fragments included below can add to
# them with "+=" before any rule reads them.
SECONDARY_RENDER = \
    visual_lab/tree3d/secondary_main.c \
    visual_lab/tree3d/eval_view.c \
    piece_tables.c \
    visual_lab/tree3d/secondary_board.c \
    visual_lab/tree3d/secondary_inspect.c \
    visual_lab/tree3d/secondary_rfid.c \
    visual_lab/tree3d/secondary_system.c \
    visual_lab/tree3d/secondary_sensor.c \
    visual_lab/tree3d/sensor_history.c \
    visual_lab/tree3d/secondary_pcb.c \
    visual_lab/tree3d/vga_signal.c \
    visual_lab/tree3d/acquisition_model.c \
    visual_lab/tree3d/circuit_model.c \
    visual_lab/tree3d/rfid_physics.c \
    visual_lab/tree3d/rfid_slice.c \
    visual_lab/tree3d/rfid_model.c \
    visual_lab/tree3d/rfid_diagnostics.c \
    visual_lab/tree3d/profile.c \
    visual_lab/tree3d/show.c \
    visual_lab/video.c \
    visual_lab/pcb/data.c \
    visual_lab/pcb/render.c \
    visual_lab/schematic/schematic.c \
    visual_lab/play/play_screen.c \
    pieces.c
WORKER_PLAIN = chess.c tree_view/trace.c bot_fight/rules.c bot_fight/uci.c visual_lab/live/worker.c visual_lab/live/live_io.c \
    visual_lab/link/lab_paths.c visual_lab/play/play_position.c
WORKER_HEADERS = chess.h search.h bot_registry.h bot_worker.h tree_view/trace.h bot_fight/rules.h bot_fight/uci.h \
    visual_lab/live/live_data.h visual_lab/link/lab_paths.h visual_lab/play/play_position.h
PLAY_TEST_SOURCES = tests/play_test.c visual_lab/play/play_game.c visual_lab/play/play_rules.c visual_lab/play/play_position.c visual_lab/play/chessboard.c \
    visual_lab/play/piece_tags.c visual_lab/board_io/board_link.c chess.c bot_fight/rules.c
# What "make check" runs: everywhere, and on the Mac only (hidden windows).
CHECKS = check_link check_board check_sensor_history check_code_view check_play
CHECKS_MAC = check_secondary_render
# Files the Pi 3B+ project needs besides the secondary's sources (headers, assets, tests):
# tools/sync_rpi3b.py copies $(SECONDARY_RENDER) and these.
RPI3B_SHARED =
# What the Linux check compiles besides the two programs (tools/linux_check).
LINUX_CHECK_TARGETS = build/link_test build/play_test build/board_link_test
ifeq ($(UNAME),Darwin)
MAC_VIDEO = build/obj/visual_lab/video_avf.o
endif
# A test that links raylib names these as prerequisites and links $(RAYLIB) $(LDLIBS).
RAYLIB_TEST_DEPS = $(RAYLIB) $(MAC_VIDEO)

# ---- the final software (talk mode, visual_lab/talk) ----------------------------------
# A page is one file in visual_lab/talk/pages; a second-display companion is one file in
# visual_lab/talk/companions. The build finds them and lists them for the programs
# (tools/talk_registry.py), so adding one edits no shared line. Everything else a lane adds
# is in its own two fragments in visual_lab/talk/mk: <lane>.lists.mk (what it adds to the
# lists above; read here, before any rule) and <lane>.rules.mk (its targets; read at the end
# of this file, when every list is complete).
TALK_PAGES := $(sort $(wildcard visual_lab/talk/pages/*.c))
TALK_COMPANIONS := $(sort $(wildcard visual_lab/talk/companions/*.c))
TALK_PAGE_LIST = build/gen/talk_page_list.c
TALK_COMPANION_LIST = build/gen/talk_companion_list.c
HEADERS += $(wildcard visual_lab/talk/*.h visual_lab/talk/*/*.h visual_lab/rf/*.h)
include $(sort $(wildcard visual_lab/talk/mk/*.lists.mk))
RENDER_SOURCES += $(TALK_PAGES) $(TALK_PAGE_LIST)
SECONDARY_RENDER += $(TALK_COMPANIONS) $(TALK_COMPANION_LIST)
# The lists are written again only when their content changes, so a build that changes no
# page compiles nothing (FORCE: a removed file must also drop out of the list).
.PHONY: FORCE
FORCE:
$(TALK_PAGE_LIST): FORCE
	@mkdir -p $(@D)
	@$(PYTHON) tools/talk_registry.py TalkPage talk_page visual_lab/talk/talk_page.h $@ $(filter visual_lab/talk/%.c,$(RENDER_SOURCES))
$(TALK_COMPANION_LIST): FORCE
	@mkdir -p $(@D)
	@$(PYTHON) tools/talk_registry.py Companion talk_companion visual_lab/talk/companion.h $@ $(filter visual_lab/talk/companions/%.c,$(SECONDARY_RENDER))
# A list variable for tools (tools/sync_rpi3b.py): make -s print-SECONDARY_RENDER
print-%:
	@echo $($*)

$(RENDER_OBJECTS): build/obj/%.o: %.c $(HEADERS) $(ENGINE_HEADERS) $(RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(REDIRECT) -c $< -o $@
$(PLATFORM_OBJECTS) $(BOARD_OBJECTS): build/obj/%.o: %.c $(HEADERS) $(RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
# The play mode's board diagram (visual_lab/play) draws pieces.c's art, shared with the secondary.
PRIMARY_EXTRA = build/obj/pieces.o
build/phase2_primary: $(RENDER_OBJECTS) $(PLATFORM_OBJECTS) $(BOARD_OBJECTS) $(PRIMARY_EXTRA) $(RAYLIB) $(DETAIL_STUB_MARK)
	$(CC) $(CFLAGS) $(RENDER_OBJECTS) $(PLATFORM_OBJECTS) $(BOARD_OBJECTS) $(PRIMARY_EXTRA) $(RAYLIB) $(LDLIBS) -o $@

# ---- secondary display program (development convenience on this machine) ----
# The Pi 3B+ builds exactly these sources (SECONDARY_RENDER, in the block above) from its own
# stripped project folder: tools/sync_rpi3b.py writes them into its sources.mk.
SECONDARY_OBJECTS = $(patsubst %.c,build/obj/%.o,$(sort $(SECONDARY_RENDER)))
# Objects only the secondary has (the others are compiled by the primary's rule above).
$(filter-out $(RENDER_OBJECTS),$(SECONDARY_OBJECTS)): build/obj/%.o: %.c $(HEADERS) $(ENGINE_HEADERS) pieces.h $(RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(REDIRECT) -c $< -o $@
build/phase2_secondary: $(SECONDARY_OBJECTS) $(PLATFORM_OBJECTS) $(RAYLIB)
	$(CC) $(CFLAGS) $(SECONDARY_OBJECTS) $(PLATFORM_OBJECTS) $(RAYLIB) $(LDLIBS) -o $@
.PHONY: secondary colour_check
secondary: build/phase2_secondary build/link_replay

# ---- this Mac: the show's video through AVFoundation (visual_lab/video_avf.m) ------
# A Mac has no ffmpeg: video.c decodes with the Mac's own AVFoundation (VideoToolbox)
# there, in the program itself. Linked into every program that has video.c.
ifeq ($(UNAME),Darwin)
LDLIBS += $(MAC_VIDEO) -framework AVFoundation -framework CoreMedia -framework Foundation
build/phase2_primary build/phase2_secondary build/show_schedule_test build/visual_live_tree_check build/live_load_bench build/visual_inspect_pick_check: $(MAC_VIDEO)
$(MAC_VIDEO): visual_lab/video_avf.m visual_lab/video_avf.h
	@mkdir -p $(@D)
	$(CC) -fobjc-arc $(filter-out -std=%,$(CFLAGS)) -c $< -o $@
endif

# ---- direct to display (DRM/KMS, no X): Linux only ------------------------------
# The same objects, linked against a second raylib built for raylib's DRM
# platform (tools/setup_raylib.py --drm: a fresh copy of $(RAYLIB_DIR), which
# carries the batch patch, plus tools/patch_raylib_drm.py), and display.c
# compiled with LAB_DISPLAY_DRM (no GLFW, no X). Desktop OpenGL comes through
# EGL; the Raspberry Pi OS image has only the versioned libgbm and libdrm, and
# their headers are bundled (vendor/linux_headers).
ifneq ($(UNAME),Darwin)
DRM_RAYLIB_DIR = build/raylib_drm/src
DRM_RAYLIB = $(DRM_RAYLIB_DIR)/libraylib.a
DRM_INCLUDES = -idirafter $(abspath vendor/linux_headers/include) -idirafter $(abspath vendor/linux_headers/include/libdrm)
DRM_LDLIBS = -l:libOpenGL.so.0 -l:libEGL.so.1 -l:libgbm.so.1 -l:libdrm.so.2 -lm -lpthread -ldl -lrt
DRM_PLATFORM_OBJECTS = $(filter-out build/obj/visual_lab/display.o,$(PLATFORM_OBJECTS)) build/obj_drm/visual_lab/display.o
all: build/phase2_primary_drm
secondary: build/phase2_secondary_drm
$(DRM_RAYLIB): tools/setup_raylib.py tools/patch_raylib_drm.py $(RAYLIB)
	$(PYTHON) tools/setup_raylib.py --drm "$(RAYLIB_DIR)" "$(DRM_RAYLIB_DIR)" $(RAYLIB_GRAPHICS)
build/obj_drm/visual_lab/display.o: visual_lab/display.c $(HEADERS) $(DRM_RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(DRM_INCLUDES) -DLAB_DISPLAY_DRM $(CFLAGS) -c $< -o $@
build/phase2_primary_drm: $(RENDER_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(BOARD_OBJECTS) $(PRIMARY_EXTRA) $(DRM_RAYLIB) $(DETAIL_STUB_MARK)
	$(CC) $(CFLAGS) $(RENDER_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(BOARD_OBJECTS) $(PRIMARY_EXTRA) $(DRM_RAYLIB) $(DRM_LDLIBS) -o $@
build/phase2_secondary_drm: $(SECONDARY_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(DRM_RAYLIB)
	$(CC) $(CFLAGS) $(SECONDARY_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(DRM_RAYLIB) $(DRM_LDLIBS) -o $@
build/colour_check: tests/colour_check.c visual_lab/dac_encode.h
	@mkdir -p build
	$(CC) -std=c11 -O2 -Wall $(DRM_INCLUDES) $< -l:libOpenGL.so.0 -l:libEGL.so.1 -l:libgbm.so.1 -o $@
colour_check: build/colour_check
	MESA_GL_VERSION_OVERRIDE=3.3 MESA_GLSL_VERSION_OVERRIDE=330 ./build/colour_check
endif

# ---- live game worker: handwritten engine + Stockfish driver, no graphics ----
# search.c is compiled from an instrumented copy; the original is never edited.
build/bot_registry.c build/bot_sources.mk: tools/discover_bots.py search.c chess.c piece_tables.c
	@mkdir -p build
	$(PYTHON) tools/discover_bots.py
build/tree/generated.stamp: tree_view/instrument.py search.c search.h bot_worker.c tree_view/trace.h
	@mkdir -p build/tree
	$(PYTHON) tree_view/instrument.py
	touch $@
build/tree/search.o: build/tree/generated.stamp piece_tables.h chess.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -finstrument-functions -c build/tree/search.c -o $@
build/worker/piece_tables.o: piece_tables.c piece_tables.h chess.h search.h
	@mkdir -p $(@D)
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -finstrument-functions -c $< -o $@
build/worker/bot_registry.o: build/bot_registry.c bot_registry.h search.h chess.h
	@mkdir -p $(@D)
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -c $< -o $@
WORKER_PLAIN_OBJECTS = $(patsubst %.c,build/worker/%.o,$(WORKER_PLAIN))
$(WORKER_PLAIN_OBJECTS): build/worker/%.o: %.c $(WORKER_HEADERS)
	@mkdir -p $(@D)
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -c $< -o $@
build/live_game_worker: $(WORKER_PLAIN_OBJECTS) build/tree/search.o build/worker/piece_tables.o build/worker/bot_registry.o
	$(CC) $(CFLAGS) $^ $(WORKER_LIBS) -o $@

# ---- raylib -------------------------------------------------------------------
$(RAYLIB): tools/setup_raylib.py
	$(PYTHON) tools/setup_raylib.py "$(RAYLIB_DIR)" $(RAYLIB_GRAPHICS)
deps: $(RAYLIB)

# ---- running and checks -------------------------------------------------------
run: all
	./build/phase2_primary $(ARGS)

# ---- play the bot on the real chessboard (visual_lab/play) ------------------------
#   make play        the earlier play mode: a person plays the bot. The input board's KitProg3
#                    must be plugged in (its serial port; LAB_BOARD_PORT=path overrides).
#                    On a Pi it is one of the three modes (make talk, make show, make play, below):
#                    the program on the CRT from now on, also after a reboot, until the next
#                    choice. Esc twice on the CRT's keyboard or make stop ends it until make
#                    start. Log: make log. On a Mac it runs in a window.
#   make check_play  the game's logic without hardware or a window (tests/play_test.c)
.PHONY: play check_play
ifeq ($(UNAME),Darwin)
play: all
	./build/phase2_primary --play --single $(ARGS)
endif
build/play_test: $(PLAY_TEST_SOURCES) visual_lab/play/play_game.h visual_lab/play/play_rules.h visual_lab/play/play_position.h visual_lab/play/chessboard.h \
        visual_lab/play/piece_tags.h visual_lab/board_io/board_link.h visual_lab/tree3d/presentation.h chess.h bot_fight/rules.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(PLAY_TEST_SOURCES) -lm -o $@
check_play: build/play_test
	./build/play_test

# ---- on the Pi: the CRT presentation --------------------------------------------
#   make start     build if needed, then start it on the CRT (detached)
#   make stop      stop it         make restart     stop, then start
#   make status    is it running, what does it show?    make log    last lines of its log
# What the Pi 5 shows is one of three modes (platform/phase2_mode.py, display.ini mode):
#   make talk      the talk: the final software (the default)
#   make show      the earlier show          make play      the earlier play mode
# Each keeps its choice in platform/generated/mode, which wins over display.ini from then
# on, also across a reboot, until the next of the three; then it restarts the program.
# With display.ini [phase2] backend = drm (direct to display, no desktop) these
# control the systemd service ece453-phase2 (installed on first use from
# platform/ece453-phase2.service.in); with backend = x11 they start the
# launcher in the X desktop, as the desktop autostart does. They work from the
# Pi's own terminal and over SSH (the X display defaults to :0).
#   make show-mode     boot straight to the CRT program (no desktop) from now on, and start it now
#   make desktop-mode  the way back: boot to the desktop again and show it now (its
#                      autostart then runs the presentation in X, as before)
# "Already running" is decided by the lock the launcher holds.
.PHONY: start stop restart status log install-service show-mode desktop-mode talk show
# Programs are matched by exact name (Linux keeps the first 15 characters) and
# the launcher by the process id it writes into its lock file, never by
# command line: a shell or SSH command that merely mentions these names must
# not be stopped along with them.
# (phase2_primary_ is build/phase2_primary_drm; phase2_secondar covers both secondaries.)
PROGRAM_NAMES = phase2_primary phase2_primary_ phase2_secondar live_game_worke
BACKEND := $(shell sed -n 's/^backend[ 	]*=[ 	]*//p' platform/display.ini 2>/dev/null | tail -n 1)
SERVICE = ece453-phase2.service
UNIT = /etc/systemd/system/$(SERVICE)
install-service:
	@mkdir -p platform/generated; \
	 sed -e "s|@ROOT@|$(abspath .)|g" -e "s|@USER@|$$(id -un)|g" platform/ece453-phase2.service.in > platform/generated/$(SERVICE); \
	 if [ -f $(UNIT) ] && [ -z "$(FORCE)" ] && ! grep -qx "WorkingDirectory=$(abspath .)" $(UNIT); then \
	     echo "$(UNIT) runs another copy ($$(sed -n 's/^WorkingDirectory=//p' $(UNIT))); not replaced (FORCE=1 replaces it)."; exit 1; fi; \
	 cmp -s platform/generated/$(SERVICE) $(UNIT) || { sudo install -m 644 platform/generated/$(SERVICE) $(UNIT) && \
	     sudo systemctl daemon-reload && echo "Installed $(UNIT) for $(abspath .)"; }
ifneq ($(UNAME),Darwin)
start: all
	@mkdir -p platform/generated; \
	 if [ "$(BACKEND)" = drm ]; then \
	     $(MAKE) --no-print-directory install-service && sudo systemctl start $(SERVICE) && \
	     echo "Started on the CRT, direct to display (service $(SERVICE); the desktop is stopped). Log: make log"; \
	 elif ! flock -n platform/generated/launcher.lock true; then echo "Already running. Use: make restart"; \
	 else DISPLAY=$${DISPLAY:-:0} XAUTHORITY=$${XAUTHORITY:-$$HOME/.Xauthority} \
	      setsid -f $(PYTHON) platform/phase2_launcher.py $(ARGS) </dev/null >/dev/null 2>&1 \
	      && echo "Started on the CRT. Log: make log"; fi
# Between two of its restarts the service reads "activating" (is-active fails), and it
# would start again 3 s after "Stopped.": stop it in every state but stopped or failed.
stop:
	@case "$$(systemctl is-active $(SERVICE) 2>/dev/null)" in active|activating|deactivating|reloading|refreshing) sudo systemctl stop $(SERVICE);; esac; \
	 if ! flock -n platform/generated/launcher.lock true 2>/dev/null; then \
	     kill "$$(cat platform/generated/launcher.lock 2>/dev/null)" 2>/dev/null; fi; \
	 for name in $(PROGRAM_NAMES); do pkill -x $$name; done; \
	 for i in 1 2 3 4 5 6 7 8 9 10; do alive=0; for name in $(PROGRAM_NAMES); do pgrep -x $$name >/dev/null && alive=1; done; \
	     [ $$alive = 0 ] && break; sleep 0.3; done; echo "Stopped."
restart: stop
	@$(MAKE) --no-print-directory start
# The choice, then the restart. RESTART is a variable so that make -n talk prints these two
# lines and nothing else, instead of running the restart's own dry run.
RESTART = $(MAKE) --no-print-directory restart
talk show play:
	@$(PYTHON) platform/phase2_mode.py --set $@
	@$(RESTART)
status:
	@if [ -f $(UNIT) ]; then echo "service $(SERVICE): $$(systemctl is-active $(SERVICE)), at boot: $$(systemctl is-enabled $(SERVICE)), runs $$(sed -n 's/^WorkingDirectory=//p' $(UNIT))"; fi; \
	 echo "boots to: $$(systemctl get-default); desktop (lightdm): $$(systemctl is-active lightdm)"; \
	 $(PYTHON) platform/phase2_mode.py --status; \
	 flock -n platform/generated/launcher.lock true 2>/dev/null || echo "launcher running, pid $$(cat platform/generated/launcher.lock 2>/dev/null)"; \
	 found=0; for name in $(PROGRAM_NAMES); do pgrep -a -x $$name && found=1; done; [ $$found = 1 ] || echo "Not running."
log:
	@tail -n 40 platform/generated/launcher.log
else
# ---- on this Mac: the same show as the two Pis, in two windows --------------------
#   make start     build both programs if needed, then start the show in the background:
#                  the secondary (1024x768 canvas, left) and the primary (1600x1200, right),
#                  linked over this Mac's loopback only, with the CURVES window, the primary
#                  in display.ini's mode with its arguments, as on the Pi (talk by default)
#   make talk      the same in talk mode, make show in the earlier show (with the live game
#                  and the interlude); either stops a running show first. The choice is for
#                  this start only: make start follows display.ini again.
#   make stop      stop it         make restart     stop, then start
#   make status    is it running?  make log         last lines of both programs' logs
#   make capture   both windows as they are now: platform/generated/mac/capture_*.png
# platform/mac_show.py is the launcher (on each Pi platform/phase2_launcher.py runs one program).
.PHONY: capture
capture:
	@$(PYTHON) platform/mac_show.py capture
start: all secondary
	@$(PYTHON) platform/mac_show.py start $(ARGS)
talk show: all secondary
	@$(PYTHON) platform/mac_show.py stop
	@$(PYTHON) platform/mac_show.py start --mode $@ $(ARGS)
stop:
	@$(PYTHON) platform/mac_show.py stop
restart: stop
	@$(MAKE) --no-print-directory start
status:
	@$(PYTHON) platform/mac_show.py status
log:
	@$(PYTHON) platform/mac_show.py log
endif
show-mode: all
	@if [ "$(BACKEND)" != drm ]; then echo "display.ini [phase2] backend is not drm"; exit 1; fi
	@$(MAKE) --no-print-directory install-service
	sudo systemctl enable $(SERVICE)
	sudo systemctl set-default multi-user.target
	@# Without a desktop login, systemd-logind deletes this user's files in /dev/shm (the live
	@# game's session folder) whenever the last SSH session closes (RemoveIPC); lingering keeps them.
	sudo loginctl enable-linger $$(id -un)
	sudo systemctl start $(SERVICE)
	@echo "This Pi now boots straight to the CRT program, no desktop (make status: what it shows). The way back: make desktop-mode"
desktop-mode:
	-sudo systemctl disable --now $(SERVICE)
	sudo systemctl set-default graphical.target
	sudo systemctl start lightdm
	@echo "The desktop is back and this Pi boots to it again."
# ---- live frame-rate monitor (reads the statistics the program writes to RAM)
#   make crt            watch it here          make install-crt    install the "crt" command
.PHONY: crt install-crt
crt:
	@$(PYTHON) tools/crt.py
install-crt:
	chmod +x tools/crt.py
	sudo ln -sf "$(abspath tools/crt.py)" /usr/local/bin/crt
	@echo "Installed: type  crt  in any terminal on this Pi."
# ---- the precomputed RFID field (development machine; see tools/rfid_bake.c) ---
#   make bake         level 2 (1 mm voxels), the file the Pi 5 plays by default
#   make bake3        level 3 (0.5 mm voxels), chosen with rfid.bake_level = 3
#   make bake_check   the tool's kernels against the live ones at today's settings
# The files are large, are not in git, and travel to the Pi with tools/deploy.sh.
# Re-bake after any change to rfid_physics.c, rfid_model.c or the display rules in
# rfid_bake.h: the program refuses a stale file and computes the field live.
.PHONY: bake bake3 bake_check
BAKE_SOURCES = tools/rfid_bake.c visual_lab/tree3d/rfid_bake.c visual_lab/tree3d/rfid_physics.c \
    visual_lab/tree3d/rfid_model.c visual_lab/tree3d/rfid_slice.c
BAKE_DIR = visual_lab/assets/rfid_bake
build/rfid_bake: $(BAKE_SOURCES) $(wildcard visual_lab/tree3d/rfid_*.h)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) -O3 $(BAKE_SOURCES) -lm -lpthread -o $@
bake: build/rfid_bake
	@mkdir -p $(BAKE_DIR)
	./build/rfid_bake --level 2 --antenna-pieces 128 --delay-step-ps 2.5 --out $(BAKE_DIR)/field_L2.rfb
bake3: build/rfid_bake
	@mkdir -p $(BAKE_DIR)
	./build/rfid_bake --level 3 --antenna-pieces 256 --delay-step-ps 1.25 --out $(BAKE_DIR)/field_L3.rfb
bake_check: build/rfid_bake
	./build/rfid_bake --level 1 --selfcheck

LINK_TEST_SOURCES = tests/link_test.c visual_lab/link/link_proto.c visual_lab/link/link_timeline.c \
    visual_lab/link/link_net.c visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/link_test: $(LINK_TEST_SOURCES) $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(LINK_TEST_SOURCES) -lm -lpthread -o $@
check_link: build/link_test
	$(if $(filter Darwin,$(UNAME)),LAB_LINK_TEST_LOCAL=1 )./build/link_test
# The show's schedule (title card and video between loops): headless.
SHOW_TEST_SOURCES = tests/show_schedule_test.c visual_lab/tree3d/show.c visual_lab/video.c visual_lab/link/link_timeline.c \
    visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/show_schedule_test: $(SHOW_TEST_SOURCES) visual_lab/tree3d/show.h visual_lab/video.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SHOW_TEST_SOURCES) $(RAYLIB) $(LDLIBS) -o $@
.PHONY: check_show
check_show: build/show_schedule_test
	./build/show_schedule_test
# The control board link (board3d lane): the parser, the state and the port against a pseudo-terminal.
build/board_link_test: tests/board_link_test.c visual_lab/board_io/board_link.c visual_lab/board_io/board_link.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/board_link_test.c visual_lab/board_io/board_link.c -o $@
.PHONY: check_board
check_board: build/board_link_test
	./build/board_link_test
# board2d lane: the secondary's control board screen (visual_lab/tree3d/secondary_sensor.c).
#   make check_sensor_history    its history: dedupe, gaps, restarts, clocks (headless)
#   make check_secondary_render  the secondary's system views in a hidden window, the control
#                                board's scenarios from a test-only stand-in (tests/board_synth.h);
#                                ARGS="--captures DIR" also saves them as PNGs
SENSOR_HISTORY_CHECK = visual_lab/tree3d/tests/sensor_history_test.c visual_lab/tree3d/sensor_history.c
build/sensor_history_test: $(SENSOR_HISTORY_CHECK) visual_lab/tree3d/sensor_history.h visual_lab/tree3d/tests/board_synth.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(SENSOR_HISTORY_CHECK) -lm -o $@
SECONDARY_RENDER_CHECK = visual_lab/tree3d/tests/secondary_render_test.c visual_lab/tree3d/secondary_system.c \
    visual_lab/tree3d/secondary_sensor.c visual_lab/tree3d/sensor_history.c visual_lab/tree3d/circuit_model.c \
    visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c visual_lab/quality.c
build/secondary_render_check: $(SECONDARY_RENDER_CHECK) $(HEADERS) visual_lab/tree3d/tests/board_synth.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SECONDARY_RENDER_CHECK) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -o $@
# Timing on the Pi 3B+ without the Pi 5: a link recording of the show held at the control board
# with a busy test-only board (build/sensor_synth_rec OUT [--load busy|idle]; link_replay serves it).
build/sensor_synth_rec: visual_lab/tree3d/tests/sensor_synth_rec.c visual_lab/link/link_proto.c visual_lab/tree3d/tests/board_synth.h \
        $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) visual_lab/tree3d/tests/sensor_synth_rec.c visual_lab/link/link_proto.c -lm -o $@
.PHONY: check_sensor_history check_secondary_render
check_sensor_history: build/sensor_history_test
	./build/sensor_history_test
check_secondary_render: build/secondary_render_check
	LAB_HIDDEN_WINDOW=1 ./build/secondary_render_check $(ARGS)
# make check runs $(CHECKS) and on this Mac also $(CHECKS_MAC): its rule is at the end of
# this file, after the lanes' fragments, so that every check a fragment adds is in it.
# The live search checks of chess_engine/visual_lab/Makefile, for this tree
# (visual_check_live_game needs Stockfish: opponents/vendor/stockfish-17.1 or LAB_STOCKFISH).
.PHONY: visual_check_live_tree visual_check_live_view visual_check_live_context visual_check_live_game
build/visual_live_tree_check: visual_lab/tree3d/tests/live_tree_test.c visual_lab/tree3d/tree_geometry.inc visual_lab/tree3d/tree_coverage.inc visual_lab/tree3d/tree_retention.h $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $< $(RAYLIB) $(LDLIBS) -o $@
visual_check_live_tree: build/visual_live_tree_check
	./build/visual_live_tree_check
build/visual_live_view_check: visual_lab/tree3d/tests/live_view_test.c visual_lab/tree3d/live_view.c visual_lab/live/live_io.c visual_lab/live/live_data.h visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) visual_lab/tree3d/tests/live_view_test.c visual_lab/tree3d/live_view.c visual_lab/live/live_io.c -lm -pthread -o $@
visual_check_live_view: build/visual_live_view_check
	./build/visual_live_view_check
build/visual_live_context_check: visual_lab/tree3d/tests/live_context_test.c visual_lab/tree3d/search_context.c visual_lab/tree3d/search_context.h visual_lab/tree3d/presentation.h visual_lab/live/live_data.h
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) visual_lab/tree3d/tests/live_context_test.c visual_lab/tree3d/search_context.c -lm -o $@
visual_check_live_context: build/visual_live_context_check
	./build/visual_live_context_check
build/visual_live_game_check: visual_lab/live/check.c visual_lab/live/live_io.c visual_lab/live/live_data.h build/worker/chess.o build/worker/bot_fight/rules.o build/live_game_worker
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) visual_lab/live/check.c visual_lab/live/live_io.c build/worker/chess.o build/worker/bot_fight/rules.o -lm -o $@
visual_check_live_game: build/visual_live_game_check
	./build/visual_live_game_check
# inspect lane: the tree inspector's chess side (inspect_position.c) on the recorded fixture and,
# with ARGS="SESSION [TURN]", a saved live session: positions replay to every node, reasons hold.
build/visual_inspect_check: visual_lab/tree3d/tests/inspect_test.c visual_lab/tree3d/inspect_position.c visual_lab/tree3d/inspect_position.h \
        visual_lab/tree3d/live_view.c visual_lab/live/live_io.c visual_lab/tree3d/presentation.h chess.c search.c piece_tables.c bot_fight/rules.c
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) visual_lab/tree3d/tests/inspect_test.c visual_lab/tree3d/inspect_position.c visual_lab/live/live_io.c \
	    chess.c search.c piece_tables.c bot_fight/rules.c -lm -pthread -o $@
.PHONY: visual_check_inspect
visual_check_inspect: build/visual_inspect_check
	./build/visual_inspect_check $(ARGS)
# inspect lane: the primary's pick (chunk boxes first) against a brute-force scan of every drawn line,
# on a saved session: build/visual_inspect_pick_check SESSION [MAX_EDGES_PERCENT]
build/visual_inspect_pick_check: visual_lab/tree3d/tests/inspect_pick_test.c visual_lab/tree3d/tree_inspect.inc visual_lab/tree3d/tree_geometry.inc \
        visual_lab/tree3d/inspect_position.c visual_lab/tree3d/live_view.c visual_lab/live/live_io.c $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wno-unused-function $< visual_lab/tree3d/inspect_position.c visual_lab/live/live_io.c visual_lab/quality.c \
	    chess.c search.c piece_tables.c bot_fight/rules.c $(RAYLIB) $(LDLIBS) -lpthread -o $@
# Measurement: the live loader's parse and layout of one session turn, depth by depth.
build/live_load_bench: visual_lab/tree3d/tests/live_load_bench.c visual_lab/tree3d/live_view.c visual_lab/live/live_io.c visual_lab/tree3d/tree_geometry.inc visual_lab/tree3d/tree_coverage.inc $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) visual_lab/tree3d/tests/live_load_bench.c visual_lab/live/live_io.c $(RAYLIB) $(LDLIBS) -lpthread -o $@
# ---- tree density (measurement): how much of the full tree picture a line policy keeps ----
#   make tree-density   build/tree_density: renders a saved live session's tree in a hidden
#                       window for hundreds of camera poses, REFERENCE (every line in view)
#                       against the policies under test (visual_lab/tree3d/tests/TREE_DENSITY.txt)
.PHONY: tree-density
tree-density: build/tree_density
build/tree_density: visual_lab/tree3d/tests/tree_density.c visual_lab/tree3d/live_view.c visual_lab/live/live_io.c visual_lab/quality.c \
        visual_lab/tree3d/camera_control.c visual_lab/tree3d/tree_geometry.inc visual_lab/tree3d/tree_coverage.inc $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wno-unused-function visual_lab/tree3d/tests/tree_density.c visual_lab/live/live_io.c $(RAYLIB) $(LDLIBS) -lpthread -o $@
ifeq ($(UNAME),Darwin)
build/tree_density: $(MAC_VIDEO)
endif
# Record the master's side of the link once and play it back to a secondary
# display without the Pi 5 (visual_lab/link/link_replay.c).
build/link_replay: visual_lab/link/link_replay.c visual_lab/link/link_proto.c $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) visual_lab/link/link_replay.c visual_lab/link/link_proto.c -o $@

# ---- the eval view (visual_lab/tree3d/eval_view.c) ---------------------------------------
#   make check_eval     lab_eval_compute against the engine's piece_table_eval: random boards
#                       and every position of random legal games (headless)
#   make eval_preview   the ten-second animation as PNG frames and contact sheets in
#                       build/eval_preview (a hidden window; tests/eval_view_preview.c lists
#                       its options: times, sizes, one position, a timing run)
EVAL_VIEW_SOURCES = visual_lab/tree3d/eval_view.c piece_tables.c
EVAL_VIEW_DEPS = $(EVAL_VIEW_SOURCES) visual_lab/tree3d/eval_view.h piece_tables.h chess.h $(RAYLIB)
build/eval_view_check: visual_lab/tree3d/tests/eval_view_check.c chess.c $(EVAL_VIEW_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) visual_lab/tree3d/tests/eval_view_check.c $(EVAL_VIEW_SOURCES) chess.c $(RAYLIB) $(LDLIBS) -o $@
build/eval_view_preview: visual_lab/tree3d/tests/eval_view_preview.c $(EVAL_VIEW_DEPS)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) visual_lab/tree3d/tests/eval_view_preview.c $(EVAL_VIEW_SOURCES) $(RAYLIB) $(LDLIBS) -o $@
build/eval_view_check build/eval_view_preview: $(MAC_VIDEO)
.PHONY: check_eval eval_preview
check_eval: build/eval_view_check
	./build/eval_view_check
eval_preview: build/eval_view_preview
	LAB_HIDDEN_WINDOW=1 ./build/eval_view_preview build/eval_preview $(ARGS)
# ---- end of the eval view ------------------------------------------------------------------

clean:
	rm -rf build/obj build/obj_drm build/worker build/tree build/phase2_primary build/live_game_worker build/link_test build/link_replay build/board_link_test \
	       build/phase2_primary_drm build/phase2_secondary_drm build/colour_check build/bot_registry.c build/bot_sources.mk \
	       build/gen build/captures build/linux_check
distclean: clean
	rm -rf build

# ---- which VGA adapter board this CRT drives (platform/vga_swap.py) ------------
#   make swap_vga   switch to the other board, live; with the cable link up the other
#                   Pi switches at the same moment (the boards trade places). Saved in
#                   config/vga.conf, so it survives restarts. Run again to switch back.
#   make vga_board  which board this Pi (and the other) is set for
.PHONY: swap_vga vga_swap vga_board
swap_vga vga_swap:
	@python3 platform/vga_swap.py swap
vga_board:
	@python3 platform/vga_swap.py status

# ---- the sensor control board (PSoC 6 U300, firmware ../control_board_fw, its KitProg3 on USB)
#   make board-setup    once per Pi: udev rule (ModemManager leaves the KitProg3's port alone,
#                       OpenOCD without sudo) and the dialout/plugdev group check
#   make board-flash    program board_fw/ece453-ctl.hex, verify, reset (tools/board_flash.sh;
#                       BOARD_HEX=file.hex flashes another image)
#   make board-check    does the PSoC answer? nothing is written
#   make board-console  show the board's lines; ARGS=--selftest, ARGS="--send 'V 1234'"
# board_fw/ece453-ctl.hex is a copy of control_board_fw/release/ece453-ctl.hex, refreshed by
# "make release" there; tools/deploy.sh carries it to the Pi with the rest of this folder.
.PHONY: board-setup board-flash board-check board-console
board-setup:
	sudo tools/board_setup.sh $$(id -un)
board-flash:
	@tools/board_flash.sh $(BOARD_HEX)
board-check:
	@tools/board_flash.sh --check
board-console:
	@$(PYTHON) tools/board_console.py $(ARGS)

# ---- the lanes' own targets (visual_lab/talk/mk/<lane>.rules.mk) ------------------------
# Last, so that their prerequisites see every list complete.
include $(sort $(wildcard visual_lab/talk/mk/*.rules.mk))
# make check: below the include, because make expands a rule's prerequisites when it reads the
# rule; a check a fragment adds to CHECKS or CHECKS_MAC is then in it.
check: $(CHECKS)
ifeq ($(UNAME),Darwin)
check: $(CHECKS_MAC)
endif
