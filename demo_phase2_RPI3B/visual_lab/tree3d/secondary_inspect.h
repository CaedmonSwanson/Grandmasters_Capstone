#ifndef LAB_SECONDARY_INSPECT_H
#define LAB_SECONDARY_INSPECT_H
/* inspect lane: the second display's search tree inspector. While a node is selected on the
 * primary (LabSnapshot.inspect.active, tree phase) it replaces the board view: the node's
 * position with the move that led to it, the path from the root, ply, depth, score, status,
 * flags and the explanation (why it was pruned); for a final position the engine's static
 * evaluation, animated (eval_view.h: lab_eval_draw), restarting with every new selection.
 * LAB_INSPECT_CAPTURES=DIR (measurement only) saves the canvas of each new selection twice:
 * soon after it appears and once its evaluation animation has run. */
#include "presentation.h"
#include "raylib.h"
#include <stdbool.h>
void secondary_inspect_init(Font body,Font code);
bool secondary_inspect_active(const LabSnapshot *state);
void secondary_inspect_draw(const LabSnapshot *state,int width,int height);
/* LAB_INSPECT_CAPTURES: a capture is due this frame (draw into the canvas, not the window),
 * then secondary_inspect_capture saves the canvas just drawn. */
bool secondary_inspect_capture_due(const LabSnapshot *state);
void secondary_inspect_capture(RenderTexture2D canvas,const LabSnapshot *state);
#endif
