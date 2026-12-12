#ifndef LAB_PRESENTATION_H
#define LAB_PRESENTATION_H

#include <stdint.h>
#include "vga_signal_data.h"
#include "acquisition_model.h"

/* Presentation data only: no graphics handles or process pointers. The local
 * dual-window runner transports this snapshot through shared memory. A future
 * network transport can serialize the same state without changing the views.
 * This native struct is deliberately NOT a network wire protocol. */
#define LAB_TREE_SECONDS 40.0
#define LAB_SNAPSHOT_VERSION 13u /* 10: LabInspect (the search tree inspector); 11: LabBoardIO (the live control board); 12: PlayView (play mode);
                                  * 13: talk mode: LabSecond, PlayView's player fields, PlayOptions.bot; PlayView.tree and bot_total
                                  * (link minor 5) travel at PLAY's end, which an older peer skips and a newer one reads as absent */
#define LAB_RFID_SECONDS 64.0
#define LAB_SCAN_SECONDS 23.0
#define LAB_SYSTEM_SECONDS 122.0
#define LAB_PLAYLIST_SECONDS (LAB_TREE_SECONDS + LAB_RFID_SECONDS + LAB_SCAN_SECONDS + LAB_SYSTEM_SECONDS)
enum { LAB_PHASE_TREE, LAB_PHASE_RFID, LAB_PHASE_SCAN, LAB_PHASE_SYSTEM };
/* The talk (phase2_primary --talk): what the second display shows, and the slide's clock it
 * follows (CONTRACT.md 5.13). The old loops send a zero-filled snapshot, so 0 means "as before". */
enum { LAB_SECOND_AUTO = 0,   /* the old loops: the game when a PLAY section is there, else the companion for `time` */
       LAB_SECOND_PLAYER,     /* talk: the player's game */
       LAB_SECOND_TIMELINE,   /* talk, take-over on a window slide: the old companion for `time` */
       LAB_SECOND_PAGE };     /* talk, take-over on a page slide: the page companion `companion` */
typedef struct {
    int32_t view;          /* LAB_SECOND_* */
    int32_t companion;     /* PAGE: TALK_COMPANION_* (16 and up); else 0 */
    uint32_t epoch;        /* +1 at every change of slide, view or clock base */
    uint64_t base_us;      /* the master's clock (link_now_us) at base_seconds */
    double base_seconds;   /* the slide's clock then: seconds since the slide was entered */
    double rate;           /* 1 running, 0 held, paused or warming */
    int32_t slide, slides; /* place in the deck (0-based) and its length; 0, 0: not known */
    char slide_id[24];     /* "rfid_smith"; "": not known */
} LabSecond;
/* Cumulative SearchContext counters captured at completed ID iterations.
 * Times are measured recording seconds, never animation/replay seconds. */
typedef struct {
    uint64_t nodes_visited,nodes_pruned,leaves_visited,estimated_leaves_pruned;
    uint64_t tt_nodes,tt_hits,tt_hints,tt_updates,tt_evictions;
    uint64_t table_count,table_bytes;
    double seconds,iteration_seconds,last_iteration_seconds,budget_seconds,overrun_seconds;
    int time_ms,current_depth,completed_depth,budget_active,available;
} LabSearchStats;

/* ---- inspect lane: the search tree inspector ------------------------------------------
 * A node of the search tree clicked on the primary (tree phase), everything the second
 * display shows about it (secondary_inspect.c). Filled by the primary from the recorded
 * search (inspect_position.c); travels in the STATE section INSPECT only while active. */
#define LAB_INSPECT_PATH_CHARS 520
#define LAB_INSPECT_LINES 8
#define LAB_INSPECT_LINE_CHARS 120
enum { LAB_INSPECT_ROOT=1, LAB_INSPECT_SEARCHED, LAB_INSPECT_PRUNED, LAB_INSPECT_TT, LAB_INSPECT_LEAF,
       LAB_INSPECT_QUIESCENCE, LAB_INSPECT_UNKNOWN, LAB_INSPECT_TERMINAL, LAB_INSPECT_ABORTED };
