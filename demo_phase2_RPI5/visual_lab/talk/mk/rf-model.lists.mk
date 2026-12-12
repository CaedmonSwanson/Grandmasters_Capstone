# rf-model.lists.mk - what lane rf-model adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The model (visual_lab/rf/rf_match.c) is pure C. The data
# tool and the test link it, and the main display program too: the Smith page draws each part's
# arc with rfm_step and rfm_gamma (the second display does not need it). Its test joins make check
# and the Linux check (it has no window and no file).
RENDER_SOURCES += visual_lab/rf/rf_match.c
CHECKS += check_rf
LINUX_CHECK_TARGETS += build/rf_match_test
