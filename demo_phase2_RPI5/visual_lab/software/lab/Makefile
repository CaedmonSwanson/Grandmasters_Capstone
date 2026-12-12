CC = cc
CFLAGS = -std=c11 -O2 -g -Wall -Wextra

# First build downloads and builds pinned raylib locally.
# Override with: make run RAYLIB_DIR=/path/to/raylib/src
RAYLIB_DIR ?= vendor/raylib/src
RAYLIB = $(RAYLIB_DIR)/libraylib.a
CPPFLAGS += -I$(RAYLIB_DIR)
CPPFLAGS += -I.

.DEFAULT_GOAL := all
# make rebuilds this included list when a source changes. The run targets
# also scan explicitly, so new files anywhere under bots/ are discovered.
-include build/bot_sources.mk
# Helper modules used by bots, without their own BotInterface entry point.
BOT_EXTRA_SOURCES ?= piece_tables.c
BOT_EXTRA_OBJECTS = $(patsubst %.c,build/bots/%.o,$(sort \
    $(filter-out search.c,$(BOT_SOURCES)) $(BOT_EXTRA_SOURCES)))

build/bot_sources.mk: tools/discover_bots.py $(wildcard *.c bots/*.c bots/*/*.c) | build
	python3 tools/discover_bots.py

build/bot_registry.c: build/bot_sources.mk
	python3 tools/discover_bots.py

build/bot_registry.o: build/bot_registry.c bot_registry.h search.h chess.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/bots/%.o: %.c chess.h search.h
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -finstrument-functions -c $< -o $@

build/bots/piece_tables.o: piece_tables.h

ifeq ($(shell uname -s),Darwin)
LDLIBS = -framework Cocoa -framework IOKit -framework OpenGL -framework CoreVideo
else
LDLIBS = -lGL -lm -lpthread -ldl -lrt -lX11
endif

OBJECTS = build/main.o build/ui.o build/pieces.o build/bot_worker.o \
          build/chess.o build/search_ui.o build/bot_registry.o $(BOT_EXTRA_OBJECTS)
APP = build/chess_debug

.PHONY: all run clean app_bundle
all: $(APP)

ifeq ($(shell uname -s),Darwin)
# A small macOS bundle gives the window a name and makes it accessible to
# native app tools. Workers still run this exact same C executable.
run:
	python3 tools/discover_bots.py
	$(MAKE) app_bundle
	./build/ECE453ChessLab.app/Contents/MacOS/chess_debug

app_bundle: $(APP) Info.plist
	mkdir -p build/ECE453ChessLab.app/Contents/MacOS
	cp $(APP) build/ECE453ChessLab.app/Contents/MacOS/chess_debug
	cp Info.plist build/ECE453ChessLab.app/Contents/Info.plist
	codesign --force --sign - build/ECE453ChessLab.app
else
run:
	python3 tools/discover_bots.py
	$(MAKE) $(APP)
	./$(APP)
endif

$(APP): $(OBJECTS) $(RAYLIB)
	$(CC) $(CFLAGS) $(OBJECTS) $(RAYLIB) $(LDLIBS) -o $@

build/main.o: main.c chess.h search.h ui.h bot_worker.h bot_registry.h pieces.h $(RAYLIB_DIR)/raylib.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/ui.o: ui.c ui.h bot_worker.h bot_registry.h chess.h search.h pieces.h $(RAYLIB_DIR)/raylib.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/bot_worker.o: bot_worker.c bot_worker.h bot_registry.h chess.h search.h | build
	$(CC) $(CFLAGS) -c $< -o $@

# Sampling hooks keep live stats out of your handwritten search source.
# Only this UI build has instrumentation; chess.c is built normally.
build/search_ui.o: search.c search.h chess.h piece_tables.h Makefile | build
	$(CC) $(CFLAGS) -finstrument-functions -c $< -o $@

build/pieces.o: pieces.c pieces.h $(RAYLIB_DIR)/raylib.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/chess.o: chess.c chess.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(RAYLIB): tools/setup_raylib.py
	python3 tools/setup_raylib.py "$(RAYLIB_DIR)"

