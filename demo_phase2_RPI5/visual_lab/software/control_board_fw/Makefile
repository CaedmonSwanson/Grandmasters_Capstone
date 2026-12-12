################################################################################
# ECE453 sensor control board: firmware "ece453-ctl" for the PSoC 6 module U300
# (CYBLE-416045-02). It reads the dial (S500) and the two buttons (SW400, SW900)
# by GPIO interrupts, drives the four 7-segment displays and the three LEDs
# through the TCA9534 expanders on SCB6 I2C, and reports everything over the
# SCB5 UART to the Raspberry Pi 5 through the board's KitProg3. It also bridges
# the Pi and the chessboard control board (SCB2 SPI master on J302). The serial
# protocol: ../demo_phase2_RPI5/visual_lab/board_io/PROTOCOL.txt
#
#   make build        build with the ModusToolbox 3.9 make system and GCC 14.2.1
#                     (bare metal, no RTOS); output in build/
#   make release      build, then write release/ece453-ctl.hex: main flash only
#                     (0x10000000-0x100FFFFF), the form upstream OpenOCD's psoc6
#                     driver accepts, and copy it to
#                     ../demo_phase2_RPI5/board_fw/ece453-ctl.hex, which
#                     tools/deploy.sh carries to the Pi 5
#   make host-test    the encoder, debounce, queue, protocol and chessboard link
#                     logic (source/ctl_logic.c, source/cb_link.c), compiled for
#                     this Mac and tested against a simulated chessboard
#   make pty-board    the same logic behind a pseudo-terminal (a stand-in for the
#                     board's serial port, for testing the Pi-side tools), with
#                     --chessboard the simulated chessboard on its SPI link
#   make libs-local   copy the libraries into mtb_shared/ from a local
#                     ModusToolbox library folder (default: the teammate's
#                     project this one started from); no network needed
#
# Programming: on the Pi 5, demo_phase2_RPI5/tools/board_flash.sh
# ("make board-flash" in that folder), through the board's own KitProg3.
# The board support package (bsps/) is the teammate's custom BSP for this
# board (low-frequency clock from the ILO: the WCO does not start). The
# libraries are the same versions as theirs; libs/mtb.mk lists them.
################################################################################

MTB_TYPE=COMBINED
TARGET=mvsierra-ECE-453-BLE
APPNAME=ece453-ctl
TOOLCHAIN=GCC_ARM
CONFIG=Release
VERBOSE=

COMPONENTS=
DISABLE_COMPONENTS=
SOURCES=
INCLUDES=
DEFINES=
VFP_SELECT=hardfp
CFLAGS=
CXXFLAGS=
ASFLAGS=
# The BSP's linker script puts .text and its copy tables in one RWX load segment;
# GCC 12+ warns about that, harmless on this MCU (flash code, no MMU).
LDFLAGS=-Wl,--no-warn-rwx-segments
LDLIBS=
LINKER_SCRIPT=
PREBUILD=
POSTBUILD=

CY_APP_PATH=
# The libraries live in mtb_shared/ inside this folder (git-ignored).
CY_GETLIBS_SHARED_PATH=.
CY_GETLIBS_SHARED_NAME=mtb_shared
CY_COMPILER_GCC_ARM_DIR=

CY_WIN_HOME=$(subst \,/,$(USERPROFILE))
CY_TOOLS_PATHS ?= $(wildcard \
    $(CY_WIN_HOME)/ModusToolbox/tools_* \
    $(HOME)/ModusToolbox/tools_* \
    /Applications/ModusToolbox/tools_*)
CY_TOOLS_PATHS+=
CY_TOOLS_DIR=$(lastword $(sort $(wildcard $(CY_TOOLS_PATHS))))
ifeq ($(CY_TOOLS_DIR),)
$(error Unable to find any of the available CY_TOOLS_PATHS -- $(CY_TOOLS_PATHS). On Windows, use forward slashes.)
endif

