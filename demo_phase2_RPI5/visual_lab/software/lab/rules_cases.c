#include "rules_test.h"

/* All moves use UCI coordinates: a1=0 in your engine, and promotion has a
   suffix q/r/b/n. No SAN parser is needed. Most cases have 0-8 test moves.
   setup replays legal moves BEFORE assertions, preserving real history.

   actions: e2e4 = accept; !e2e5 = reject illegal; ~e2e4 = game already over.
   @3 / @50 = accept a current-position draw claim; !@3 = deny that claim.
   @3:f6g8 / @50:a1a2 = claim by announcing a move, without committing it.

   Claims here are available NOW, not merely after some intended next move.
   Castling bits: WK=1 WQ=2 BK=4 BQ=8. -1 skips a metadata assertion.
   Raw EP target follows FEN, even if no legal EP capture exists.
   FIDE claims remain optional: threefold/50 are NOT automatic endings. */
#define START "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"
#define CYCLE "g1f3 g8f6 f3g1 f6g8"
#define TWO_CYCLES CYCLE " " CYCLE
#define THREE_CYCLES TWO_CYCLES " " CYCLE
#define ROOKS "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1"
#define ROOK_CYCLE "a1a2 h8h7 a2a1 h7h8"
#define EP_KNIGHTS "b1c3 b8c6 c3b1 c6b8 b1c3 b8c6 c3b1 c6b8"
#define W_PROMO "7k/P7/8/8/8/8/8/7K w - - 0 1"
#define B_PROMO "7k/8/8/8/8/8/p7/7K b - - 0 1"
#define W_CAPTURE_PROMO "1r5k/P7/8/8/8/8/8/7K w - - 0 1"
#define B_CAPTURE_PROMO "7k/8/8/8/8/8/p7/1R5K b - - 0 1"
#define CASE(name, fen, setup, actions, outcome, claims, clock, rights, ep, sq) \
    {name, fen, setup, actions, outcome, claims, clock, rights, ep, sq}

