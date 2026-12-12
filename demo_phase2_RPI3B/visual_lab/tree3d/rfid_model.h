#ifndef ECE453_RFID_MODEL_H
#define ECE453_RFID_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#define RFID_CARRIER_HZ 13560000.0
#define RFID_SUBCARRIER_HZ (RFID_CARRIER_HZ/16.0)
#define RFID_BIT_HZ (RFID_CARRIER_HZ/128.0)
#define RFID_BIT_US (1000000.0/RFID_BIT_HZ)
#define RFID_TX_CELLS 39
#define RFID_RX_CELLS 164
#define RFID_REPLY_BYTES 18

typedef struct {
    uint8_t tx[4],reply[RFID_REPLY_BYTES],recovered[RFID_REPLY_BYTES];
    int txbits[36],rxbits[162],decoded_bits[162];
    float energy[162][2];
    bool parity_ok[RFID_REPLY_BYTES],crc_ok;
    uint16_t rx_crc,calculated_crc;
} RfidModel;
uint16_t rfid_crc_a(const uint8_t *data,int count);
int rfid_odd_parity(uint8_t value);
void rfid_model_init(RfidModel *model);
float rfid_model_tx(const RfidModel *model,float cell);
float rfid_model_gate(const RfidModel *model,float cell);
float rfid_model_bandpass(const RfidModel *model,float cell);
void rfid_model_decode(const int *bits,int bytes,uint8_t *out,bool *parity_ok);
#endif
