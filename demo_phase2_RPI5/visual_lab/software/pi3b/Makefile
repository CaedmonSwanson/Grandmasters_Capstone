# ECE453 phase 2 / Raspberry Pi 3B+ secondary display (1024x768).
# A stripped renderer: no chess engine, no Stockfish, no search trees, no
# primary 3D scenes. Every source is listed explicitly, in sources.mk, which
# ../demo_phase2_RPI5/tools/sync_rpi3b.py writes from that project's list.
#
#   make            build build/phase2_secondary; on Linux also
#                   build/phase2_secondary_drm (direct to display, no X)
#   make run        build and run in a window (development)
#   make check      headless link/protocol tests, and the checks the talk's lanes
#                   add (visual_lab/talk/mk/*.p3.mk)
#   make clean
#
# Shared sources are byte-identical copies from ../demo_phase2_RPI5
# (tools/sync_rpi3b.py there); edit them in that project, not here.
CC ?= cc
CFLAGS ?= -std=c11 -O2 -g -Wall -Wextra
UNAME := $(shell uname -s)
PYTHON ?= python3
RAYLIB_DIR ?= vendor/raylib/src
# The Pi 3B+ VC4 driver provides desktop OpenGL 2.1 (GLSL 1.20). The same API
# is used on the development Mac so that this exact path is what gets tested.
RAYLIB_GRAPHICS ?= GRAPHICS_API_OPENGL_21

ifeq ($(UNAME),Darwin)
PLATFORM_DEFINES =
LDLIBS = -framework Cocoa -framework IOKit -framework OpenGL -framework CoreVideo
else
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
endif
RAYLIB = $(RAYLIB_DIR)/libraylib.a
CPPFLAGS += -I$(RAYLIB_DIR) -I. $(PLATFORM_DEFINES)
# Renderer sources read input through visual_lab/link/lab_input.c (see lab_input_redirect.h)
# and place drawing on targets through visual_lab/display.c (see display_redirect.h).
REDIRECT = -include visual_lab/link/lab_input_redirect.h -include visual_lab/display_redirect.h

.DEFAULT_GOAL := all
.PHONY: all run check check_link clean distclean deps
all: build/phase2_secondary build/link_replay

# The sources: written by ../demo_phase2_RPI5/tools/sync_rpi3b.py from that project's list
# (SECONDARY_RENDER and its lane fragments). Edit there, then run the tool.
include sources.mk
# The second display's talk companions (visual_lab/talk/companions), listed for the program
# by tools/talk_registry.py; rewritten only when the list changes.
TALK_COMPANION_LIST = build/gen/talk_companion_list.c
RENDER_SOURCES += $(TALK_COMPANION_LIST)
.PHONY: FORCE
FORCE:
$(TALK_COMPANION_LIST): FORCE
	@mkdir -p $(@D)
	@$(PYTHON) tools/talk_registry.py Companion talk_companion visual_lab/talk/companion.h $@ $(filter visual_lab/talk/companions/%.c,$(RENDER_SOURCES))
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
RENDER_OBJECTS = $(patsubst %.c,build/obj/%.o,$(sort $(RENDER_SOURCES)))
PLATFORM_OBJECTS = $(patsubst %.c,build/obj/%.o,$(PLATFORM_SOURCES))
HEADERS = pieces.h piece_tables.h chess.h search.h $(wildcard visual_lab/*.h visual_lab/*/*.h visual_lab/*/*/*.h)

