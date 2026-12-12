# code-tool.rules.mk - the source viewer's copy tool (design code.md 2.5; CONTRACT.md 4.3).
#
# make software_view        walks the trees of visual_lab/software/plan.tsv, refreshes the copies of the
#                           outside trees and writes manifest.tsv and SOURCES.lock, then checks them
# make check_software_view  the check alone (exit 1 on a problem). Not in CHECKS (ruling 45): every lane adds
#                           files, and only the coordinator regenerates the manifest, at each merge and deploy.
.PHONY: software_view check_software_view
software_view:
	$(PYTHON) tools/software_view.py
check_software_view:
	$(PYTHON) tools/software_view.py --check
