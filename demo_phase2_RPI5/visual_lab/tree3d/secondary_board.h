#ifndef LAB_SECONDARY_BOARD_H
#define LAB_SECONDARY_BOARD_H
#include "presentation.h"
#include "raylib.h"
#include <stdbool.h>
bool secondary_board_init(Font body,Font mono);
void secondary_board_draw(const LabSnapshot *state,int width,int height);
void secondary_board_close(void);
/* inspect lane: a position in this view's style, 512 x 512 at left,top; from/to tinted (-1: none). */
void secondary_board_position(const char cells[64],int from,int to,int left,int top);
#endif
