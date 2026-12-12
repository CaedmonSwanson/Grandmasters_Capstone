/* The show's video on macOS: AVFoundation decodes it (VideoToolbox, in
 * hardware); see video_avf.h. Built only on Darwin (Makefile), with ARC.
 * video.c calls this where the Pis start ffprobe and ffmpeg.
 *
 * Seeking: an AVAssetReader is made for each part that is played, its time
 * range starting one frame before the first frame wanted; it decodes from the
 * key frame before that, and every frame before the first wanted is dropped
 * here, as ffmpeg's accurate seek (-ss before -i) does on the Pis. */
#import <AVFoundation/AVFoundation.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#include "video_avf.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The synchronous asset properties (tracks, duration, natural size) are
 * deprecated in favour of loading them asynchronously, but they still work and
 * are what is wanted here: both callers run on threads of their own that may wait. */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/* Objective-C objects are held as retained Core Foundation references (void *),
 * so these plain C structs can be allocated and freed like any other. */
struct LabAvfSource {
    void *asset,*track;   /* AVURLAsset, AVAssetTrack */
    LabAvfInfo info;
};
struct LabAvfReader {
    void *reader,*output; /* AVAssetReader, AVAssetReaderTrackOutput */
    double fps;long first,end;int width,height;
};

static void say(char *out,size_t size,NSString *text){
    if(out&&size)snprintf(out,size,"%s",text.length?text.UTF8String:"unknown error");
}
static NSString *fourcc(FourCharCode code){
    char c[5]={(char)(code>>24),(char)(code>>16),(char)(code>>8),(char)code,0};
    for(int i=0;i<4;i++)if(c[i]<32||c[i]>126)c[i]='?';
    return [NSString stringWithUTF8String:c];
}

LabAvfSource *lab_avf_open(const char *path,LabAvfInfo *info,char *error,size_t error_size){
    @autoreleasepool{
        NSString *name=path?[NSString stringWithUTF8String:path]:nil;
        if(!name.length||![[NSFileManager defaultManager] isReadableFileAtPath:name]){say(error,error_size,@"no such file");return NULL;}
        AVURLAsset *asset=[AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:name]
                                              options:@{AVURLAssetPreferPreciseDurationAndTimingKey:@YES}];
        NSArray<AVAssetTrack*> *tracks=[asset tracksWithMediaType:AVMediaTypeVideo];
        if(!tracks.count){say(error,error_size,@"no video track AVFoundation can read");return NULL;}
        AVAssetTrack *track=tracks.firstObject;
        LabAvfInfo found={0};
        CGSize size=track.naturalSize;
        found.width=(int)lround(size.width);found.height=(int)lround(size.height);
        found.fps=track.nominalFrameRate;
        found.duration=CMTimeGetSeconds(asset.duration);
        if(!(found.duration>0))found.duration=CMTimeGetSeconds(CMTimeRangeGetEnd(track.timeRange));
        snprintf(found.pix_fmt,sizeof(found.pix_fmt),"yuv420p"); /* what video.c is given, as from ffmpeg */
        NSArray *formats=track.formatDescriptions;
        FourCharCode codec=formats.count?CMFormatDescriptionGetMediaSubType((__bridge CMFormatDescriptionRef)formats.firstObject):0;
        snprintf(found.codec,sizeof(found.codec),"%s",codec==kCMVideoCodecType_H264?"h264":codec==kCMVideoCodecType_HEVC?"hevc":fourcc(codec).UTF8String);
        if(!asset.readable||!track.playable){say(error,error_size,[NSString stringWithFormat:@"this Mac cannot decode its %@ video",fourcc(codec)]);return NULL;}
        LabAvfSource *source=calloc(1,sizeof(*source));
        if(!source){say(error,error_size,@"out of memory");return NULL;}
        source->asset=(void*)CFBridgingRetain(asset);source->track=(void*)CFBridgingRetain(track);
        source->info=found;if(info)*info=found;
        return source;
    }
}
void lab_avf_close(LabAvfSource *source){
    if(!source)return;
    if(source->track)CFRelease(source->track);
    if(source->asset)CFRelease(source->asset);
    free(source);
}

