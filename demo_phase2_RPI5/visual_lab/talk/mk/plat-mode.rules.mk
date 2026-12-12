# plat-mode.rules.mk - lane plat-mode's own target (CONTRACT.md 4.3), read at the end of the Makefile.
#
#   make check_mode   tests/mode_test.py: where the Pi 5's mode comes from (--mode, make talk /
#                     make show / make play, display.ini, the default) and what a word that is not
#                     a mode does; each mode's program arguments; make talk's kept choice; the
#                     lines make status adds; the launcher's and mac_show.py's use of the module
#                     (the talk's state folder, lingering); and that make -n talk, show and play on
#                     a Pi print the choice and the restart and nothing else. Python, standard
#                     library; no window, no program started, nothing written outside a scratch folder.
.PHONY: check_mode
check_mode:
	$(PYTHON) tests/mode_test.py
