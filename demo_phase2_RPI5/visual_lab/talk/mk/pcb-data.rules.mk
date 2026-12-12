# pcb-data.rules.mk - the PCB viewer's data: the bill of materials, the schematic sheets, and the
# proof that the shared parts made reusable left the second display's explorer as it was (lane
# pcb-data: the planned lanes pcb-bom, pcb-sch, pcb-shared; design/pcb.md 2.4 to 2.6, tests T1, T2, T6).
#
#   make check_pcb          the five .bom.tsv files load through bom.c and add up; sorting, the
#                           designator list, a missing file (tests/pcb_test.c; no window)
#   make pcb_assets         makes the data again from the team's Altium files ($LAB_ALTIUM_DIR, else
#                           ../../../altium_files): visual_lab/assets/bom/ (and the RFID module's part
#                           numbers from the team's purchase list when that workbook is here) and
#                           visual_lab/assets/schematics/ (tools/build_schematics.py)
#   make check_pcb_assets   changes nothing: every data file is well formed and, where the Altium
#                           folder is reachable, the same bytes the tools make from the files now
#   build/secondary_pcb_capture OUT_DIR [BOARD SHEET]
#                           twenty pictures of the second display's explorer in a hidden window
#                           (five boards x top, 3D, exploded, schematic). T6: build it from the old
#                           sources and the new, run both in one folder, cmp the pictures.
# Read at the end of the Makefile, when every list is complete.
PCB_PURCHASE ?= ../../final/team_data/BOM_RFID_Chess_Squares.xlsx
build/pcb_test: tests/pcb_test.c visual_lab/pcb/bom.c visual_lab/pcb/bom.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/pcb_test.c visual_lab/pcb/bom.c -o $@
.PHONY: check_pcb pcb_assets check_pcb_assets
check_pcb: build/pcb_test
	./build/pcb_test
pcb_assets:
	$(PYTHON) -I tools/build_bom.py $(if $(wildcard $(PCB_PURCHASE)),--purchase "$(PCB_PURCHASE)")
	$(PYTHON) -I tools/build_schematics.py
check_pcb_assets:
	$(PYTHON) -I tools/build_bom.py --check $(if $(wildcard $(PCB_PURCHASE)),--purchase "$(PCB_PURCHASE)")
	$(PYTHON) -I tools/build_schematics.py --check
SECONDARY_PCB_CAPTURE = tests/secondary_pcb_capture.c visual_lab/tree3d/secondary_pcb.c visual_lab/pcb/render.c \
    visual_lab/pcb/data.c visual_lab/schematic/schematic.c visual_lab/quality.c
build/secondary_pcb_capture: $(SECONDARY_PCB_CAPTURE) $(HEADERS) $(RAYLIB)
	@mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(SECONDARY_PCB_CAPTURE) $(RAYLIB) $(filter-out $(MAC_VIDEO),$(LDLIBS)) -lm -lpthread -o $@
