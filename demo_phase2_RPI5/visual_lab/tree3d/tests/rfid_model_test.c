#include "rfid_model.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void){
    RfidModel m;rfid_model_init(&m);
    const uint8_t read[]={0x30,0x04};
    assert(rfid_crc_a(read,2)==0xEE26); // Fixed READ command regression vector.
    assert(m.tx[2]==0x26&&m.tx[3]==0xEE);
    assert(!memcmp(m.reply,m.recovered,18));assert(m.crc_ok);
    for(int i=0;i<18;i++)assert(m.parity_ok[i]);
    for(int i=0;i<162;i++){
        assert((m.energy[i][0]>m.energy[i][1])==m.rxbits[i]);
        assert(m.energy[i][m.rxbits[i]?0:1]>.45f);
        assert(m.energy[i][m.rxbits[i]?1:0]<.002f);
    }
    assert(rfid_model_gate(&m,.1f)==1&&rfid_model_gate(&m,.6f)==0);
    assert(rfid_model_gate(&m,163.1f)==0);
    assert(rfid_model_tx(&m,.1f)==0&&rfid_model_tx(&m,.6f)==1);
    int corrupt[162];memcpy(corrupt,m.rxbits,sizeof(corrupt));corrupt[3]^=1;
    uint8_t bytes[18];bool parity[18];rfid_model_decode(corrupt,18,bytes,parity);
    assert(!parity[0]);assert(rfid_crc_a(bytes,16)!=m.rx_crc);
    printf("RF model: READ CRC %02X %02X; RX CRC %04X; 162 decisions and 18 odd parity checks passed; damaged bit detected.\n",m.tx[2],m.tx[3],m.rx_crc);
}
