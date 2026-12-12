# plat-deploy.lists.mk - the deploy's own test joins "make check" on this Mac (lane plat-deploy).
#
# Read by the Makefile before any rule (only "+=" here). check_deploy runs tools/deploy.sh between
# folders of this Mac (tests/deploy_copy_test.sh): no Pi, no SSH, no window. It is a check of this
# Mac only, because the deploy itself only ever runs from this Mac.
CHECKS_MAC += check_deploy