LabAvfReader *lab_avf_start(LabAvfSource *source,long first,long end,char *error,size_t error_size){
    @autoreleasepool{
        if(!source||end<=first){say(error,error_size,@"nothing to decode");return NULL;}
        AVURLAsset *asset=(__bridge AVURLAsset*)source->asset;AVAssetTrack *track=(__bridge AVAssetTrack*)source->track;
        double fps=source->info.fps>0?source->info.fps:30;
        NSError *failure=nil;
        AVAssetReader *reader=[AVAssetReader assetReaderWithAsset:asset error:&failure];
        if(!reader){say(error,error_size,failure.localizedDescription);return NULL;}
        /* 4:2:0 with the chroma interleaved (NV12) and limited "video" range: the decoder's
         * own output, so nothing is converted; lab_avf_next splits U and V into planes. */
        NSDictionary *settings=@{(id)kCVPixelBufferPixelFormatTypeKey:@(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange)};
        AVAssetReaderTrackOutput *output=[AVAssetReaderTrackOutput assetReaderTrackOutputWithTrack:track outputSettings:settings];
        output.alwaysCopiesSampleData=NO; /* the frame is copied out once, by lab_avf_next */
        if(![reader canAddOutput:output]){say(error,error_size,@"the decoder output cannot be attached");return NULL;}
        [reader addOutput:output];
        double from=fmax(0,(first-1)/fps),to=(end+1)/fps;
        reader.timeRange=CMTimeRangeFromTimeToTime(CMTimeMakeWithSeconds(from,90000),CMTimeMakeWithSeconds(to,90000));
        if(![reader startReading]){say(error,error_size,reader.error.localizedDescription?:@"the decoder did not start");return NULL;}
        LabAvfReader *r=calloc(1,sizeof(*r));
        if(!r){[reader cancelReading];say(error,error_size,@"out of memory");return NULL;}
        r->reader=(void*)CFBridgingRetain(reader);r->output=(void*)CFBridgingRetain(output);
        r->fps=fps;r->first=first;r->end=end;r->width=source->info.width;r->height=source->info.height;
        return r;
    }
}

/* NV12 (Y plane, then Cb Cr pairs) into packed Y, U, V planes. */
static bool copy_planes(CVPixelBufferRef image,unsigned char *frame,int width,int height){
    if(CVPixelBufferGetPlaneCount(image)<2)return false;
    int cw=(width+1)/2,ch=(height+1)/2;
    if((int)CVPixelBufferGetWidthOfPlane(image,0)<width||(int)CVPixelBufferGetHeightOfPlane(image,0)<height||
       (int)CVPixelBufferGetWidthOfPlane(image,1)<cw||(int)CVPixelBufferGetHeightOfPlane(image,1)<ch)return false;
    if(CVPixelBufferLockBaseAddress(image,kCVPixelBufferLock_ReadOnly)!=kCVReturnSuccess)return false;
    const unsigned char *y=CVPixelBufferGetBaseAddressOfPlane(image,0),*uv=CVPixelBufferGetBaseAddressOfPlane(image,1);
    size_t y_stride=CVPixelBufferGetBytesPerRowOfPlane(image,0),uv_stride=CVPixelBufferGetBytesPerRowOfPlane(image,1);
    bool ok=y&&uv;
    if(ok){
        for(int row=0;row<height;row++)memcpy(frame+(size_t)row*width,y+row*y_stride,(size_t)width);
        unsigned char *u=frame+(size_t)width*height,*v=u+(size_t)cw*ch;
        for(int row=0;row<ch;row++){
            const unsigned char *pair=uv+row*uv_stride;unsigned char *ur=u+(size_t)row*cw,*vr=v+(size_t)row*cw;
            for(int x=0;x<cw;x++){ur[x]=pair[2*x];vr[x]=pair[2*x+1];}
        }
    }
    CVPixelBufferUnlockBaseAddress(image,kCVPixelBufferLock_ReadOnly);
    return ok;
}
int lab_avf_next(LabAvfReader *r,unsigned char *frame,long *index,const volatile int *cancel,char *error,size_t error_size){
    if(!r)return -1;
    AVAssetReader *reader=(__bridge AVAssetReader*)r->reader;AVAssetReaderTrackOutput *output=(__bridge AVAssetReaderTrackOutput*)r->output;
    for(;;){
        if(cancel&&*cancel)return 0; /* a seek or a stop: no need to reach the part any more */
        @autoreleasepool{
            CMSampleBufferRef sample=[output copyNextSampleBuffer];
            if(!sample){
                if(reader.status==AVAssetReaderStatusFailed){say(error,error_size,reader.error.localizedDescription);return -1;}
                return 0; /* the end of the time range (or of the file) */
            }
            CVImageBufferRef image=CMSampleBufferGetImageBuffer(sample);
            CMTime when=CMSampleBufferGetPresentationTimeStamp(sample);
            long k=CMTIME_IS_NUMERIC(when)?(long)floor(CMTimeGetSeconds(when)*r->fps+.5):-1;
            if(!image||k<r->first){CFRelease(sample);continue;} /* before the part: decoded only to reach it */
            if(k>=r->end){CFRelease(sample);return 0;}
            bool ok=copy_planes(image,frame,r->width,r->height);
            CFRelease(sample);
            if(!ok){say(error,error_size,@"a decoded frame had an unexpected layout");return -1;}
            *index=k;return 1;
        }
    }
}
void lab_avf_finish(LabAvfReader *r){
    if(!r)return;
    @autoreleasepool{
        AVAssetReader *reader=(__bridge AVAssetReader*)r->reader;
        if(reader.status==AVAssetReaderStatusReading)[reader cancelReading];
    }
    CFRelease(r->output);CFRelease(r->reader);free(r);
}
