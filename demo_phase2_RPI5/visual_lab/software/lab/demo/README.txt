DEMO / MAC AND PI 5

Run from chess_engine:
  make demo

The same 1024x768 layout runs on the Mac and the Pi 5 CRT
The window resizes with one shared drawing/input transform
All registered bots appear automatically after rebuilding
Pi 5 deployment and display settings live in demo/pi5
Only one demo can use a given state folder at a time

Default baseline:
  A: pc_tb_killer_TT_ID_PV_SEE, max depth 30, 2000 ms
  B: Stockfish 2000, 2000 ms
  One game at a time, the same opening as White then Black, then the next opening

CONTROLS

Space or PAUSE aborts the current search and holds the board
RESUME restarts that turn from the same position with a fresh time budget
Edit bot/depth/time selections, then APPLY / NEW to start them
Changing the matchup or limits resets its W/D/L totals
APPLY / NEW with unchanged settings starts a fresh game and retains totals
Shift +/- changes ten steps, zero local milliseconds means unlimited
Stockfish uses milliseconds, so its depth control is disabled
Escape closes the demo

The orange arrow marks A's color and the board always stays White-at-bottom
The left evaluation bar is always White-relative
The score in A's stats panel is A-relative
A's counters update during its search and stay held throughout B's turn
The timer bar follows whichever engine is currently thinking
Game endings stay visible briefly before infinite playback continues
An engine error pauses playback instead of starting a rapid error loop

FILES

demo/state.txt: saved matchup, limits, W/D/L and next reserved game ID
demo/games.tsv: global demo IDs linked to their individual PGN files
demo/searches_v2.tsv: final A counters per move, including TT hints and timers
Earlier searches.tsv files stay intact with their original column layout
bot_fight/results/run_*/: normal PGN, move timing TSV and summary recordings

Only two game records stay in memory, regardless of how long the demo runs
Restarting restores settings/totals and starts a new game, not a partial replay
Aborted games are recorded but excluded from W/D/L
Both stockfish/local matchups and local/local matchups use the same recorder

METRICS SHOWN NOW

Nodes/leaves/skipped children and all five TT counters come from BotStats
TT HITS is the existing tt_hits counter, which counts successful score returns
It is not a count of all matching table keys
The rate shown is tt_hits / (nodes_visited + tt_hits)
Your search returns from a TT hit before incrementing nodes_visited
TT HINTS counts matching TT entries offered to move ordering after score reuse failed
PV ordering may still take precedence, so this is not a count of time-saving events

SKIP is skipped children / (visited main nodes + TT hits + skipped children)
The percentage above the board uses (visited leaves + estimated pruned) / 30^max_depth
These estimates intentionally retain the same brute-force comparison as make run
Counts accumulate across iterative-deepening passes within the current move
TT NEW SLOTS means new slots this move, not total table occupancy across games
EVICT is evictions / (new slots + updates + evictions)

TT UPDATES includes refreshing a matching score or just its best-move hint
TT EVICTIONS counts replacing an occupied slot with a different position
An eviction does not tell us whether that removed entry would have been reused
Persistent tables keep old positions, so replacing one is often harmless
TT hits and evictions use different denominators and are not complementary
Move-only entries and useful TT move ordering are not counted as TT hits
Score reuse is also restricted by depth, bounds and the repetition-safety check

Nodes/s and us/main node include quiescence work in elapsed time
The nodes_visited counter itself does not count recursive quiescence calls
These are whole-search throughput measures, not function-entry timing

USEFUL SEARCHCONTEXT ADDITIONS FOR YOU TO CODE

Add these uint64_t fields if you want accurate first-move effectiveness:

  beta_cutoffs
  first_move_cutoffs
  cutoff_move_rank_total

In each maximizing/minimizing beta <= alpha branch, before break:
  ctx->beta_cutoffs++;
  if(child == 0) ctx->first_move_cutoffs++;
  ctx->cutoff_move_rank_total += child + 1;

Count every cutoff, including one on the last legal move
first_move_cutoffs / beta_cutoffs gives the first-move cutoff rate
cutoff_move_rank_total / beta_cutoffs gives the mean cutoff move rank
Include both TT search variants if both are used by your bots
Reset these per move alongside nodes_visited, not per ID iteration

For a true TT probe hit rate, also add tt_probes and tt_key_matches
Increment tt_probes at the table lookup and tt_key_matches on a nonempty key match
Keep tt_hits for useful score returns, so shallow/move-only matches stay distinct

The next most useful additions would be q_nodes, q_stand_pat_cutoffs and q_see_skips
Count q_nodes on quiescence entry and each pruning counter where it actually fires
Those distinguish main-search savings from quiescence savings

After those fields exist they also need publishing through bot_worker.c/h
This prototype deliberately leaves search.c and search.h unchanged

OPTIONAL COMMAND LINE

  make demo ARGS="--bot pc_tb_MVV_LVA_q --depth 5 --time-ms 0 --opponent 'Stockfish 2000' --opponent-ms 2000"
  make demo ARGS="--paused"

--fresh skips saved settings, --state-dir PATH isolates settings/log indexes
--headless --games N and --seconds N support bounded smoke runs
--capture PATH saves a frame for layout review
