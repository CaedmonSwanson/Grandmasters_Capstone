# game-view.lists.mk - lane game-view: the bot's search tree on the second CRT while it thinks.
#
# The search worker writes tree.bin, the top of its search as it grows (worker_tree.c, from the
# recorder); the game's search client (play/bot_search.c) reads it, the game puts it in the player
# view (play_game.c, PlayView.tree) and the second CRT draws it (secondary_player.c). live_tree.h
# is the file's layout, shared by the worker and the program.
# Read by the Makefile before any rule (only "+=" here, CONTRACT.md 4.3).
WORKER_PLAIN += visual_lab/live/worker_tree.c
WORKER_HEADERS += visual_lab/live/live_tree.h visual_lab/live/worker_tree.h
