# rf-antenna.rules.mk - the antenna coil from its copper, and the team's own RF data as small extracts
# (rf.md 2.3, CONTRACT.md 5.19, DECISIONS 12).
#
#   make rf_antenna     tools/rf_antenna.py: visual_lab/rf/antenna_copper.conf again from the board's copper
#                       (rfid.pcbviz): inductance, resistance at DC and 13.56 MHz, the pours; about two minutes.
#   make check_rf_antenna   its checks (rf.md 2.3): 1513 and 1539 nH, a square loop and two turns against
#                       independent sums, 1.032 / 1.103 / 1.574 ohm (about ten seconds; a dev tool, not in make check).
#   make rf_team        tools/rf_team.py: visual_lab/rf/team_sweep.conf again from the team's Qucs
#                       result (RF_TEAM_DAT; it stays outside the repository), then its check:
#                       Zin at the carrier, the peak of dB(S[4,3]), its level at the carrier, its 3 dB
#                       points. Without the dataset it says so and writes nothing.
#   make check_rf_team  the committed extract's figures; compared with a fresh extract when the
#                       dataset is on this machine (not in make check: the dataset is not in git).
# visual_lab/rf/team_values.conf is typed by hand from the work sheets: tools/rf_team.py --sheets FILE.xlsx
# prints their cells.
# Read at the end of the Makefile, when every list is complete.
RF_TEAM_DAT ?= ../../final/team_data/antenna_prj/100-differential.dat
.PHONY: rf_antenna check_rf_antenna rf_team check_rf_team
rf_antenna:
	$(PYTHON) -B tools/rf_antenna.py --out visual_lab/rf/antenna_copper.conf
check_rf_antenna:
	$(PYTHON) -B tools/rf_antenna.py --check
rf_team:
	$(PYTHON) -B tools/rf_team.py --dat "$(RF_TEAM_DAT)" --out visual_lab/rf/team_sweep.conf
	$(PYTHON) -B tools/rf_team.py --check --dat "$(RF_TEAM_DAT)"
check_rf_team:
	$(PYTHON) -B tools/rf_team.py --check --dat "$(RF_TEAM_DAT)"