typedef struct {
    int32_t active;            /* 1: a node is selected (the inspector replaces the board view) */
    uint32_t generation;       /* a new selection changes it (restarts the eval animation) */
    int32_t kind;              /* LAB_INSPECT_* */
    int32_t eval_view;         /* 1: a final position: show the static evaluation (eval_view.h) */
    int32_t ply,depth;         /* actual chess ply; the search depth (iteration) of this record */
    int32_t status,flags;      /* the recorder's (tree_view/trace.h) */
    int32_t score;             /* White-relative centipawns; 40000 = no recorded score */
    int32_t eval_cp;           /* the engine's static evaluation of the position (piece_table_eval) */
    int32_t children,searched,skipped; /* recorded children; of them searched, never searched */
    int32_t side_to_move;      /* 0 White, 1 Black, in the position at the node */
    int32_t move_from,move_to; /* the move that led here, -1 for the root */
    int32_t depths_mask;       /* bit d: search depth d recorded this move path */
    int32_t exact_root;        /* 0: castling/en passant of the root were inferred from the board */
    char board[64];            /* the position at the node, presentation.h's cell format */
    char san[20];              /* the move that led here ("" for the root) */
    char path[LAB_INSPECT_PATH_CHARS]; /* SAN from the root, space separated */
    char headline[LAB_INSPECT_LINE_CHARS]; /* one line: what this node is */
    char lines[LAB_INSPECT_LINES][LAB_INSPECT_LINE_CHARS]; /* the explanation, plain words */
} LabInspect;

/* ---- control board lane: the sensor control board, live ------------------------------
 * The board's PSoC 6 reports every input edge, I2C transaction and output change over its
 * KitProg3's USB-UART (visual_lab/board_io/PROTOCOL.txt). The primary reads the port
 * (board_io/board_link.c), keeps the board's state and the newest events here, and sends
 * them to the secondary in the STATE section BOARDIO. Nothing is modeled: with no board
 * there are no events, and status says why. Events carry a sequence number so a display
 * that missed a STATE can tell (the secondary keeps its own longer history). */
#define LAB_BOARD_EVENTS 24   /* the newest events in each snapshot */
#define LAB_BOARD_RAW 40      /* the received line, as text, for the raw log (truncated) */
enum { LAB_BOARD_ABSENT=0,    /* no KitProg3 serial port on this machine */
       LAB_BOARD_PORT,        /* the port is open but no line arrived in the last 2 s (target unpowered? other firmware?) */
       LAB_BOARD_LIVE };      /* lines are arriving (heartbeat every 500 ms) */
enum { LAB_BEV_HELLO=1, LAB_BEV_HEARTBEAT, LAB_BEV_ENC, LAB_BEV_DETENT, LAB_BEV_BUTTON, LAB_BEV_I2C,
       LAB_BEV_LEDS, LAB_BEV_DIGITS, LAB_BEV_ERROR,
       LAB_BEV_SENT };        /* a command the Pi sent to the board (raw holds it) */
enum { LAB_BOARD_BTN_DIAL=0, LAB_BOARD_BTN_S400=1, LAB_BOARD_BTN_S900=2 };
/* leds:    bit 0 D401 (beside SW400), bit 1 D900 (beside SW900), bit 2 D510 (beside the dial)
 * buttons: bit 0 the dial's push switch (SW500), bit 1 SW400, bit 2 SW900; 1 = held
 * segments: bit 0 A .. bit 6 G, bit 7 DP; 1 = lit */
