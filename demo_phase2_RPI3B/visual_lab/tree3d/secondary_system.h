#ifndef LAB_SECONDARY_SYSTEM_H
#define LAB_SECONDARY_SYSTEM_H
#include "raylib.h"
#include "presentation.h"
void secondary_system_init(Font body,Font mono);
void secondary_system_draw(const LabSnapshot *snapshot,int width,int height);
#endif
