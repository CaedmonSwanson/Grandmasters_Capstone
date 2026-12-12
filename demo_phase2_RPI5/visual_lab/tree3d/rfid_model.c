// NFC-A 106 kbit/s / Type 2 READ example, not measured project traffic.
#include "rfid_model.h"
#include <math.h>
#include <string.h>
#define TAU 6.2831853071795864769

uint16_t rfid_crc_a(const uint8_t *data,int count){
    uint16_t crc=0x6363;
    for(int i=0;i<count;i++){
        crc^=data[i];
        for(int bit=0;bit<8;bit++)crc=(uint16_t)((crc>>1)^((crc&1)?0x8408:0));
    }
    return crc;
}
int rfid_odd_parity(uint8_t value){
    int parity=1;for(int i=0;i<8;i++)parity^=(value>>i)&1;return parity;
}
static void frame_bits(const uint8_t *data,int bytes,int *bits){
    for(int b=0;b<bytes;b++){
        for(int i=0;i<8;i++)bits[b*9+i]=(data[b]>>i)&1;
        bits[b*9+8]=rfid_odd_parity(data[b]);
    }
}
void rfid_model_decode(const int *bits,int bytes,uint8_t *out,bool *parity_ok){
    for(int b=0;b<bytes;b++){
        unsigned value=0,p=0;
        for(int i=0;i<8;i++){int bit=bits[b*9+i]&1;value|=(unsigned)bit<<i;p^=bit;}
        out[b]=(uint8_t)value;parity_ok[b]=(p^(bits[b*9+8]&1))==1;
    }
}
float rfid_model_tx(const RfidModel *m,float cell){
    int i=(int)floorf(cell);float phase=cell-floorf(cell);
    if(i<0||i>=RFID_TX_CELLS)return 1;
    // SOC is a pause at the beginning. EOC = encoded zero followed by an
    // unmodulated cell. Data bytes and their odd parity bits are LSB-first.
    if(i==0)return phase<.25f?0:1;
    if(i==38)return 1;
    int bit=i==37?0:m->txbits[i-1];
    int previous=i<=1?0:m->txbits[i-2];
    bool pause=bit?(phase>=.5f&&phase<.75f):(!previous&&phase<.25f);
    return pause?0:1;
}
float rfid_model_gate(const RfidModel *m,float cell){
    int i=(int)floorf(cell);float phase=cell-floorf(cell);
    if(i<0||i>=RFID_RX_CELLS-1)return 0;
    int bit=i==0?1:m->rxbits[i-1]; // SOF = first-half modulation, EOF = silence
    return bit?(phase<.5f):(phase>=.5f);
}
float rfid_model_bandpass(const RfidModel *m,float cell){
    // Eight subcarrier periods per bit; deterministic low-level interference
    // lets the energy detector do actual numerical work without using live RF.
    float carrier=(float)cos(TAU*8.0*cell);
    float interference=.026f*(float)sin(TAU*5.375*cell+.8)+.014f*(float)sin(TAU*17.125*cell);
    return rfid_model_gate(m,cell)*carrier+interference;
}
void rfid_model_init(RfidModel *m){
    memset(m,0,sizeof(*m));m->tx[0]=0x30;m->tx[1]=0x04;
    uint16_t txcrc=rfid_crc_a(m->tx,2);m->tx[2]=(uint8_t)txcrc;m->tx[3]=(uint8_t)(txcrc>>8);
    // Explicitly illustrative 16-byte page contents: "ECE453 RFID V1" + NULs.
    static const uint8_t example[16]={'E','C','E','4','5','3',' ','R','F','I','D',' ','V','1',0,0};
    memcpy(m->reply,example,16);m->rx_crc=rfid_crc_a(example,16);
    m->reply[16]=(uint8_t)m->rx_crc;m->reply[17]=(uint8_t)(m->rx_crc>>8);
    frame_bits(m->tx,4,m->txbits);frame_bits(m->reply,18,m->rxbits);
    for(int i=0;i<162;i++){
        for(int h=0;h<2;h++){
            double sum=0;
            for(int s=0;s<64;s++){
                float cell=i+1+(h*.5f)+(s+.5f)/128.f;
                float v=rfid_model_bandpass(m,cell);sum+=v*v;
            }
            m->energy[i][h]=(float)(sum/64.);
        }
        m->decoded_bits[i]=m->energy[i][0]>m->energy[i][1];
    }
    rfid_model_decode(m->decoded_bits,18,m->recovered,m->parity_ok);
    m->calculated_crc=rfid_crc_a(m->recovered,16);
    m->crc_ok=m->calculated_crc==((uint16_t)m->recovered[16]|((uint16_t)m->recovered[17]<<8));
}
