# eng-python.rules.mk - the python-chess side of the engine benchmark (tools/engine_python.py; engine.md 2.3).
#
#   make engine_python [ARGS=...]   the same 1,000,000 positions walked with python-chess: config/engine_python.txt;
#                                   on this Mac also visual_lab/talk/data/engine_python_mac.txt. ENGINE_PYTHON and
#                                   ENGINE_CHESS_PATH choose the interpreter and the chess package (tools/engine_bench.sh)
# python-chess is GPL-3: it is never in this repository. Read at the end of the Makefile.
.PHONY: engine_python
engine_python:
	tools/engine_bench.sh python $(ARGS)
