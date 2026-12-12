# rf-data.rules.mk - the RF pages' data file: made from network.conf, the copper and the team's two
# extracts, read back, and checked against the model (rf.md 2.6, 4 T2 to T4; CONTRACT.md 5.19).
#
#   make rf_data [ARGS="--s1p FILE --measured-on DATE"]
#                     writes visual_lab/talk/data/rf_match.rfdata (commit it), with the team's sweep at
#                     the U.FL (RF_UFL_INPUTS; ARGS="--ufl none" leaves it out). With --s1p a network
#                     analyser's Touchstone sweep replaces the computed curve and the pages say
#                     "measured" by themselves. ARGS="--team none" leaves the team's records out.
#   make check_rf_data
#                     T2: the tool and the reader agree (801 samples, 7 nodes, 40 outline points, the
#                     team's 138 points); a file cut short and a missing file are refused. T3: a
#                     Touchstone file made from the model (RI, MA, DB) comes back measured with Q 16.68.
#                     The file made with --team none has no team records. The U.FL: both files read,
#                     in either order, agree; the measuring point is node 4's; the model at the same
#                     point; the carried and implied figures (tests/rf_data_test.c --ufl). T4: the committed file
#                     still matches network.conf and the model (a stale file fails make check).
# Read at the end of the Makefile, when every list is complete.
RF_DATA_FILE = visual_lab/talk/data/rf_match.rfdata
RF_DATA_INPUTS = --network visual_lab/rf/network.conf --copper visual_lab/rf/antenna_copper.conf \
    --team visual_lab/rf/team_sweep.conf --team-values visual_lab/rf/team_values.conf
# The team's network-analyser sweep at the U.FL (visual_lab/rf/measured/README.txt), with the
# flipped file as the check; the committed data file holds it.
RF_UFL_INPUTS = --ufl visual_lab/rf/measured/proto1.s2p --ufl-check visual_lab/rf/measured/proto1_flipped.s2p \
    --measured-on 2026-12-06
RF_DATA_CHECK = build/rf_check
# T3's network: rfm_design()'s values (tests/rf_design_network.conf), which the synthetic sweep is made
# from, so the check holds whatever network.conf says.
RF_DESIGN_INPUTS = --network tests/rf_design_network.conf --copper visual_lab/rf/antenna_copper.conf \
    --team visual_lab/rf/team_sweep.conf --team-values visual_lab/rf/team_values.conf
build/rf_data: tools/rf_data.c $(RF_MODEL)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tools/rf_data.c visual_lab/rf/rf_match.c -lm -o $@
build/rf_data_test: tests/rf_data_test.c visual_lab/rf/rf_data.c visual_lab/rf/rf_data.h
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/rf_data_test.c visual_lab/rf/rf_data.c -lm -o $@
build/rf_s1p_make: tests/rf_s1p_make.c $(RF_MODEL)
	@mkdir -p build
	$(CC) -I. $(PLATFORM_DEFINES) $(CFLAGS) tests/rf_s1p_make.c visual_lab/rf/rf_match.c -lm -o $@
.PHONY: rf_data check_rf_data
rf_data: build/rf_data
	./build/rf_data $(RF_DATA_INPUTS) $(RF_UFL_INPUTS) --out $(RF_DATA_FILE) --date $(shell date +%Y-%m-%d) $(ARGS)
check_rf_data: build/rf_data build/rf_data_test build/rf_s1p_make
	@mkdir -p $(RF_DATA_CHECK)
	./build/rf_data $(RF_DATA_INPUTS) --out $(RF_DATA_CHECK)/computed.rfdata --date check
	./build/rf_data_test $(RF_DATA_CHECK)/computed.rfdata
	./build/rf_data $(RF_DATA_INPUTS) $(RF_UFL_INPUTS) --out $(RF_DATA_CHECK)/ufl.rfdata --date check
	./build/rf_data_test $(RF_DATA_CHECK)/ufl.rfdata --ufl $(RF_DATA_CHECK)/computed.rfdata
	./build/rf_data $(RF_DATA_INPUTS) --ufl visual_lab/rf/measured/proto1_flipped.s2p --ufl-check visual_lab/rf/measured/proto1.s2p \
	    --measured-on 2026-12-06 --out $(RF_DATA_CHECK)/ufl_flipped.rfdata --date check
	./build/rf_data_test $(RF_DATA_CHECK)/ufl_flipped.rfdata --ufl $(RF_DATA_CHECK)/computed.rfdata
	./build/rf_data $(RF_DATA_INPUTS) --team none --out $(RF_DATA_CHECK)/noteam.rfdata --date check
	./build/rf_data_test $(RF_DATA_CHECK)/noteam.rfdata --noteam
	head -40 $(RF_DATA_CHECK)/computed.rfdata > $(RF_DATA_CHECK)/cut.rfdata
	./build/rf_data_test --refused $(RF_DATA_CHECK)/cut.rfdata
	./build/rf_data_test --refused $(RF_DATA_CHECK)/missing.rfdata
	./build/rf_data $(RF_DESIGN_INPUTS) --out $(RF_DATA_CHECK)/design.rfdata --date check
	for format in RI MA DB; do \
	    ./build/rf_s1p_make $$format > $(RF_DATA_CHECK)/synthetic_$$format.s1p && \
	    ./build/rf_data $(RF_DESIGN_INPUTS) --s1p $(RF_DATA_CHECK)/synthetic_$$format.s1p --measured-on check \
	        --out $(RF_DATA_CHECK)/measured_$$format.rfdata --date check && \
	    ./build/rf_data_test $(RF_DATA_CHECK)/measured_$$format.rfdata --measured $(RF_DATA_CHECK)/design.rfdata || exit 1; \
	done
	./build/rf_data $(RF_DATA_INPUTS) $(RF_UFL_INPUTS) --verify $(RF_DATA_FILE)
