#ifndef CRT_VIEWPORT_H
#define CRT_VIEWPORT_H
#include "raylib.h"
#include <stdbool.h>

// The game draws into its original canvas. Only presentation is resized.
bool crt_view_open(int logical_width, int logical_height, const char *title);
bool crt_view_should_close(void);
void crt_view_input(void);
void crt_view_begin(void);
void crt_view_end(void);
void crt_view_close(void);
int crt_view_width(void);
int crt_view_height(void);
#endif
