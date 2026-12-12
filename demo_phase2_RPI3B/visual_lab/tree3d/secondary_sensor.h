#ifndef LAB_SECONDARY_SENSOR_H
#define LAB_SECONDARY_SENSOR_H
/* The control board's screen on the secondary display (VIEW_SENSOR: the system
 * phase's SYS_SENSOR stage): the live sensor control board, only as the board
 * reported it (presentation.h LabBoardIO, the STATE section BOARDIO) and as this
 * display has kept it since it started (sensor_history.h). See secondary_sensor.c. */
#include "raylib.h"
#include "presentation.h"
#include "sensor_history.h"
void secondary_sensor_init(Font body,Font mono);
/* Every frame, in every phase (the history must not miss what happens while
 * another view is shown): the newest STATE's board section. session: the
 * primary's link session (LinkInfo.session, 0 if unknown); now: this display's
 * clock in seconds (GetTime). */
void secondary_sensor_ingest(const LabBoardIO *board,uint64_t session,double now);
/* The talk's type (secondary_main.c, every frame): on, no text is under 18 px and the
 * layout makes room for it (secondary_sensor.c); off, today's picture. */
void secondary_sensor_set_talk(bool on);
/* The screen at the time of the last ingest (secondary_system.c calls it). */
void secondary_sensor_draw(const LabSnapshot *s,int width,int height);
/* Tests: the history the screen draws. */
SensorHistory *secondary_sensor_history(void);
#endif
