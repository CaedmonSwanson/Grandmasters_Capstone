# plat-linux.lists.mk - the Linux check joins "make check" on this Mac (lane plat-linux).
#
# Read by the Makefile before any rule (only "+=" here). check_linux compiles both projects for
# the Pis' Linux with this Mac's clang, against headers copied from an SD card image
# (tools/linux_check, plat-linux.rules.mk), so it is a check of this Mac, not of the Pis.
# A lane whose test program the Pis also build adds it to LINUX_CHECK_TARGETS in its own lists.mk.
CHECKS_MAC += check_linux
