#include "rfid_diagnostics.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define N 1024
#define TAU 6.283185307179586476925286766559

static void require(int condition,const char *message){
    if(!condition){fprintf(stderr,"FAIL: %s\n",message);exit(1);}
}
static int peak(const float *v,int begin,int end){
    int best=begin;for(int i=begin+1;i<=end;i++)if(v[i]>v[best])best=i;return best;
}
int main(void){
    float samples[N],spectrum[N/2+1];
    const double fs=13.56e6;
    // 847.5kHz lands precisely at bin64 for the actual diagnostic Fs/N.
    for(int i=0;i<N;i++)samples[i]=(float)sin(TAU*64*i/N);
    require(rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1),"valid DFT");
    require(peak(spectrum,1,N/2)==64,"847.5kHz occupies bin64");
    require(fabs(spectrum[64])<.001,"1V peak sine is 0dBV after Hann amplitude correction");
    for(int i=0;i<N;i++)samples[i]=(float)(.01*sin(TAU*64*i/N));
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1);
    require(fabs(spectrum[64]+40)<.001,"10mV peak sine is -40dBV");
    for(int i=0;i<N;i++)samples[i]=.1f;
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1);
    require(fabs(spectrum[0]+20)<.001,"DC bin is not doubled");
    for(int i=0;i<N;i++)samples[i]=(i&1)?-.1f:.1f;
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1);
    require(fabs(spectrum[N/2]+20)<.001,"Nyquist bin is not doubled");
    for(int i=0;i<N;i++)samples[i]=0;
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1);
    for(int i=0;i<=N/2;i++)require(isfinite(spectrum[i])&&spectrum[i]<=-179.99,"zero input gives finite noise floor");
    // Two independent components verify this is an actual transform rather
    // than a curve fitted to the expected subcarrier marker.
    for(int i=0;i<N;i++)samples[i]=(float)(.1*sin(TAU*23*i/N)+.03*cos(TAU*91*i/N));
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+1);
    require(peak(spectrum,15,32)==23&&peak(spectrum,80,100)==91,"two-tone spectral locations");
    require(fabs(spectrum[23]+20)<.005&&fabs(spectrum[91]-20*log10(.03))<.005,"two-tone amplitudes");
    require(!rfid_diagnostics_spectrum(samples,N,0,spectrum,1),"reject invalid sample clock");
    require(!rfid_diagnostics_spectrum(samples,2,fs,spectrum,1),"reject zero-weight Hann window");
    require(!rfid_diagnostics_spectrum(samples,N,fs,spectrum,N/2+2),"reject too many bins");
    RfidModel protocol;rfid_model_init(&protocol);require(rfp_init(&protocol),"physics initializes");
    int bits[162];double energy[2];
    for(int i=0;i<162;i++){
        require(rfid_diagnostics_bit_energy(i,energy,&bits[i]),"physical receive energy calculated");
        require(bits[i]==protocol.decoded_bits[i],"all physical energy decisions match preserved frame");
        require(fmax(energy[0],energy[1])>.1&&fmin(energy[0],energy[1])<.01,"active and quiet Manchester halves separate");
    }
    uint8_t decoded[18];bool parity[18];rfid_model_decode(bits,18,decoded,parity);
    for(int i=0;i<18;i++)require(decoded[i]==protocol.recovered[i]&&parity[i],"physical bytes and odd parity recovered");
    require(rfid_crc_a(decoded,16)==((unsigned)decoded[16]|((unsigned)decoded[17]<<8)),"physical receive CRC_A");
    const RfpParameters *parameters=rfp_parameters();
    double end=parameters->rx_start_s+80*parameters->bit_s;
    for(int i=0;i<N;i++)samples[i]=(float)rfp_state(end-(N-1-i)/fs).receive_v;
    rfid_diagnostics_spectrum(samples,N,fs,spectrum,129);
    require(peak(spectrum,1,128)==64,"physical receive spectrum peaks at 847.5 kHz");
    require(spectrum[64]>-120&&spectrum[64]<0,"physical receiver has finite subvolt spectral amplitude");
    printf("RFID diagnostics: DFT frequencies and amplitudes; all 162 physical receive bits, 18 bytes, parity and CRC_A PASS\n");
    return 0;
}