# ---- this project's own files and tools (its targets follow the ModusToolbox include)
FW_HEX_BUILT    = build/$(TARGET)/$(CONFIG)/$(APPNAME).hex
FW_HEX_RELEASE  = release/$(APPNAME).hex
FW_HEX_DEPLOYED = ../demo_phase2_RPI5/board_fw/$(APPNAME).hex
SREC_CAT        = $(CY_TOOLS_DIR)/srecord/bin/srec_cat
SREC_INFO       = $(CY_TOOLS_DIR)/srecord/bin/srec_info
MTB_SHARED_SOURCE ?= ../mtb_shared
FW_LIBS = cat1cm0p/release-v1.11.0 cmsis/release-v6.1.0 core-lib/release-v1.8.0 core-make/release-v3.10.0 \
          mtb-hal-cat1/release-v2.7.4 mtb-pdl-cat1/release-v3.24.0 recipe-make-cat1a/release-v2.8.0

# libs-local, host-test and pty-board need nothing from ModusToolbox, and libs-local must
# run before its libraries exist (the ModusToolbox include stops without them).
FW_LOCAL_GOALS := libs-local host-test pty-board
ifeq ($(MAKECMDGOALS),)
FW_NEEDS_MTB := 1
else ifneq ($(filter-out $(FW_LOCAL_GOALS),$(MAKECMDGOALS)),)
FW_NEEDS_MTB := 1
endif
ifdef FW_NEEDS_MTB
$(info Tools Directory: $(CY_TOOLS_DIR))
include $(CY_TOOLS_DIR)/make/start.mk
endif

.PHONY: release host-test pty-board libs-local
release:
	$(MAKE) --no-print-directory build
	@mkdir -p release $(dir $(FW_HEX_DEPLOYED))
	$(SREC_CAT) $(FW_HEX_BUILT) -intel -crop 0x10000000 0x10100000 -o $(FW_HEX_RELEASE).tmp -intel -output_block_size=16
	@sh tools/check_hex.sh "$(SREC_INFO)" $(FW_HEX_RELEASE).tmp
	@mv $(FW_HEX_RELEASE).tmp $(FW_HEX_RELEASE)
	cp $(FW_HEX_RELEASE) $(FW_HEX_DEPLOYED)
	@shasum -a 256 $(FW_HEX_RELEASE) $(FW_HEX_DEPLOYED)

HOST_CC ?= clang
HOST_SOURCES = source/ctl_logic.c source/cb_link.c source/packet_protocol.c test/sim_chessboard.c
host-test:
	@mkdir -p build/host
	$(HOST_CC) -std=c11 -O1 -g -Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion -Werror \
	    -fsanitize=address,undefined -fno-sanitize-recover=all \
	    -Isource -Itest -o build/host/host_test test/host_test.c $(HOST_SOURCES)
	./build/host/host_test

# The firmware logic behind a pseudo-terminal, for testing the Pi-side tools without the
# board: ./build/host/pty_board --link /tmp/ece453-board [--demo] [--chessboard [--picture]]
pty-board:
	@mkdir -p build/host
	$(HOST_CC) -std=c11 -O1 -g -Wall -Wextra -Wshadow -Werror -Isource -Itest -o build/host/pty_board \
	    test/pty_board.c $(HOST_SOURCES)

libs-local:
	@for lib in $(FW_LIBS); do \
	    if [ -d mtb_shared/$$lib ]; then echo "have   mtb_shared/$$lib"; \
	    elif [ -d "$(MTB_SHARED_SOURCE)/$$lib" ]; then mkdir -p mtb_shared/$$(dirname $$lib) && \
	        cp -R "$(MTB_SHARED_SOURCE)/$$lib" mtb_shared/$$lib && echo "copied mtb_shared/$$lib"; \
	    else echo "missing $(MTB_SHARED_SOURCE)/$$lib (set MTB_SHARED_SOURCE)"; exit 1; fi; done