typedef struct {
    uint32_t seq;             /* assigned by the primary: +1 per event since it started (0: none) */
    uint32_t board_us;        /* the PSoC's microsecond clock at the event (32-bit, wraps) */
    double host_seconds;      /* the primary's monotonic clock (GetTime) when the line arrived */
    int32_t value;            /* DETENT, DIGITS, HELLO, HEARTBEAT: the number on the displays */
    uint16_t duration_us;     /* I2C: time on the bus */
    uint8_t kind;             /* LAB_BEV_* */
    uint8_t a,b,c;            /* ENC: a = A<<1|B after the edge. DETENT: a = 1 clockwise step up, 2 down.
                               * BUTTON: a = LAB_BOARD_BTN_*, b = 1 pressed / 0 released.
                               * I2C: a = 7-bit address, b = bytes written (register first), c = 1 all ACKed.
                               * LEDS: a = led bits. HELLO: a = expanders found (bit n = 0x20+n).
                               * HEARTBEAT: a = leds, b = buttons, c = A<<1|B. */
    uint8_t data[6];          /* I2C: the bytes written. DIGITS: segments of DS800..DS803 in data[0..3] */
    char raw[LAB_BOARD_RAW];  /* the line as received (no newline) */
} LabBoardEvent;
typedef struct {
    int32_t status;           /* LAB_BOARD_* */
    int32_t value;            /* the number on DS800-DS803, -1 until the board said */
    uint8_t segments[4];      /* lit segments of DS800..DS803 */
    uint8_t leds,buttons;     /* bits as above */
    uint8_t enc_ab;           /* the encoder's A<<1|B */
    uint8_t expanders;        /* from HELLO: bit n = a TCA9534 answered at 0x20+n (0xF1 expected) */
    uint32_t i2c_writes,i2c_errors; /* the board's own counters (heartbeat) */
    uint32_t lines,bad_lines; /* lines the primary parsed / could not */
    double last_seconds;      /* host time of the newest line (0: none since start) */
    char firmware[24];        /* from HELLO ("ece453-ctl 1") */
    char port[48];            /* the serial port in use ("" when none) */
    uint32_t count;           /* events[0..count-1] are valid, oldest first, newest last */
    LabBoardEvent events[LAB_BOARD_EVENTS];
} LabBoardIO;

/* Play mode (visual_lab/play): a person plays the bot on the real chessboard. The
 * game (play_game.c) fills a PlayView for the screens: play_screen.c draws it on the
 * primary, and the secondary draws the same from the snapshot's PLAY section. */
typedef enum {
    PLAY_IDLE,          /* no game yet */
    PLAY_SETUP,         /* NEW GAME: choose the options, set up the board, then START */
    PLAY_YOUR_TURN,     /* the player's clock runs; GO plays the move shown in green */
    PLAY_BOT_THINKING,  /* the bot searches; the digits count its time down */
    PLAY_BOT_MOVE,      /* the bot's move shows in red until the player makes it on the board */
    PLAY_PUT_BACK,      /* after UNDO: put the pieces back as shown */
    PLAY_OVER,          /* checkmate, a draw, or the player's time ran out */
} PlayPhase;
enum { PLAY_WHITE = 0, PLAY_BLACK = 1 };   /* chess.h's WHITE and BLACK (raylib has colours by those names) */
enum { PLAY_EVAL_NONE = 0, PLAY_EVAL_STATIC, PLAY_EVAL_SEARCH };
enum { PLAY_RESULT_NONE = 0, PLAY_RESULT_PLAYER, PLAY_RESULT_BOT, PLAY_RESULT_DRAW };
enum { PLAY_HELD_NO = 0, PLAY_HELD_TAKEOVER, PLAY_HELD_INPUT_SLIDE };
/* The visitor's set-up with the input board (lane game-settings): the setting the dial turns. */
enum { PLAY_ROW_NONE = 0, PLAY_ROW_BOT, PLAY_ROW_COLOR, PLAY_ROW_CLOCK, PLAY_ROW_THINK, PLAY_ROW_DEPTH };   /* DEPTH: link minor 7 */
#define PLAY_ROWS 5
#define PLAY_TAKEN_MAX 16          /* a side can lose 15 pieces; the last byte is always 0 */
#define PLAY_BOT_NAME_CHARS 24
#define PLAY_BOT_FUNCTION_CHARS 64
#define PLAY_BOT_LINE_CHARS 96
/* The top of the bot's search tree while it thinks (the worker's tree.bin, visual_lab/live/live_tree.h):
 * the root's moves in the engine's search order, each with what the search has found for it so far. A
 * move the depth in progress has not reached yet keeps the newest completed depth's row (PLAY_TREE_OLDER). */
