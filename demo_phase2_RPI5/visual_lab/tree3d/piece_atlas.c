/* piece_atlas.c - the chess pieces painted once into a texture (see piece_atlas.h).
 *
 * The atlas is a render texture: each row is thirteen cells side by side, painted at start-up
 * by pieces.c's draw_piece_scaled, the same function the boards would otherwise call for every
 * square of every frame, and last the mark for a tag the chessboard cannot name. The empty
 * texels stay transparent, so a copied cell leaves the square under it untouched exactly where
 * the direct drawing would. A row with a bolder outline than pieces.c's own is painted from
 * several copies of each piece (paint_piece), so pieces.c itself is not changed and every other
 * picture that uses it stays as it was. Build the atlas outside any drawing (it binds its own
 * render target) and free it before the window closes.
 */
#include "piece_atlas.h"
#include "../../pieces.h"
#include <stdlib.h>

/* The unknown tag's mark: a question mark in the pieces' own pixel art (12 x 14 art pixels, one
 * number a row, a set bit a pixel, as pieces.c), as tall as a pawn, its strokes two art pixels wide.
 * No empty art pixel sits between two set ones, so a wide outline leaves no thin slit in it. Gold,
 * the show's colour for what needs a look (talk_kit.h), with the white pieces' dark outline. */
static const unsigned short unknown_art[14] = {
    0x000, 0x0f0, 0x1f8, 0x39c, 0x31c, 0x01c, 0x038, 0x070, 0x060, 0x000, 0x000, 0x060, 0x060, 0
};
static const Color unknown_fill = { 255, 209, 115, 255 }, unknown_outline = { 5, 15, 9, 255 };

/* pieces.c's own outline width at an art scale: a bolder one for large pieces. */
static int own_outline(int scale) { return scale > 3 ? scale / 3 : 1; }

/* A piece whose outline is `extra` pixels wider than pieces.c draws it: the piece is drawn at every
 * offset of up to `extra` pixels, the farthest ring of offsets first, then in its own place. Each
 * copy is its outline under its fill, so the last copy that reaches a pixel decides its colour:
 * inside the piece its own fill, around it the outline of the nearest copy, whose fill cannot
 * reach that far. The result is pieces.c's piece with an outline `extra` pixels wider. */
static void paint_piece(unsigned char piece, int x, int y, int cell, int scale, int extra)
{
    for (int ring = extra; ring >= 1; ring--)
        for (int dy = -ring; dy <= ring; dy++)
            for (int dx = -ring; dx <= ring; dx++)
                if (abs(dx) == ring || abs(dy) == ring) draw_piece_scaled(piece, x + dx, y + dy, cell, scale);
    draw_piece_scaled(piece, x, y, cell, scale);
}

/* The unknown tag's mark, centred and painted as pieces.c paints a piece: the outline first (each
 * art pixel grown by the outline's width), then the fill over it. */
static void paint_unknown(int x, int y, int cell, int scale, int outline)
{
    x += (cell - 12 * scale) / 2;
    y += (cell - 14 * scale) / 2;
    for (int pass = 0; pass < 2; pass++) {
        int border = pass ? 0 : outline;
        for (int row = 0; row < 14; row++)
            for (int col = 0; col < 12; col++)
                if (unknown_art[row] & (1u << (11 - col)))
                    DrawRectangle(x + col * scale - border, y + row * scale - border, scale + 2 * border, scale + 2 * border,
                                  pass ? unknown_fill : unknown_outline);
    }
}

bool piece_atlas_build(PieceAtlas *atlas, const int *cells, const int *scales, const int *outlines, int rows)
{
    *atlas = (PieceAtlas){ 0 };
    if (rows < 1 || rows > PIECE_ATLAS_ROWS) return false;
    int width = 0, height = 0;
    for (int r = 0; r < rows; r++) {
        if (scales[r] < 1) return false;
        int own = own_outline(scales[r]), outline = outlines && outlines[r] > own ? outlines[r] : own;
        /* The art is 12 x 14 art pixels with the outline around it. It must stay inside its cell,
         * or it would paint into the cell beside or below it. */
        if (cells[r] < 14 * scales[r] + 2 * outline) return false;
        atlas->row[r].cell = cells[r];
        atlas->row[r].scale = scales[r];
        atlas->row[r].outline = outline;
        atlas->row[r].y = height;
        height += cells[r];
        if (cells[r] * PIECE_ATLAS_CELLS > width) width = cells[r] * PIECE_ATLAS_CELLS;
    }
    atlas->target = LoadRenderTexture(width, height);
    if (!atlas->target.id) { *atlas = (PieceAtlas){ 0 }; return false; }
    atlas->rows = rows;
    SetTextureFilter(atlas->target.texture, TEXTURE_FILTER_POINT);   /* copied 1:1: one texel a pixel */
    BeginTextureMode(atlas->target);
    ClearBackground(BLANK);
    for (int r = 0; r < rows; r++) {
        int cell = cells[r], y = atlas->row[r].y, extra = atlas->row[r].outline - own_outline(scales[r]);
        for (int i = 0; i < 12; i++)                                 /* White pawn .. king, then Black */
            paint_piece((unsigned char)((i % 6 + 1) | (i >= 6 ? 8 : 0)), i * cell, y, cell, scales[r], extra);
        paint_unknown(12 * cell, y, cell, scales[r], atlas->row[r].outline);
    }
    EndTextureMode();
    return true;
}

Rectangle piece_atlas_source(const PieceAtlas *atlas, int row, unsigned char piece)
{
    int type = piece & 7, side = (piece >> 3) & 1;
    if (!atlas->target.id || row < 0 || row >= atlas->rows || type < 1) return (Rectangle){ 0 };
    int index = type == 7 ? 12 : side * 6 + type - 1, cell = atlas->row[row].cell;
    /* A render texture is stored bottom row first: a row painted at y (from the top) is the
     * texels height - y - cell .. height - y, and the negative height turns the copy upright. */
    return (Rectangle){ (float)(index * cell), (float)(atlas->target.texture.height - atlas->row[row].y - cell),
                        (float)cell, (float)-cell };
}

void piece_atlas_free(PieceAtlas *atlas)
{
    if (atlas->target.id) UnloadRenderTexture(atlas->target);
    *atlas = (PieceAtlas){ 0 };
}
