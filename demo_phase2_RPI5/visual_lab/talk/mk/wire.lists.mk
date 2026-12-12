# wire.lists.mk - what the link's new fields add to the build's lists (lane wire; CONTRACT.md 4.3, 5.14).
#
# Read by the Makefile before any rule (only "+=" here). The link's sources are already compiled into
# both programs and its test (build/link_test) is already in the Linux check; the oversize test, the
# link built with a 4,096-byte STATE limit, joins the Linux check here. make check_link runs it
# (wire.rules.mk), so CHECKS needs no new name.
LINUX_CHECK_TARGETS += build/link_oversize_test
