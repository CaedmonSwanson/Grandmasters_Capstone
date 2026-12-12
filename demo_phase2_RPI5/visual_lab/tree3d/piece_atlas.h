/* piece_atlas.h - the twelve chess pieces of pieces.c, painted once into a texture.
 *
 * pieces.c paints a piece as up to about 140 small rectangles. On the Pi 3B+ that made a
 * full board about 4,500 rectangles a frame, so the board views paint each piece once into
 * an atlas and then copy it with one textured quad. An atlas has up to four rows; a row
 * holds the twelve pieces (White pawn to king, then Black) in square cells of one size,
 * painted at one integer scale by pieces.c itself and read back with point sampling, so a
 * copy shows exactly the pixels that drawing the piece directly would. A row may ask for a
 * bolder outline than pieces.c draws (the player's view does: a black piece's dark fill is
 * close to the dark square's colour, so its outline is what a CRT shows of it). A thirteenth
 * cell holds a mark for a tag the chessboard cannot name (CHESSBOARD_UNKNOWN, 7): a gold
 * question mark in the same pixel art. The search board (secondary_board.c), the player's
 * view (secondary_player.c) and the bot pages on the Pi 5 share it.
 */
#ifndef LAB_PIECE_ATLAS_H
#define LAB_PIECE_ATLAS_H
#include "raylib.h"
#include <stdbool.h>

#define PIECE_ATLAS_ROWS 4
#define PIECE_ATLAS_CELLS 13   /* a row: White pawn .. king, Black pawn .. king, the unknown tag */
typedef struct {
    RenderTexture2D target;                                        /* id 0: not built */
    int rows;
    struct { int cell, scale, outline, y; } row[PIECE_ATLAS_ROWS]; /* cell size and outline width in pixels,
                                                                      art scale, top of the row */
} PieceAtlas;

/* Row r holds the cells at cells[r] x cells[r] pixels with the art at scales[r] (one art pixel
 * = scale screen pixels), centred as draw_piece_scaled centres it, and an outline outlines[r]
 * pixels wide around each piece: at least pieces.c's own (scale / 3 for large pieces, else 1),
 * which is what a smaller value or a NULL outlines gives. False (and nothing built) for a cell
 * too small for its art and outline, or when the texture cannot be made. */
bool piece_atlas_build(PieceAtlas *atlas, const int *cells, const int *scales, const int *outlines, int rows);
/* The texture rectangle of a piece byte (type in bits 0-2, black in bit 3; type 7 is the
 * unknown tag) in a row; all zero for an empty square or a row that is not built. Its height
 * is negative: a render texture is stored bottom row first, and raylib turns a copy with a
 * negative height the right way up. */
Rectangle piece_atlas_source(const PieceAtlas *atlas, int row, unsigned char piece);
void piece_atlas_free(PieceAtlas *atlas);
#endif
