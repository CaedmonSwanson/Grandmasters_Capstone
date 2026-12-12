#ifndef PIECES_H
#define PIECES_H

#include "raylib.h"

// Piece byte: type in bits 0-2, black in bit 3. Zero means empty.
void draw_piece(unsigned char piece, int x, int y, int square_size);
// The same art centred in a square, at any integer scale (one sprite pixel = scale screen pixels).
void draw_piece_scaled(unsigned char piece, int x, int y, int square_size, int scale);

#endif
