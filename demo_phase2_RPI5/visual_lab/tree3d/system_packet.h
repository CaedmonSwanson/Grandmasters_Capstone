#ifndef LAB_SYSTEM_PACKET_H
#define LAB_SYSTEM_PACKET_H
#include "presentation.h"
#include <stdint.h>
#include <ctype.h>
#include <string.h>
/* Proposed transport adapter, NOT the team's existing firmware protocol.
 * A stable board snapshot is serialized once and forwarded unchanged through
 * SPI collection and UART. Header: EC45/version/type/sequence16/length16,
 * followed by 64 enrolled piece codes, from/to, CRC16-CCITT-FALSE (big endian).
 * COBS+zero can frame this payload on UART. These are inspectable bytes derived
 * from board state, not random bus decoration. Acquisition UID observations
 * remain separate from host-side enrollment and move interpretation. */
#define LAB_DEMO_FRAME_BYTES 76
#define LAB_STATE_FRAME_BYTES LAB_DEMO_FRAME_BYTES
#define LAB_STATE_WIRE_MAX 78
static inline uint16_t lab_demo_crc16(const uint8_t *bytes,int length){
    uint16_t crc=0xffff;
    for(int i=0;i<length;i++){crc^=(uint16_t)bytes[i]<<8;for(int k=0;k<8;k++)crc=(uint16_t)((crc&0x8000)?(crc<<1)^0x1021:crc<<1);}
    return crc;
}
static inline void lab_state_frame(const LabSnapshot *s,uint16_t sequence,uint8_t out[LAB_STATE_FRAME_BYTES]){
    memset(out,0,LAB_DEMO_FRAME_BYTES);out[0]=0xec;out[1]=0x45;out[2]=1;out[3]=0x10;
    out[4]=(uint8_t)(sequence>>8);out[5]=(uint8_t)sequence;out[6]=0;out[7]=66;
    for(int i=0;i<64;i++){
        char piece=s->acquisition.completed==64?s->acquisition.pieces[i]:s->final_board[i];const char *base=" PNBRQK",*p=strchr(base,toupper((unsigned char)piece));
        if(piece&&piece!=' '&&p)out[8+i]=(uint8_t)((p-base)|(islower((unsigned char)piece)?8:0));
    }
    bool unknown_move=s->acquisition.completed==64&&memcmp(s->acquisition.pieces,s->final_board,64)!=0;
    out[72]=unknown_move?255:(uint8_t)s->move_from;out[73]=unknown_move?255:(uint8_t)s->move_to;
    uint16_t crc=lab_demo_crc16(out,74);out[74]=(uint8_t)(crc>>8);out[75]=(uint8_t)crc;
}
static inline void lab_demo_frame(const LabSnapshot *s,int hop,uint8_t out[LAB_DEMO_FRAME_BYTES]){
    (void)hop;lab_state_frame(s,1,out);
}
static inline size_t lab_state_cobs(const uint8_t frame[LAB_STATE_FRAME_BYTES],uint8_t out[LAB_STATE_WIRE_MAX]){
    size_t code_at=0,at=1;uint8_t code=1;
    for(size_t i=0;i<LAB_STATE_FRAME_BYTES;i++){
        if(!frame[i]){out[code_at]=code;code_at=at++;code=1;}
        else{out[at++]=frame[i];code++;}
    }
    out[code_at]=code;out[at++]=0;return at;
}
static inline int lab_state_decode(const uint8_t *wire,size_t length,char board[64],int *from,int *to){
    uint8_t frame[LAB_STATE_FRAME_BYTES];size_t i=0,j=0;
    if(length<2||wire[length-1]!=0)return 0;
    while(i<length-1){unsigned code=wire[i++];if(!code)return 0;
        for(unsigned k=1;k<code;k++){if(i>=length-1||j>=sizeof(frame)||!wire[i])return 0;frame[j++]=wire[i++];}
        if(i<length-1){if(j>=sizeof(frame))return 0;frame[j++]=0;}
    }
    if(j!=sizeof(frame)||frame[0]!=0xec||frame[1]!=0x45||frame[2]!=1||frame[3]!=0x10||frame[6]||frame[7]!=66)return 0;
    if(lab_demo_crc16(frame,74)!=((uint16_t)frame[74]<<8|frame[75]))return 0;
    char checked[64];const char *white=" PNBRQK",*black=" pnbrqk";
    for(i=0;i<64;i++){unsigned v=frame[8+i];if((v&~15u)||(v&7u)>6||(v==8))return 0;checked[i]=(v&8?black:white)[v&7];}
    bool unknown_move=frame[72]==255&&frame[73]==255;
    if(!unknown_move&&(frame[72]>=64||frame[73]>=64))return 0;
    memcpy(board,checked,64);if(from)*from=unknown_move?-1:frame[72];if(to)*to=unknown_move?-1:frame[73];return 1;
}
#endif