# Source prerequisites must bootstrap too, before the first C compilation.
$(RAYLIB_DIR)/raylib.h: | $(RAYLIB)
	@test -f "$@"

.PHONY: deps
deps: $(RAYLIB) opponents

build:
	mkdir -p build

clean:
	rm -f $(OBJECTS) $(APP) $(PERF_OBJECTS) build/chess_perf build/chess_rules
	rm -f $(FIGHT_OBJECTS) build/chess_bot_fight build/bot_fight_test
	rm -f build/play_test build/concurrency_bench
	rm -f $(DEMO_OBJECTS) build/chess_demo build/demo_test build/crt_test
	rm -f $(TREE_OBJECTS) build/tree/search.o build/tree/worker.o build/tree/generated.stamp build/chess_tree

# Same worker and bot registry in both apps; only the front end differs.
FIGHT_SOURCES = $(wildcard bot_fight/*.c)
FIGHT_OBJECTS = $(patsubst %.c,build/%.o,$(FIGHT_SOURCES))
FIGHT_COMMON = build/ui.o build/pieces.o build/bot_worker.o build/chess.o \
               build/search_ui.o build/bot_registry.o $(BOT_EXTRA_OBJECTS)

build/bot_fight/%.o: bot_fight/%.c $(wildcard bot_fight/*.h) \
                   chess.h search.h bot_worker.h bot_registry.h ui.h | build
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/chess_bot_fight: $(FIGHT_OBJECTS) $(FIGHT_COMMON) $(RAYLIB)
	$(CC) $(CFLAGS) $(FIGHT_OBJECTS) $(FIGHT_COMMON) $(RAYLIB) $(LDLIBS) -o $@

.PHONY: bot_fight fight_bundle opponents
opponents:
	python3 tools/setup_opponents.py

bot_fight:
	python3 tools/discover_bots.py
	$(MAKE) opponents fight_bundle
ifeq ($(shell uname -s),Darwin)
	./build/ECE453BotFight.app/Contents/MacOS/bot_fight $(ARGS)
else
	./build/chess_bot_fight $(ARGS)
endif

ifeq ($(shell uname -s),Darwin)
fight_bundle: build/chess_bot_fight bot_fight/Info.plist
	mkdir -p build/ECE453BotFight.app/Contents/MacOS
	cp build/chess_bot_fight build/ECE453BotFight.app/Contents/MacOS/bot_fight
	cp bot_fight/Info.plist build/ECE453BotFight.app/Contents/Info.plist
	# Refresh the local signature after replacing the bundled executable.
	codesign --force --sign - build/ECE453BotFight.app
else
fight_bundle: build/chess_bot_fight
endif

# Optional local-only benchmarks and rule tests.
-include Makefile.dev

# CRT-sized infinite demo, sharing the existing match and search workers
DEMO_OBJECTS = build/demo/main.o build/demo/session.o build/demo/view.o build/demo/crt_viewport.o
DEMO_BACKEND = build/bot_fight/session.o build/bot_fight/rules.o build/bot_fight/catalog.o build/bot_fight/uci.o build/bot_fight/reports.o

build/demo/%.o: demo/%.c demo/demo.h demo/crt_viewport.h bot_fight/session.h ui.h bot_worker.h $(RAYLIB_DIR)/raylib.h | build
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/chess_demo: $(DEMO_OBJECTS) $(DEMO_BACKEND) $(FIGHT_COMMON) $(RAYLIB)
	$(CC) $(CFLAGS) $(DEMO_OBJECTS) $(DEMO_BACKEND) $(FIGHT_COMMON) $(RAYLIB) $(LDLIBS) -o $@

.PHONY: demo demo_bundle
demo:
	python3 tools/discover_bots.py
	$(MAKE) opponents demo_bundle
ifeq ($(shell uname -s),Darwin)
	./build/ECE453Demo.app/Contents/MacOS/chess_demo $(ARGS)

demo_bundle: build/chess_demo demo/Info.plist
	mkdir -p build/ECE453Demo.app/Contents/MacOS
	cp build/chess_demo build/ECE453Demo.app/Contents/MacOS/chess_demo
	cp demo/Info.plist build/ECE453Demo.app/Contents/Info.plist
	codesign --force --sign - build/ECE453Demo.app
else
	@if test -r /proc/device-tree/model && grep -aq 'Raspberry Pi 5' /proc/device-tree/model; then \
		python3 demo/pi5/launcher.py $(ARGS); \
	else ./build/chess_demo $(ARGS); fi
demo_bundle: build/chess_demo
endif

.PHONY: crt_test
crt_test: build/crt_test

build/crt_test: demo/pi5/crt_test.c build/demo/crt_viewport.o $(RAYLIB)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Idemo $^ $(LDLIBS) -o $@

# Tree inspection builds an instrumented copy, leaving search.c unchanged
TREE_OBJECTS = build/tree_view/main.o build/tree_view/view.o build/tree_view/layout.o build/tree_view/trace.o
TREE_COMMON = build/tree/search.o build/tree/worker.o build/chess.o build/ui.o build/pieces.o build/bot_registry.o build/bot_fight/rules.o $(BOT_EXTRA_OBJECTS)

build/tree/generated.stamp: tree_view/instrument.py search.c search.h bot_worker.c tree_view/trace.h | build
	python3 tree_view/instrument.py
	touch $@

build/tree/search.o: build/tree/generated.stamp piece_tables.h chess.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -finstrument-functions -c build/tree/search.c -o $@

build/tree/worker.o: build/tree/generated.stamp bot_worker.h bot_registry.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c build/tree/worker.c -o $@

build/tree_view/%.o: tree_view/%.c tree_view/app.h tree_view/trace.h bot_worker.h search.h chess.h $(RAYLIB_DIR)/raylib.h | build
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build/chess_tree: $(TREE_OBJECTS) $(TREE_COMMON) $(RAYLIB)
	$(CC) $(CFLAGS) $(TREE_OBJECTS) $(TREE_COMMON) $(RAYLIB) $(LDLIBS) -o $@

.PHONY: tree tree_bundle
tree:
	python3 tools/discover_bots.py
	$(MAKE) tree_bundle
ifeq ($(shell uname -s),Darwin)
	./build/ECE453SearchTree.app/Contents/MacOS/chess_tree $(ARGS)

tree_bundle: build/chess_tree tree_view/Info.plist
	mkdir -p build/ECE453SearchTree.app/Contents/MacOS
	cp build/chess_tree build/ECE453SearchTree.app/Contents/MacOS/chess_tree
	cp tree_view/Info.plist build/ECE453SearchTree.app/Contents/Info.plist
	codesign --force --sign - build/ECE453SearchTree.app
else
	./build/chess_tree $(ARGS)
tree_bundle: build/chess_tree
endif

.PHONY: tree_check
tree_check: build/chess_tree build/search_ui.o build/bot_worker.o
	$(CC) $(CPPFLAGS) $(CFLAGS) tree_view/check_search.c build/tree_view/trace.o build/search_ui.o build/bot_worker.o build/chess.o build/bot_registry.o build/bot_fight/rules.o $(BOT_EXTRA_OBJECTS) $(LDLIBS) -o build/tree/check_plain
	$(CC) $(CPPFLAGS) $(CFLAGS) -DCHECK_TRACED tree_view/check_search.c build/tree_view/trace.o build/tree/search.o build/bot_worker.o build/chess.o build/bot_registry.o build/bot_fight/rules.o $(BOT_EXTRA_OBJECTS) $(LDLIBS) -o build/tree/check_traced
	./build/tree/check_plain > build/tree/plain.txt
	./build/tree/check_traced > build/tree/traced.txt
	diff -u build/tree/plain.txt build/tree/traced.txt
	./build/chess_tree --headless --depth 5 --time-ms 0 --opening "e2e4 e7e5 g1f3"
	./build/chess_tree --headless --depth 30 --time-ms 50 --nodes 100000 --opening "d2d4 d7d5 c2c4"
	./build/chess_tree --headless --depth 30 --time-ms 50 --opening "d2d4 d7d5 c2c4"

# Source-based PCB explorer and 3D search / RFID presentation experiments.
include visual_lab/Makefile