const RulesCase rules_cases[] = {
    /* 001-010: checkmate, including terminal precedence and rejection. */
    CASE("Fool's mate", START, "", "f2f3 e7e5 g2g4 d8h4", RULES_BLACK_MATES, 0, 1, 15, "-", "h4=q e1=K"),
    CASE("Scholar's mate", START, "", "e2e4 e7e5 f1c4 b8c6 d1h5 g8f6 h5f7", RULES_WHITE_MATES, 0, 0, 15, "-", "f7=Q"),
    CASE("White back-rank mate", "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 0 1", "", "e1e8", RULES_WHITE_MATES, 0, 1, 0, "-", "e8=R e1=."),
    CASE("Black back-rank mate", "4r1k1/8/8/8/8/8/5PPP/6K1 b - - 0 1", "", "e8e1", RULES_BLACK_MATES, 0, 1, 0, "-", "e1=r e8=."),
    CASE("White queen corner mate", "7k/8/5KQ1/8/8/8/8/8 w - - 0 1", "", "g6g7", RULES_WHITE_MATES, 0, 1, 0, "-", "g7=Q"),
    CASE("Black queen corner mate", "8/8/8/8/8/5kq1/8/7K b - - 0 1", "", "g3g2", RULES_BLACK_MATES, 0, 1, 0, "-", "g2=q"),
    CASE("Loaded White mate is recognized", "7k/6Q1/5K2/8/8/8/8/8 b - - 0 1", "", "", RULES_WHITE_MATES, 0, 0, 0, "-", ""),
    CASE("Move rejected after Black mate", "8/8/8/8/8/5k2/6q1/7K w - - 0 1", "", "~h1h2", RULES_BLACK_MATES, 0, 0, 0, "-", "h1=K"),
    CASE("Smothered knight mate", "6rk/5Npp/8/8/8/8/8/K7 b - - 0 1", "", "", RULES_WHITE_MATES, 0, 0, 0, "-", "f7=N"),
    CASE("Mate takes precedence at 150 plies", "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 149 1", "", "e1e8", RULES_WHITE_MATES, 0, 150, 0, "-", "e8=R"),

    /* 011-020: stalemate must differ from checkmate and ordinary check. */
    CASE("Black queen-corner stalemate", "7k/5K2/6Q1/8/8/8/8/8 b - - 0 1", "", "", RULES_STALEMATE, 0, 0, 0, "-", ""),
    CASE("White queen-corner stalemate", "8/8/8/8/8/6q1/5k2/7K w - - 0 1", "", "", RULES_STALEMATE, 0, 0, 0, "-", ""),
    CASE("White move creates stalemate", "7k/5K2/8/6Q1/8/8/8/8 w - - 0 1", "", "g5g6", RULES_STALEMATE, 0, 1, 0, "-", "g6=Q"),
    CASE("Black move creates stalemate", "8/8/8/8/6q1/8/5k2/7K b - - 0 1", "", "g4g3", RULES_STALEMATE, 0, 1, 0, "-", "g3=q"),
    CASE("Rook causes Black stalemate", "7k/5KR1/8/8/8/8/8/8 b - - 0 1", "", "", RULES_STALEMATE, 0, 0, 0, "-", ""),
    CASE("Rook causes White stalemate", "8/8/8/8/8/8/5kr1/7K w - - 0 1", "", "", RULES_STALEMATE, 0, 0, 0, "-", ""),
    CASE("Corner king has an escape", "7k/8/4K3/6Q1/8/8/8/8 b - - 0 1", "", "", RULES_ACTIVE, 0, 0, 0, "-", ""),
    CASE("Check with escape is not mate", "7k/8/5K1Q/8/8/8/8/8 b - - 0 1", "", "", RULES_ACTIVE, 0, 0, 0, "-", ""),
    CASE("Capture creates stalemate", "7k/5K2/6p1/6Q1/8/8/8/8 w - - 0 1", "", "g5g6", RULES_STALEMATE, 0, 0, 0, "-", "g6=Q"),
    CASE("Stalemate at 150 plies", "7k/5K2/8/6Q1/8/8/8/8 w - - 149 1", "", "g5g6", RULES_STALEMATE, 0, 150, 0, "-", ""),

    /* 021-030: count positions, rights, legal EP and the initial position. */
    CASE("Third occurrence offers a claim", START, "", TWO_CYCLES, RULES_ACTIVE, CLAIM_THREE, 8, 15, "-", "g1=N g8=n"),
    CASE("Claim the third occurrence", START, "", TWO_CYCLES " @3", RULES_CLAIMED_THREEFOLD, 0, 8, 15, "-", ""),
    CASE("Second occurrence is not enough", START, "", CYCLE " !@3", RULES_ACTIVE, 0, 4, 15, "-", ""),
    CASE("Claim third occurrence by intended move", START, "", CYCLE " g1f3 g8f6 f3g1 @3:f6g8", RULES_CLAIMED_THREEFOLD, 0, 7, 15, "-", "f6=n g8=."),
    CASE("Intended repetition is not current repetition", START, "", CYCLE " g1f3 g8f6 f3g1 !@3", RULES_ACTIVE, 0, 7, 15, "-", ""),
    CASE("Different move sequences reach same position", START, "", CYCLE " b1c3 b8c6 c3b1 c6b8", RULES_ACTIVE, CLAIM_THREE, 8, 15, "-", ""),
    CASE("Lost castling rights distinguish old position", ROOKS, "", ROOK_CYCLE " " ROOK_CYCLE, RULES_ACTIVE, 0, 8, 9, "-", "a1=R h8=r"),
    CASE("Repeat after rights loss still counts", ROOKS, ROOK_CYCLE, ROOK_CYCLE " " ROOK_CYCLE, RULES_ACTIVE, CLAIM_THREE, 12, 9, "-", ""),
    CASE("Legal EP target distinguishes first occurrence", "1n4k1/8/8/3pP3/8/8/8/1N4K1 w - d6 0 1", "", EP_KNIGHTS, RULES_ACTIVE, 0, 8, 0, "-", ""),
    CASE("Unusable raw EP target does not distinguish", "1n4k1/8/8/3p4/4P3/8/8/1N4K1 w - d6 0 1", "", EP_KNIGHTS, RULES_ACTIVE, CLAIM_THREE, 8, 0, "-", ""),

    /* 031-040: fifty means 100 plies; pawn moves and captures reset it. */
    CASE("100 plies offers fifty-move claim", "4k3/8/8/8/8/8/8/R3K3 w - - 99 1", "", "a1a2", RULES_ACTIVE, CLAIM_FIFTY, 100, 0, "-", "a2=R"),
    CASE("Claim fifty moves after quiet move", "4k3/8/8/8/8/8/8/R3K3 w - - 99 1", "", "a1a2 @50", RULES_CLAIMED_FIFTY, 0, 100, 0, "-", ""),
    CASE("Claim fifty by intended quiet move", "4k3/8/8/8/8/8/8/R3K3 w - - 99 1", "", "@50:a1a2", RULES_CLAIMED_FIFTY, 0, 99, 0, "-", "a1=R a2=."),
    CASE("99 plies does not offer current claim", "4k3/8/8/8/8/8/8/R3K3 w - - 98 1", "", "a1a2 !@50", RULES_ACTIVE, 0, 99, 0, "-", ""),
    CASE("Pawn move resets halfmove clock", "4k3/8/8/8/8/8/P7/4K2R w - - 99 1", "", "a2a3", RULES_ACTIVE, 0, 0, 0, "-", "a3=P"),
    CASE("Capture resets halfmove clock", "4k3/n7/8/8/8/8/8/R3K3 w - - 99 1", "", "a1a7", RULES_ACTIVE, 0, 0, 0, "-", "a7=R"),
    CASE("Castling increments rather than resets clock", "4k3/8/8/8/8/8/8/4K2R w K - 99 1", "", "e1g1", RULES_ACTIVE, CLAIM_FIFTY, 100, 0, "-", "g1=K f1=R"),
    CASE("Double pawn push resets clock and sets EP", "4k3/8/8/8/3p4/8/4P3/4K3 w - - 99 1", "", "e2e4", RULES_ACTIVE, 0, 0, 0, "e3", "e4=P e2=."),
    CASE("150 plies automatically ends game", "4k3/8/8/8/8/8/8/R3K3 w - - 149 1", "", "a1a2 ~e8e7", RULES_SEVENTY_FIVE, 0, 150, 0, "-", "e8=k"),
    CASE("Fifth occurrence automatically ends game", START, THREE_CYCLES, CYCLE " ~g1f3", RULES_FIVEFOLD, 0, 16, 15, "-", "g1=N"),

    /* 041-050: valid castles and permanent changes to rights. */
    CASE("White kingside castle", "4k3/8/8/8/8/8/8/4K2R w K - 0 1", "", "e1g1", RULES_ACTIVE, 0, 1, 0, "-", "g1=K f1=R e1=. h1=."),
    CASE("White queenside castle", "4k3/8/8/8/8/8/8/R3K3 w Q - 0 1", "", "e1c1", RULES_ACTIVE, 0, 1, 0, "-", "c1=K d1=R e1=. a1=."),
    CASE("Black kingside castle", "4k2r/8/8/8/8/8/8/4K3 b k - 0 1", "", "e8g8", RULES_ACTIVE, 0, 1, 0, "-", "g8=k f8=r e8=. h8=."),
    CASE("Black queenside castle", "r3k3/8/8/8/8/8/8/4K3 b q - 0 1", "", "e8c8", RULES_ACTIVE, 0, 1, 0, "-", "c8=k d8=r e8=. a8=."),
    CASE("Attacked rook does not prohibit castle", "4k2r/8/8/8/8/8/8/4K2R w K - 0 1", "", "e1g1", RULES_ACTIVE, 0, 1, 0, "-", "f1=R g1=K"),
    CASE("Attacked b1 does not prohibit queenside castle", "1r2k3/8/8/8/8/8/8/R3K3 w Q - 0 1", "", "e1c1", RULES_ACTIVE, 0, 1, 0, "-", "c1=K d1=R"),
    CASE("Rook returning home does not restore rights", "4k3/8/8/8/8/8/8/4K2R w K - 0 1", "", "h1h2 e8e7 h2h1 e7e8 !e1g1", RULES_ACTIVE, 0, 4, 0, "-", "h1=R e1=K"),
    CASE("King returning home does not restore rights", "4k3/8/8/8/8/8/8/4K2R w K - 0 1", "", "e1e2 e8e7 e2e1 e7e8 !e1g1", RULES_ACTIVE, 0, 4, 0, "-", "e1=K"),
    CASE("Moving queenside rook preserves kingside right", "4k3/8/8/8/8/8/8/R3K2R w KQ - 0 1", "", "a1a2 e8e7 e1g1", RULES_ACTIVE, 0, 3, 0, "-", "a2=R f1=R g1=K"),
    CASE("Capturing home rook clears its right", "4k2r/6B1/8/8/8/8/8/R3K3 w k - 0 1", "", "g7h8", RULES_ACTIVE, 0, 0, 0, "-", "h8=B"),

    /* 051-060: castling must use attack detection, not enemy legal moves. */
    CASE("Cannot castle out of check", "k3r3/8/8/8/8/8/8/4K2R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", "e1=K h1=R"),
    CASE("Cannot castle through attacked f1", "4kr2/8/8/8/8/8/8/4K2R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", ""),
    CASE("Cannot castle onto attacked g1", "4k1r1/8/8/8/8/8/8/4K2R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", ""),
    CASE("Friendly piece blocks kingside castle", "4k3/8/8/8/8/8/8/4KB1R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", "f1=B"),
    CASE("b1 blocker prohibits queenside castle", "4k3/8/8/8/8/8/8/RN2K3 w Q - 0 1", "", "!e1c1", RULES_ACTIVE, 0, 0, 2, "-", "b1=N"),
    CASE("Rook presence alone does not grant rights", "4k3/8/8/8/8/8/8/4K2R w - - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 0, "-", ""),
    CASE("Cannot castle without own rook", "r3k3/8/8/8/8/8/8/4K3 w - - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 0, "-", ""),
    CASE("Pawn attacks empty transit square", "4k3/8/8/8/8/8/4p3/4K2R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", ""),
    CASE("Pinned enemy bishop still attacks transit", "5k2/8/8/8/8/5b2/8/R3KR2 w Q - 0 1", "", "!e1c1", RULES_ACTIVE, 0, 0, 2, "-", ""),
    CASE("Knight attacks transit square", "4k3/8/8/8/8/6n1/8/4K2R w K - 0 1", "", "!e1g1", RULES_ACTIVE, 0, 0, 1, "-", ""),

    /* 061-070: all four choices, both colours, no pawn left on last rank. */
    CASE("White promotes to queen", W_PROMO, "", "a7a8q", RULES_ACTIVE, 0, 0, 0, "-", "a8=Q a7=."),
    CASE("White promotes to rook", W_PROMO, "", "a7a8r", RULES_ACTIVE, 0, 0, 0, "-", "a8=R a7=."),
    CASE("White promotes to bishop; dead position", W_PROMO, "", "a7a8b", RULES_DEAD_POSITION, 0, 0, 0, "-", "a8=B a7=."),
    CASE("White promotes to knight; dead position", W_PROMO, "", "a7a8n", RULES_DEAD_POSITION, 0, 0, 0, "-", "a8=N a7=."),
    CASE("Black promotes to queen", B_PROMO, "", "a2a1q", RULES_ACTIVE, 0, 0, 0, "-", "a1=q a2=."),
    CASE("Black promotes to rook", B_PROMO, "", "a2a1r", RULES_ACTIVE, 0, 0, 0, "-", "a1=r a2=."),
    CASE("Black promotes to bishop; dead position", B_PROMO, "", "a2a1b", RULES_DEAD_POSITION, 0, 0, 0, "-", "a1=b a2=."),
    CASE("Black promotes to knight; dead position", B_PROMO, "", "a2a1n", RULES_DEAD_POSITION, 0, 0, 0, "-", "a1=n a2=."),
    CASE("Promotion choice is required", W_PROMO, "", "!a7a8", RULES_ACTIVE, 0, 0, 0, "-", "a7=P a8=."),
    CASE("Cannot promote to king", W_PROMO, "", "!a7a8k", RULES_ACTIVE, 0, 0, 0, "-", "a7=P"),

    /* 071-080: captures, underpromotions, and immediate terminal effects. */
    CASE("White captures and promotes queen", W_CAPTURE_PROMO, "", "a7b8q", RULES_ACTIVE, 0, 0, 0, "-", "b8=Q a7=."),
    CASE("White captures and promotes rook", W_CAPTURE_PROMO, "", "a7b8r", RULES_ACTIVE, 0, 0, 0, "-", "b8=R"),
    CASE("White captures and promotes bishop", W_CAPTURE_PROMO, "", "a7b8b", RULES_DEAD_POSITION, 0, 0, 0, "-", "b8=B"),
    CASE("White captures and promotes knight", W_CAPTURE_PROMO, "", "a7b8n", RULES_DEAD_POSITION, 0, 0, 0, "-", "b8=N"),
    CASE("Black captures and promotes queen", B_CAPTURE_PROMO, "", "a2b1q", RULES_ACTIVE, 0, 0, 0, "-", "b1=q a2=."),
    CASE("Black captures and promotes rook", B_CAPTURE_PROMO, "", "a2b1r", RULES_ACTIVE, 0, 0, 0, "-", "b1=r"),
    CASE("Black captures and promotes bishop", B_CAPTURE_PROMO, "", "a2b1b", RULES_DEAD_POSITION, 0, 0, 0, "-", "b1=b"),
    CASE("Black captures and promotes knight", B_CAPTURE_PROMO, "", "a2b1n", RULES_DEAD_POSITION, 0, 0, 0, "-", "b1=n"),
    CASE("Promotion immediately checkmates", "k7/2P5/1K6/8/8/8/8/8 w - - 0 1", "", "c7c8q", RULES_WHITE_MATES, 0, 0, 0, "-", "c8=Q"),
    CASE("Queen promotion can cause stalemate", "8/k1P5/2K5/8/8/8/8/8 w - - 0 1", "", "c7c8q", RULES_STALEMATE, 0, 0, 0, "-", "c8=Q"),

    /* 081-090: EP both ways, expires immediately, captured square differs. */
    CASE("White en passant to left", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "", "e5d6", RULES_ACTIVE, 0, 0, 0, "-", "d6=P e5=. d5=."),
    CASE("White en passant to right", "4k3/8/8/4Pp2/8/8/8/4K3 w - f6 0 1", "", "e5f6", RULES_ACTIVE, 0, 0, 0, "-", "f6=P f5=. e5=."),
    CASE("Black en passant to left", "4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1", "", "e4d3", RULES_ACTIVE, 0, 0, 0, "-", "d3=p d4=. e4=."),
    CASE("Black en passant to right", "4k3/8/8/8/4pP2/8/8/4K3 b - f3 0 1", "", "e4f3", RULES_ACTIVE, 0, 0, 0, "-", "f3=p f4=. e4=."),
    CASE("En passant expires after another move", "4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "", "e1f1 e8f8 !e5d6", RULES_ACTIVE, 0, 2, 0, "-", "e5=P d5=p d6=."),
    CASE("Adjacent pawns alone do not permit EP", "4k3/8/8/3pP3/8/8/8/4K3 w - - 0 1", "", "!e5d6", RULES_ACTIVE, 0, 0, 0, "-", "e5=P d5=p"),
    CASE("White double push enables Black EP", "4k3/8/8/8/3p4/8/4P3/4K3 w - - 0 1", "", "e2e4 d4e3", RULES_ACTIVE, 0, 0, 0, "-", "e3=p e4=. d4=."),
    CASE("Black double push enables White EP", "4k3/3p4/8/4P3/8/8/8/4K3 b - - 0 1", "", "d7d5 e5d6", RULES_ACTIVE, 0, 0, 0, "-", "d6=P d5=. e5=."),
    CASE("Either adjacent White pawn can EP", "4k3/8/8/3PpP2/8/8/8/4K3 w - e6 0 1", "", "d5e6", RULES_ACTIVE, 0, 0, 0, "-", "e6=P e5=. f5=P"),
    CASE("Either adjacent Black pawn can EP", "4k3/8/8/8/3pPp2/8/8/4K3 b - e3 0 1", "", "f4e3", RULES_ACTIVE, 0, 0, 0, "-", "e3=p e4=. d4=p"),

    /* 091-100: king safety, repetition EP normalization, and dead positions. */
    CASE("EP cannot expose vertical rook check", "k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "", "!e5d6", RULES_ACTIVE, 0, 0, 0, "d6", "e5=P d5=p"),
    CASE("EP removes two horizontal blockers", "k7/8/8/r4pPK/8/8/8/8 w - f6 0 1", "", "!g5f6", RULES_ACTIVE, 0, 0, 0, "f6", "g5=P f5=p"),
    CASE("EP victim removal exposes bishop check", "7k/8/5b2/3Pp3/8/2K5/8/8 w - e6 0 1", "", "!d5e6", RULES_ACTIVE, 0, 0, 0, "e6", "d5=P e5=p"),
    CASE("EP may capture a checking pawn", "4k3/8/8/3pP3/4K3/8/8/8 w - d6 0 1", "", "e5d6", RULES_ACTIVE, 0, 0, 0, "-", "d6=P d5=."),
    CASE("EP must still resolve other checks", "2b4k/8/8/3pPK2/8/8/8/8 w - d6 0 1", "", "!e5d6", RULES_ACTIVE, 0, 0, 0, "d6", ""),
    CASE("Pinned unusable EP omitted from repetition key", "kn2r3/8/8/3pP3/8/8/8/1N2K3 w - d6 0 1", "", EP_KNIGHTS, RULES_ACTIVE, CLAIM_THREE, 8, 0, "-", ""),
    CASE("King versus king is dead", "4k3/8/8/8/8/8/8/4K3 w - - 0 1", "", "", RULES_DEAD_POSITION, 0, 0, 0, "-", ""),
    CASE("King bishop versus king is dead", "4k3/8/8/8/8/8/8/2B1K3 w - - 0 1", "", "", RULES_DEAD_POSITION, 0, 0, 0, "-", ""),
    CASE("King knight versus king is dead", "4k3/8/8/8/8/8/8/1N2K3 w - - 0 1", "", "", RULES_DEAD_POSITION, 0, 0, 0, "-", ""),
    CASE("Two knights versus king is not automatically dead", "4k3/8/8/8/8/8/8/1N2K1N1 w - - 0 1", "", "", RULES_ACTIVE, 0, 0, 0, "-", ""),
};

const size_t rules_case_count = sizeof(rules_cases) / sizeof(rules_cases[0]);
