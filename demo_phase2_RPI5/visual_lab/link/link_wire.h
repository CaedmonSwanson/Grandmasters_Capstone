#ifndef LAB_LINK_WIRE_H
#define LAB_LINK_WIRE_H
/* Explicit little-endian field encoding for the dual-Pi link. Nothing here
 * depends on struct layout, alignment or host byte order. Floating point is
 * carried as IEEE-754 bit patterns, which both devices and the dev Mac use. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

_Static_assert(sizeof(float)==4&&sizeof(double)==8,"link wire format requires IEEE-754 float/double");

typedef struct { uint8_t *data; size_t cap,len; bool overflow; } LinkWriter;
typedef struct { const uint8_t *data; size_t len,pos; bool error; } LinkReader;

static inline void lw_init(LinkWriter *w,uint8_t *buffer,size_t cap){w->data=buffer;w->cap=cap;w->len=0;w->overflow=false;}
static inline void lw_bytes(LinkWriter *w,const void *p,size_t n){
    if(w->overflow||n>w->cap-w->len){w->overflow=true;return;}
    if(n)memcpy(w->data+w->len,p,n);
    w->len+=n;
}
static inline void lw_u8(LinkWriter *w,uint8_t v){lw_bytes(w,&v,1);}
static inline void lw_u16(LinkWriter *w,uint16_t v){uint8_t b[2]={(uint8_t)v,(uint8_t)(v>>8)};lw_bytes(w,b,2);}
static inline void lw_u32(LinkWriter *w,uint32_t v){uint8_t b[4]={(uint8_t)v,(uint8_t)(v>>8),(uint8_t)(v>>16),(uint8_t)(v>>24)};lw_bytes(w,b,4);}
static inline void lw_u64(LinkWriter *w,uint64_t v){lw_u32(w,(uint32_t)v);lw_u32(w,(uint32_t)(v>>32));}
static inline void lw_i32(LinkWriter *w,int32_t v){lw_u32(w,(uint32_t)v);}
static inline void lw_f32(LinkWriter *w,float v){uint32_t u;memcpy(&u,&v,4);lw_u32(w,u);}
static inline void lw_f64(LinkWriter *w,double v){uint64_t u;memcpy(&u,&v,8);lw_u64(w,u);}
/* Fixed char arrays travel as u16 length + bytes, without the terminator. */
static inline void lw_str(LinkWriter *w,const char *s,size_t field){
    size_t n=0;while(n<field&&s[n])n++;
    if(n>65535)n=65535;
    lw_u16(w,(uint16_t)n);lw_bytes(w,s,n);
}
/* Reserve a u32 length to be patched once a variable-size body is written. */
static inline size_t lw_reserve_u32(LinkWriter *w){size_t at=w->len;lw_u32(w,0);return at;}
static inline void lw_patch_u32(LinkWriter *w,size_t at,uint32_t v){
    if(w->overflow||at+4>w->len)return;
    w->data[at]=(uint8_t)v;w->data[at+1]=(uint8_t)(v>>8);w->data[at+2]=(uint8_t)(v>>16);w->data[at+3]=(uint8_t)(v>>24);
}

static inline void lr_init(LinkReader *r,const uint8_t *data,size_t len){r->data=data;r->len=len;r->pos=0;r->error=false;}
static inline size_t lr_left(const LinkReader *r){return r->error?0:r->len-r->pos;}
static inline bool lr_bytes(LinkReader *r,void *out,size_t n){
    if(r->error||n>r->len-r->pos){r->error=true;if(n)memset(out,0,n);return false;}
    if(n)memcpy(out,r->data+r->pos,n);
    r->pos+=n;return true;
}
static inline bool lr_skip(LinkReader *r,size_t n){
    if(r->error||n>r->len-r->pos){r->error=true;return false;}
    r->pos+=n;return true;
}
static inline uint8_t lr_u8(LinkReader *r){uint8_t v=0;lr_bytes(r,&v,1);return v;}
static inline uint16_t lr_u16(LinkReader *r){uint8_t b[2];lr_bytes(r,b,2);return (uint16_t)(b[0]|(b[1]<<8));}
static inline uint32_t lr_u32(LinkReader *r){uint8_t b[4];lr_bytes(r,b,4);return (uint32_t)b[0]|((uint32_t)b[1]<<8)|((uint32_t)b[2]<<16)|((uint32_t)b[3]<<24);}
static inline uint64_t lr_u64(LinkReader *r){uint64_t lo=lr_u32(r),hi=lr_u32(r);return lo|(hi<<32);}
static inline int32_t lr_i32(LinkReader *r){return (int32_t)lr_u32(r);}
static inline float lr_f32(LinkReader *r){uint32_t u=lr_u32(r);float v;memcpy(&v,&u,4);return v;}
static inline double lr_f64(LinkReader *r){uint64_t u=lr_u64(r);double v;memcpy(&v,&u,8);return v;}
/* Always leaves a terminated, zero-padded field; oversized input is truncated. */
static inline void lr_str(LinkReader *r,char *out,size_t field){
    size_t n=lr_u16(r),keep=n<field?n:(field?field-1:0);
    memset(out,0,field);
    if(r->error||n>r->len-r->pos){r->error=true;return;}
    if(keep)memcpy(out,r->data+r->pos,keep);
    r->pos+=n;
}
#endif
