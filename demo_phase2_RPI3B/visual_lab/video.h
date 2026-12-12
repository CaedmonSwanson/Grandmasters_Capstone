#ifndef LAB_VIDEO_H
#define LAB_VIDEO_H
/* A video file played inside our own frame, on either display path (X or
 * DRM/KMS: nothing here talks to a window system).
 *
 * An "ffmpeg" process decodes the file to raw 4:2:0 frames on a pipe; a reader
 * thread keeps the next few in a small ring. Once a refresh the render thread
 * asks for the frame of the current video time: the newest decoded frame at or
 * before that time is sent to three one-channel textures (Y, U, V), only
 * when it differs from the frame already there,
 * and lab_video_draw converts it to RGB in a shader (BT.709, limited "TV"
 * range, as the files are encoded) while drawing it into the current target.
 * A late frame is never waited for: the newest one is shown and counted.
 *
 * Frames are numbered from the start of the file (frame k is at k / fps
 * seconds), so the same video time picks the same frame on both displays. */
#include "raylib.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct LabVideo LabVideo;
typedef struct { int width,height; double fps,duration; char codec[32],pix_fmt[32]; } LabVideoInfo;
typedef struct {
    unsigned decoded;        /* frames that came out of ffmpeg */
    unsigned shown;          /* distinct frames put on screen */
    unsigned skipped;        /* decoded but never shown: a newer frame was already due */
    unsigned late;           /* refreshes that showed an older frame than the one due */
    unsigned restarts;       /* decoder restarted at a new position */
    int behind_max;          /* most frames the shown frame trailed the due one */
    double reader_wait;      /* seconds the reader waited for ffmpeg (decoding) */
    double reader_idle;      /* seconds the ring was full (ffmpeg ahead of the display) */
    double upload_ms_max,upload_ms_sum;unsigned uploads;
    double seconds;          /* wall time these figures cover */
} LabVideoStats;

/* decoder: "software" (ffmpeg's own decoder, threaded) or "v4l2m2m" (a V4L2
 * memory-to-memory hardware decoder: the Pi 3B+'s; the Pi 5 has none for H.264).
 * The file is probed with ffprobe on a background thread right away. */
LabVideo *lab_video_create(const char *path,const char *decoder,const char *name);
/* False until the probe has finished, and if it failed (missing file, no ffprobe). */
bool lab_video_info(LabVideo *v,LabVideoInfo *info);
bool lab_video_probe_failed(LabVideo *v);
/* Decode from start to end (seconds of the file) in the background. Any
 * decoding already running is stopped first. Non-blocking. */
bool lab_video_play(LabVideo *v,double start,double end);
void lab_video_stop(LabVideo *v);
bool lab_video_running(LabVideo *v);
/* Seconds the decoder trails video time t (negative: t is earlier than the
 * frames it can still deliver, so it must be restarted to show t). */
double lab_video_lag(LabVideo *v,double t);
/* Render thread, once a refresh: show the frame of video time t (seconds of
 * the file). True when a frame is on the textures. */
bool lab_video_update(LabVideo *v,double t);
/* The current frame, letterboxed into dest, converted to RGB on the way. */
void lab_video_draw(LabVideo *v,Rectangle dest);
/* Figures since the last reset. */
void lab_video_stats(LabVideo *v,LabVideoStats *out,bool reset);
long lab_video_shown_frame(LabVideo *v); /* -1 before the first */
void lab_video_destroy(LabVideo *v);
#endif