#define PLAY_TREE_MOVES 48
enum { PLAY_TREE_WAITING = 0, PLAY_TREE_SEARCHING, PLAY_TREE_DONE };
enum { PLAY_TREE_EXACT = 0, PLAY_TREE_AT_MOST, PLAY_TREE_AT_LEAST };   /* score is the value, or a White-relative bound */
enum { PLAY_TREE_BEST = 1, PLAY_TREE_TABLE = 2, PLAY_TREE_OLDER = 4 };  /* flags: best so far; from the table; the depth before's */
typedef struct {
    char san[8];            /* the move, SAN without + or # */
    int16_t score;          /* DONE: White-relative centipawns, held to +-32000 (mate +-(32000 - plies)) */
    uint8_t state, bound, flags, depth;   /* PLAY_TREE_*; the depth this row's result comes from */
    uint8_t replies;        /* the opponent's replies generated below it */
    uint8_t searched, cut;  /* of them searched (the one being searched now included); never searched, cut off */
    int8_t best_reply;      /* the best searched reply, its index in search order (-1: none) */
    uint32_t positions;     /* positions the engine entered below it in its depth (main search and quiescence) */
} PlayTreeMove;
typedef struct {
    int32_t depth;          /* the depth being searched (0: no tree) */
    int32_t completed;      /* the newest completed depth (0: none yet) */
    uint8_t count, more;    /* rows in move[]; root moves beyond them */
    int8_t searching;       /* the row being searched now (-1: none) */
    uint32_t positions;     /* positions below the root in `depth` so far */
    uint32_t completed_positions;   /* ...in the completed depth */
    PlayTreeMove move[PLAY_TREE_MOVES];
} PlayTree;
typedef struct {
    int32_t color;          /* the player's side: PLAY_WHITE or PLAY_BLACK */
    int32_t clock_minutes;  /* the player's time for the whole game; 0 = no limit */
    int32_t bot_seconds;    /* the bot's thinking time for each move, 1-99 (a fixed-depth bot has none: kept, unused) */
    int32_t bot;            /* index into play_bots.c; 0 is the strongest and the default */
    int32_t depth;          /* the bot's search depth limit, 1-16 (0: the bot's own default; link minor 7) */
} PlayOptions;
/* PlayView.bot_flags (link minor 8): UNTIMED, a fixed-depth bot: it has no time limit (its thinking time is
 * greyed out, it searches to its depth however long it takes); ELO_FLOOR, its depth is past the estimates'
 * deepest: bot_elo is a floor, shown "EST. 1575+". */
