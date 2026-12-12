#ifndef PIECES_H
#define PIECES_H

#include "raylib.h"

// Piece byte: type in bits 0-2, black in bit 3. Zero means empty.
void draw_piece(unsigned char piece, int x, int y, int square_size);

#endif
