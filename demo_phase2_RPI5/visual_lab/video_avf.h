#ifndef LAB_VIDEO_AVF_H
#define LAB_VIDEO_AVF_H
/* macOS only (visual_lab/video_avf.m, built by the Makefile on Darwin): the
 * show's video decoded by the Mac's own AVFoundation (VideoToolbox, in
 * hardware) instead of an ffmpeg process, which a Mac does not have. It hands
 * video.c exactly what ffmpeg's pipe gave it on the Pis: whole 4:2:0 frames,
 * Y then U then V, each plane packed (no row padding), numbered from the start
 * of the file (frame k is at k / fps seconds), the first one the first frame at
 * or after the start time, so both displays pick the same frame for a time. */
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int width,height;
    double fps,duration;
    char codec[32],pix_fmt[32];
} LabAvfInfo;

/* One file, opened and probed once (any thread; it blocks while the file's
 * index is read). NULL and a reason in error when it cannot be played. */
typedef struct LabAvfSource LabAvfSource;
LabAvfSource *lab_avf_open(const char *path,LabAvfInfo *info,char *error,size_t error_size);
void lab_avf_close(LabAvfSource *source);

/* Decoding frames first..end-1 (frame numbers as above) of an open file. Make,
 * read and finish it on one thread (video.c's reader thread). */
typedef struct LabAvfReader LabAvfReader;
LabAvfReader *lab_avf_start(LabAvfSource *source,long first,long end,char *error,size_t error_size);
/* The next frame into frame (width*height + 2*((width+1)/2)*((height+1)/2) bytes);
 * 1 with *index set, 0 when the part is over (or *cancel became non-zero while
 * frames before the part were skipped), -1 when decoding failed (reason in error). */
int lab_avf_next(LabAvfReader *reader,unsigned char *frame,long *index,const volatile int *cancel,char *error,size_t error_size);
void lab_avf_finish(LabAvfReader *reader);
#endif
