#ifndef LAB_INSPECT_POSITION_H
#define LAB_INSPECT_POSITION_H
/* The search tree inspector's chess side (inspect lane). No raylib here: chess.h's WHITE and
 * BLACK clash with raylib's colours, so the renderer reaches the engine only through this file.
 *
 * Positions: the position of any recorded node is rebuilt by replaying the SAN moves of its
 * path with the handwritten engine (chess.c: generate_legal_moves, make_bot_move; read only)
 * from the turn's real root position. That root comes from the game itself:
 *   live game  the moves played so far, learnt from every LabLiveState the presentation sees
 *              (lab_inspect_note_live, each frame) and, for a turn not seen, from the session's
 *              turn files; replayed with bot_fight/rules.c from the initial position, as the
 *              worker plays them, so castling rights, en passant and the repetition history
 *              are the engine's own;
 *   recorded   the trace's "# opening" line (the moves from the initial position).
 * The replayed root is checked against the turn's root board. If the history is incomplete the
 * root is built from that board alone (castling rights from kings and rooks on their home
 * squares, no en passant, no repetition history) and LabInspect.exact_root is 0.
 *
 * Explanations come from the recorded data only (tree_view/trace.c's statuses, flags and
 * scores; search.c is the algorithm): the alpha-beta window of every node of the path is
 * rebuilt from the scores of the siblings searched before each move (siblings are recorded in
 * search order), and a pruned move is explained by the earlier sibling that cut its parent off
 * (main search) or by the quiescence search's SEE filter, recomputed with the engine's own
 * Static_Exchange_Eval on the replayed position. */
#include "trace_data.h"
#include "presentation.h"
#include "../live/live_data.h"
#include <stdbool.h>

/* chess.c's Zobrist keys and the piece tables, once (the calls below do it themselves; a program
 * that also plays moves with chess.c elsewhere calls this first, so both use the same keys). */
void lab_inspect_engine_init(void);
/* Live game: learn the moves of every turn from the states the presentation sees. Cheap;
 * call each frame with live_view_session() and live_view_state(). A new session forgets. */
void lab_inspect_note_live(const char *session,const LabLiveState *state);
/* The root the next explanations replay from: the live turn on screen (its root board), or
 * the recorded fixture (trace path: its "# opening" line and the .context.tsv board 0). */
void lab_inspect_root_live(unsigned turn,const char root_board[64]);
bool lab_inspect_root_recorded(const char *trace_path);
/* The talk's stored search (CONTRACT.md 5.18): the exact root from the game's moves (UCI, space
 * separated, from the initial position); false when they do not give root_board. The engine helpers
 * of bot.md 2.4 follow under LAB_INSPECT_ENGINE. */
bool lab_inspect_root_moves(const char *uci_moves,const char root_board[64]);
#ifdef LAB_INSPECT_ENGINE
/* The engine's side for the bot pages' cuts (bot.md 2.4): only for a file that includes chess.h first
 * and defines LAB_INSPECT_ENGINE (bot_cuts.c, its test). Thin wrappers of this file's own helpers. */
bool lab_engine_root(chess_state_t *out,bool *exact);              /* the root set by lab_inspect_root_* */
void lab_engine_san(const chess_state_t *s,chess_move_t m,const chess_move_list_t *moves,char text[16]);
bool lab_engine_find_move(chess_state_t *s,const char *san,chess_move_t *out);
bool lab_engine_in_check(chess_state_t *s);
void lab_engine_cells(const chess_state_t *s,char out[64]);
typedef struct { bool applicable,rejected,gives_check;int victim,attacker,see,result_after; } LabSeeInfo;
LabSeeInfo lab_engine_see(chess_state_t *s,chess_move_t m);       /* SEE_Quiesce's filter, search.c:600-625 */
#endif
/* Everything the second display shows for node id of the trace (out is cleared first; its
 * generation is left 0 for the caller). False: id is not a node of the trace. */
bool lab_inspect_explain(const Trace *trace,int id,LabInspect *out);
/* The engine's own move text check: trace.c's SAN of every legal move of the root position,
 * replayed along the path of id; the ply reached (= the node's ply when the whole path
 * replays). For tests and the measurement log. */
int lab_inspect_replay_depth(const Trace *trace,int id);
#endif
