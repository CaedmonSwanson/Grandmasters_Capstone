# plat-linux.rules.mk - the Linux check: the Pis' code compiled for their Linux on this Mac (no network).
#
#   make check_linux     both projects compiled with clang for aarch64 Linux against the Pis' own
#                        headers (tools/linux_check/run.py): this one's all, secondary and
#                        $(LINUX_CHECK_TARGETS), the Pi 3B+ project's all and build/link_test. Passes
#                        with 0 failing units and no warning in our code. Then it lists, for review,
#                        the functions whose code depends on plain char's sign (signed here, unsigned
#                        on the Pis) that tools/linux_check/char_baseline.txt does not hold yet.
#                        It makes the sysroot first when it is not ready. Without the OS image it
#                        prints "LINUX CHECK SKIPPED: no OS image" and passes; STRICT=1 (the deploy)
#                        makes that a failure.
#   make linux_sysroot   make the sysroot again from the image (tools/linux_check/sysroot.py --libs)
#
# LINUX_IMAGE is a whole-card image of a Pi's system card, read only (default: the Pi 3B+'s backup,
# Raspberry Pi OS 2024-07-04 as on both Pis). LINUX_SYSROOT is the copy of its /usr/include and
# /usr/lib/linux (default build/linux_sysroot; make clean keeps it). The reports: build/linux_check.
# Only the sources the build writes are made first (the page and companion lists of both projects,
# the bot registry, the instrumented search), not the programs: the check reads the compile commands
# from the Makefiles and runs even when this Mac's own build fails.
# Read at the end of the Makefile, when every list is complete.
LINUX_IMAGE ?= $(HOME)/SD_backups/pi3b_sd_backup_2026-11-19.img
LINUX_SYSROOT ?= build/linux_sysroot
LINUX_CHECK_SOURCES = $(filter build/%,$(RENDER_SOURCES) $(SECONDARY_RENDER)) build/bot_registry.c build/tree/generated.stamp
.PHONY: check_linux linux_sysroot
linux_sysroot:
	$(PYTHON) tools/linux_check/sysroot.py "$(LINUX_IMAGE)" "$(LINUX_SYSROOT)" --libs
check_linux: $(LINUX_CHECK_SOURCES)
	@$(MAKE) --no-print-directory -C ../demo_phase2_RPI3B build/gen/talk_companion_list.c
	$(PYTHON) tools/linux_check/run.py --sysroot "$(LINUX_SYSROOT)" --image "$(LINUX_IMAGE)" --out build/linux_check $(if $(filter 1,$(STRICT)),--strict)
