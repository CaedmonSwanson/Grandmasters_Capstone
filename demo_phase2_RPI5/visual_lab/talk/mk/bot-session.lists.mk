# bot-session.lists.mk - what the stored search's tool adds to the build's lists (CONTRACT.md 4.3).
#
# Read before any rule (only "+=" here). build/talk_session (tools/talk_session.c, its rule in
# bot-session.rules.mk) is its own program, run by hand on each machine (bot.md 2.3), never by make
# check; the Pis build it, so the Linux check compiles it too.
LINUX_CHECK_TARGETS += build/talk_session