enum { PLAY_BOT_UNTIMED = 1, PLAY_BOT_ELO_FLOOR = 2 };
typedef struct {            /* everything the play screen shows */
    int32_t phase;          /* PlayPhase */
    PlayOptions options;
    uint8_t board[64];      /* the diagram: the game's position (SETUP: what the board reads) */
    uint64_t sensed;        /* squares the chessboard can read (the others are drawn dimmed) */
    uint64_t red, green;    /* the square LEDs right now: the diagram shows them too */
    uint64_t wrong;         /* squares that disagree with the diagram */
    int32_t last_from, last_to;  /* the last move made, or -1 */
    char title[48];         /* "YOUR MOVE", "ILLEGAL MOVE"... */
    char detail[160];       /* a sentence below it */
    uint8_t alert;          /* the title flashes: something on the board is wrong */
    uint8_t timed;          /* the player has a clock... */
    double clock;           /* ...with this many seconds left */
    double bot_left;        /* while the bot thinks: its seconds left (0 for a bot with no time limit) */
    char moves[1600];       /* the game so far: "1. e4 e5 2. Nf3 ..." */
    char seg[8];            /* what the 7-segment digits show ("" blank) */
    uint32_t lamps;         /* the input board's lamps: bit 1 = the lamp beside GO */
    uint8_t can_start, can_undo;
    uint8_t input_board;    /* the input board answers on its serial port */
    uint8_t chessboard_online;  /* the chessboard answers through it */
    int32_t squares_sensed; /* how many squares have a working reader */
    /* The talk's player view (second.md 2.2, game.md 2.4; CONTRACT.md 5.13). */
    int32_t game_id;        /* +1 each time a game starts; 0: not known */
    int32_t move_count;     /* plies played, 0-512 */
    int32_t result;         /* PLAY_RESULT_*, valid in PLAY_OVER */
    uint8_t in_check;       /* 1: the side to move in the diagram is in check */
    uint8_t side_to_move;   /* PLAY_WHITE or PLAY_BLACK, in the diagram's position */
    uint8_t held;           /* PLAY_HELD_*: the talk has stopped the player's clock */
    uint8_t taken[2][PLAY_TAKEN_MAX];  /* taken[PLAY_WHITE]: pieces White captured, in order; 0 ends the list */
    int32_t eval_source;    /* PLAY_EVAL_* */
    int32_t eval_cp;        /* centipawns, + = White ahead; mate = +-(32000 - plies to mate) */
    int32_t eval_depth;     /* SEARCH: the completed depth of that score */
    char bot_name[PLAY_BOT_NAME_CHARS];          /* empty: the bots have no short names (the screens show bot_function) */
    char bot_function[PLAY_BOT_FUNCTION_CHARS];  /* its C function */
    int32_t bot_depth;      /* newest search of this game: last completed depth */
    int32_t bot_working;    /* while thinking: the depth being searched */
    int32_t bot_depth_cap;  /* the deepest the bot may go */
    uint64_t bot_nodes;     /* positions searched: running while it thinks, the whole search's after */
    uint64_t bot_tt_hits;   /* table hits at bot_depth */
    double bot_nps;         /* positions a second of the same search */
    double bot_used;        /* seconds the last finished search took, wall clock */
    char bot_line[PLAY_BOT_LINE_CHARS];          /* best line of bot_depth: SAN, spaces, the bot's move first */
    /* link minor 5 (lane game-view): the second CRT's search tree, and the bot's time in this game */
    double bot_total;       /* seconds the bot has thought in this game, its moves together */
    PlayTree tree;          /* while the bot thinks: its search's tree (depth 0 otherwise) */
    /* link minor 6 (lane game-settings) */
    uint8_t setup_row;      /* PLAY_ROW_*: in set-up, the setting the input board's dial turns (NONE: the dial does nothing) */
    /* link minor 7 (lane bots-dial): options.depth travels here, and the bot's ballpark Elo estimate */
    int32_t bot_elo;        /* play_bot_elo for the bot, its depth limit and its time (0: not known) */
    /* link minor 8 (lane bots-depth) */
    uint8_t bot_flags;      /* PLAY_BOT_UNTIMED, PLAY_BOT_ELO_FLOOR */
    double bot_elapsed;     /* while the bot thinks: the seconds it has thought on this move */
} PlayView;

typedef struct {
    uint32_t version;
    int phase, paused;
    double time, phase_time, playback_rate;
    double rfid_delta_reference;
    int inspected_board; /* Reserved for compatibility; navigation keeps this -1. */
    uint32_t navigation_generation; /* Explicit seeks; pause/resume does not change it. */
    int manual_layer; /* -1 automatic, 0 all copper, 1..4 isolated (including absent). */
    uint32_t resume_generation; /* A resume closes the companion's local explorer. */
    VgaTelemetry vga;
    AcqSnapshot acquisition;
    /* Board cells: a1=0, h8=63. ASCII P/N/B/R/Q/K, lowercase black, space empty. */
    char root_board[64], board[64], final_board[64], pv_board[11][64];
    char pv_san[10][20], bot_white[64], bot_black[64];
    int search_max_depth, live_game, search_waiting, game_turn;
    double tree_duration;
    char detected_san[20], own_move_san[20], live_status[160];
    int root_side, move_from, move_to, current_ply, iteration, score_cp;
    int candidates, visited, cutoffs, root_moves, pv_length;
    LabSearchStats stats;
    int scan_index; /* Number of squares revealed, rank 8 left-to-right first. */
    LabInspect inspect; /* inspect lane: the selected tree node (active 0: none) */
    LabBoardIO live_board; /* control board lane: the live sensor control board (status 0: none) */
    int32_t play_mode;     /* a game exists: the PLAY section travels (--play, and always in --talk) */
    PlayView play;
    LabSecond second;      /* the talk: what the second display shows (view AUTO in the old loops) */
} LabSnapshot;

static inline int lab_scan_square(int scan_order) {
    return acq_square_for_batch(scan_order/4,scan_order%4);
}
static inline int lab_scan_count(double phase_time) {
    return acq_scan_count(phase_time-5.0);
}
#endif