$(RENDER_OBJECTS): build/obj/%.o: %.c $(HEADERS) $(RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $(REDIRECT) -c $< -o $@
$(PLATFORM_OBJECTS): build/obj/%.o: %.c $(HEADERS) $(RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@
build/phase2_secondary: $(RENDER_OBJECTS) $(PLATFORM_OBJECTS) $(RAYLIB)
	$(CC) $(CFLAGS) $(RENDER_OBJECTS) $(PLATFORM_OBJECTS) $(RAYLIB) $(LDLIBS) -o $@

# ---- on the development Mac: the video through AVFoundation (visual_lab/video_avf.m) ----
# A Mac has no ffmpeg: video.c decodes with the Mac's own AVFoundation there.
ifeq ($(UNAME),Darwin)
MAC_VIDEO = build/obj/visual_lab/video_avf.o
LDLIBS += $(MAC_VIDEO) -framework AVFoundation -framework CoreMedia -framework Foundation
build/phase2_secondary: $(MAC_VIDEO)
$(MAC_VIDEO): visual_lab/video_avf.m visual_lab/video_avf.h
	@mkdir -p $(@D)
	$(CC) -fobjc-arc $(filter-out -std=%,$(CFLAGS)) -c $< -o $@
endif

# ---- direct to display (DRM/KMS, no X): Linux only ------------------------------
# The same objects, linked against a second raylib built for raylib's DRM
# platform (tools/setup_raylib.py --drm: a fresh copy of $(RAYLIB_DIR), which
# carries the batch patch, plus tools/patch_raylib_drm.py), and display.c
# compiled with LAB_DISPLAY_DRM (no GLFW, no X). Desktop OpenGL 2.1 comes
# through EGL; the image has only the versioned libgbm and libdrm, and their
# headers are bundled (vendor/linux_headers).
ifneq ($(UNAME),Darwin)
DRM_RAYLIB_DIR = build/raylib_drm/src
DRM_RAYLIB = $(DRM_RAYLIB_DIR)/libraylib.a
DRM_INCLUDES = -idirafter $(abspath vendor/linux_headers/include) -idirafter $(abspath vendor/linux_headers/include/libdrm)
DRM_LDLIBS = -l:libOpenGL.so.0 -l:libEGL.so.1 -l:libgbm.so.1 -l:libdrm.so.2 -lm -lpthread -ldl -lrt
DRM_PLATFORM_OBJECTS = $(filter-out build/obj/visual_lab/display.o,$(PLATFORM_OBJECTS)) build/obj_drm/visual_lab/display.o
all: build/phase2_secondary_drm
$(DRM_RAYLIB): tools/setup_raylib.py tools/patch_raylib_drm.py $(RAYLIB)
	$(PYTHON) tools/setup_raylib.py --drm "$(RAYLIB_DIR)" "$(DRM_RAYLIB_DIR)" $(RAYLIB_GRAPHICS)
build/obj_drm/visual_lab/display.o: visual_lab/display.c $(HEADERS) $(DRM_RAYLIB)
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(DRM_INCLUDES) -DLAB_DISPLAY_DRM $(CFLAGS) -c $< -o $@
build/phase2_secondary_drm: $(RENDER_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(DRM_RAYLIB)
	$(CC) $(CFLAGS) $(RENDER_OBJECTS) $(DRM_PLATFORM_OBJECTS) $(DRM_RAYLIB) $(DRM_LDLIBS) -o $@
endif

# ---- preview of the talk's companions (tools/companion_preview.c), hidden window --------
# Every object of the program but its main(), so a companion finds here what it finds there.
# The tool's source comes with lane second-core (copied here by tools/sync_rpi3b.py); until
# then this target has nothing to build, and "make all" never asks for it.
PREVIEW_OBJECTS = $(filter-out build/obj/visual_lab/tree3d/secondary_main.o,$(RENDER_OBJECTS)) $(PLATFORM_OBJECTS)
build/companion_preview: tools/companion_preview.c $(PREVIEW_OBJECTS) $(RAYLIB) $(MAC_VIDEO)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) tools/companion_preview.c $(PREVIEW_OBJECTS) $(RAYLIB) $(LDLIBS) -o $@

# The 1 GB Pi builds raylib with one compiler job (tools/setup_raylib.py).
$(RAYLIB): tools/setup_raylib.py
	$(PYTHON) tools/setup_raylib.py "$(RAYLIB_DIR)" $(RAYLIB_GRAPHICS)
deps: $(RAYLIB)

run: all
	./build/phase2_secondary $(ARGS)

# ---- on the Pi: the CRT presentation --------------------------------------------
#   make start     build if needed, then start it on the CRT (detached)
#   make stop      stop it         make restart     stop, then start
#   make status    is it running?  make log         last lines of its log
# With display.ini [phase2] backend = drm (direct to display, no desktop) these
# control the systemd service ece453-phase2 (installed on first use from
# platform/ece453-phase2.service.in); with backend = x11 they start the
# launcher in the X desktop, as the desktop autostart does. They work from the
# Pi's own terminal and over SSH (the X display defaults to :0).
#   make show-mode     boot straight into the show (no desktop) from now on, and start it now
#   make desktop-mode  the way back: boot to the desktop again and show it now (its
#                      autostart then runs the presentation in X, as before)
# "Already running" is decided by the lock the launcher holds.
.PHONY: start stop restart status log install-service show-mode desktop-mode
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
status:
	@if [ -f $(UNIT) ]; then echo "service $(SERVICE): $$(systemctl is-active $(SERVICE)), at boot: $$(systemctl is-enabled $(SERVICE)), runs $$(sed -n 's/^WorkingDirectory=//p' $(UNIT))"; fi; \
	 echo "boots to: $$(systemctl get-default); desktop (lightdm): $$(systemctl is-active lightdm)"; \
	 flock -n platform/generated/launcher.lock true 2>/dev/null || echo "launcher running, pid $$(cat platform/generated/launcher.lock 2>/dev/null)"; \
	 found=0; for name in $(PROGRAM_NAMES); do pgrep -a -x $$name && found=1; done; [ $$found = 1 ] || echo "Not running."
log:
	@tail -n 40 platform/generated/launcher.log
show-mode: all
	@if [ "$(BACKEND)" != drm ]; then echo "display.ini [phase2] backend is not drm"; exit 1; fi
	@$(MAKE) --no-print-directory install-service
	sudo systemctl enable $(SERVICE)
	sudo systemctl set-default multi-user.target
	@# Without a desktop login, systemd-logind deletes this user's files in /dev/shm whenever
	@# the last SSH session closes (RemoveIPC); lingering keeps them.
	sudo loginctl enable-linger $$(id -un)
	sudo systemctl start $(SERVICE)
	@echo "This Pi now boots straight into the show (no desktop). The way back: make desktop-mode"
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
LINK_TEST_SOURCES = tests/link_test.c visual_lab/link/link_proto.c visual_lab/link/link_timeline.c \
    visual_lab/link/link_net.c visual_lab/tree3d/acquisition_model.c visual_lab/tree3d/rfid_model.c
build/link_test: $(LINK_TEST_SOURCES) $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) $(LINK_TEST_SOURCES) -lm -lpthread -o $@
check_link: build/link_test
	$(if $(filter Darwin,$(UNAME)),LAB_LINK_TEST_LOCAL=1 )./build/link_test
# Record the master's side of the link once and play it back to this display
# without the Pi 5 (visual_lab/link/link_replay.c).
build/link_replay: visual_lab/link/link_replay.c visual_lab/link/link_proto.c $(wildcard visual_lab/link/*.h) visual_lab/tree3d/presentation.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) visual_lab/link/link_replay.c visual_lab/link/link_proto.c -o $@

clean:
	rm -rf build/obj build/obj_drm build/phase2_secondary build/phase2_secondary_drm build/link_test build/link_replay build/gen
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

# ---- lane fragments (copies of ../demo_phase2_RPI5/visual_lab/talk/mk/*.p3.mk) ---------
# A lane that needs a target built by this project (a render test, a test master) writes a
# fragment in the Pi 5 project; the sync copies it here. It may add to P3_CHECKS and
# P3_RENDER_CHECKS and define rules; check and check_render come after it, so they see every
# addition (CONTRACT.md 4.4).
P3_CHECKS = check_link
P3_RENDER_CHECKS =
-include $(sort $(wildcard visual_lab/talk/mk/*.p3.mk))
.PHONY: check check_render
check: $(P3_CHECKS)
check_render: $(P3_RENDER_CHECKS)      # hidden window, OpenGL 2.1; this Mac only
