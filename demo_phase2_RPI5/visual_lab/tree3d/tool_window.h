/*
 * tool_window.h - the frame that the SOURCE CODE window and the PCB window share.
 *
 * Both windows open in the same slot over the talk's slide, 8 px clear of the header
 * (it ends at y 96) and of the footer (it starts at y 1126), with the same title bar,
 * status bar and close box, so that opening one in place of the other moves nothing
 * on the CRT. Opening one closes the other (the talk's loop does that). The numbers
 * are code.md 2.6's and pcb.md 2.2's; the window is {24,104,1552,1014} with a 1 px
 * frame around it.
 */
#ifndef LAB_TOOL_WINDOW_H
#define LAB_TOOL_WINDOW_H

#define TOOL_WINDOW_X 24
#define TOOL_WINDOW_Y 104
#define TOOL_WINDOW_W 1552
#define TOOL_WINDOW_H 1014
#define TOOL_WINDOW_TITLE_H 48
#define TOOL_WINDOW_STATUS_H 36
#define TOOL_WINDOW_CLOSE_X 1507      /* the close box is {1507,104,69,48} */
#define TOOL_WINDOW_CLOSE_W 69

#endif
