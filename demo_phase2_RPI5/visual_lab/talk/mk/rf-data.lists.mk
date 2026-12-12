# rf-data.lists.mk - what lane rf-data adds to the build's lists (CONTRACT.md 4.3; rf.md 2.7).
#
# Read before any rule (only "+=" here). The data file's reader and its once-only loader are
# compiled into both display programs (the pages on the Pi 5, the companions on the Pi 3B+), so
# the Pi 3B+ project also gets their headers and the committed data file itself.
RENDER_SOURCES += visual_lab/rf/rf_data.c visual_lab/rf/rf_shared.c
SECONDARY_RENDER += visual_lab/rf/rf_data.c visual_lab/rf/rf_shared.c
RPI3B_SHARED += visual_lab/rf/rf_data.h visual_lab/rf/rf_timeline.h visual_lab/talk/data/rf_match.rfdata
CHECKS += check_rf_data
LINUX_CHECK_TARGETS += build/rf_data_test
