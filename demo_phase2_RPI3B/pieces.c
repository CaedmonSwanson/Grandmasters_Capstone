// Original 12x14 bitmap art reused from raylib_proto/src/board_ui.c.
// Each number is one row: a set bit means draw that pixel.
#include "pieces.h"

static const unsigned short sprites[6][14] = {
    // Pawn
    {0x000, 0x060, 0x0f0, 0x0f0, 0x060, 0x060, 0x0f0,
     0x0f0, 0x0f0, 0x1f8, 0x1f8, 0x3fc, 0x3fc, 0},
    // Knight
    {0x020, 0x070, 0x1f0, 0x3d8, 0x7f8, 0x7f8, 0x338,
     0x078, 0x0f0, 0x1f0, 0x1f8, 0x3fc, 0x3fc, 0},
    // Bishop
    {0x060, 0x0f0, 0x0d0, 0x1b8, 0x178, 0x1f8, 0x0f0,
     0x060, 0x0f0, 0x1f8, 0x1f8, 0x3fc, 0x3fc, 0},
    // Rook
    {0x000, 0x294, 0x3fc, 0x3fc, 0x1f8, 0x0f0, 0x0f0,
     0x0f0, 0x0f0, 0x1f8, 0x1f8, 0x3fc, 0x3fc, 0},
    // Queen: five crown points, an open crown, and a narrow waist.
    {0x040, 0x150, 0x554, 0x554, 0x2a8, 0x3f8, 0x1f0,
     0x0e0, 0x040, 0x0e0, 0x1f0, 0x3f8, 0x7fc, 0},
    // King
    {0x060, 0x0f0, 0x060, 0x1f8, 0x1f8, 0x0f0, 0x0f0,
     0x0f0, 0x0f0, 0x1f8, 0x1f8, 0x3fc, 0x3fc, 0}
};

void draw_piece(unsigned char piece, int x, int y, int square_size)
{
    // Mini boards/capture trays use the same art at a smaller integer scale.
    int scale = square_size / 16;
    if(scale < 1) scale = 1;
    if(scale > 3) scale = 3;
    draw_piece_scaled(piece, x, y, square_size, scale);
}

void draw_piece_scaled(unsigned char piece, int x, int y, int square_size, int scale)
{
    int type = piece & 7;
    int side = (piece >> 3) & 1;
    if (type < 1 || type > 6) {
        return;
    }

    x += (square_size - 12 * scale) / 2;
    y += (square_size - 14 * scale) / 2;

    Color fill = side ? (Color){23, 47, 32, 255}
                      : (Color){222, 241, 210, 255};
    Color outline = side ? (Color){127, 209, 119, 255}
                         : (Color){5, 15, 9, 255};

    // First paint an outline; then fill the pixels over it.
    // Separate passes prevent neighboring outlines covering the fill.
    for (int pass = 0; pass < 2; pass++) {
        int border = (pass == 0) ? (scale > 3 ? scale / 3 : 1) : 0;  // big pieces: a bolder outline
        Color ink = (pass == 0) ? outline : fill;
        for (int row = 0; row < 14; row++) {
            for (int col = 0; col < 12; col++) {
                if (sprites[type - 1][row] & (1u << (11 - col))) {
                    DrawRectangle(x + col * scale - border,
                                  y + row * scale - border,
                                  scale + 2 * border,
                                  scale + 2 * border, ink);
                }
            }
        }
    }
}
