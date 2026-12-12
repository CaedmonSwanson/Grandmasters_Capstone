# takeover-toggle.lists.mk - what lane takeover-toggle adds to the build's lists (CONTRACT.md 4.3).
#
# The presenter's override of the second display (the user's rule, 2026-12-06): while it is on, a
# slide with no view of its own shows the presentation card on the second CRT, which names the slide's
# section and title from the deck. So the deck's table (visual_lab/talk/talk_deck.c, pure C; it reads
# talk_text.c, which the second display already has) is compiled into the second display program of
# both projects too, and its header goes to the Pi 3B+ project.
SECONDARY_RENDER += visual_lab/talk/talk_deck.c
RPI3B_SHARED += visual_lab/talk/talk_deck.h
