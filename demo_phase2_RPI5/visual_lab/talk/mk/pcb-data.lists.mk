# pcb-data.lists.mk - what the PCB viewer's data adds to the build's lists (lane pcb-data: the
# planned lanes pcb-bom, pcb-sch and pcb-shared; CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). The bill of materials reader (visual_lab/pcb/bom.c) is
# linked into the main program, where the PCB VIEWER's BOM tab shows the five boards' tables. Its
# test and the data check need no window, so both are in make check; the test is pure C and also
# in the Linux check. The shared parts this lane made reusable (visual_lab/pcb/render.c,
# visual_lab/schematic/schematic.c) and pcb_view_boards.c are listed by the Makefile already.
RENDER_SOURCES += visual_lab/pcb/bom.c
CHECKS += check_pcb check_pcb_assets
LINUX_CHECK_TARGETS += build/pcb_test
