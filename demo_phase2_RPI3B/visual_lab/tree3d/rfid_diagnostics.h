// rfid_diagnostics.h - the RFID scene's read-out panels on the main CRT
// (rfid_diagnostics_draw) and the second display's three graphs (drive and
// EMF, receive and bit energy, spectrum), all from the coupled-coil model
// (rfid_physics.h) and the decoded frame (rfid_model.h); the DFT and the bit
// energy are pure functions the tests call.

#ifndef ECE453_RFID_DIAGNOSTICS_H
#define ECE453_RFID_DIAGNOSTICS_H

#include "raylib.h"
#include "rfid_model.h"
#include "rfid_physics.h"

// Overlay coordinates are scene-local. The native layout is 1600 x 1030.
void rfid_diagnostics_init(Font body, Font mono);
void rfid_diagnostics_draw(const RfpTime *time, const RfidModel *model,
                           int width, int height);

void rfid_diagnostics_graphs(const RfpTime *time,const RfidModel *model,Rectangle area);

// The talk: false leaves the READER / TAG panel's INSTANTANEOUS block out (the
// readings of this instant: Ir, eTag, Zrefl, the tag's load) and closes the
// gap. It holds until called again: the talk's slide rfid_board sets it for
// the part on screen (the board false, the field true). The show and play mode
// never call it, so they always draw the block.
void rfid_diagnostics_show_instantaneous(bool shown);

// One-sided, Hann-windowed, amplitude-corrected DFT in dBV (peak volts).
// Frequency of bin k is k * sample_rate / count. No invented spectral data.
// count must be 3..2048; bins must be 1..count/2+1.
bool rfid_diagnostics_spectrum(const float *volts, int count,
                                double sample_rate, float *dbv, int bins);

// Physical receive-signal energy, normalized by its modeled fundamental peak.
// The 162 coded bits are the 18 bytes' eight data bits plus odd parity.
bool rfid_diagnostics_bit_energy(int coded_bit,double energy[2],int *decoded);

// Measurement: the render thread's CPU seconds spent so far in the graphs'
// model sampling (rfid_diagnostics_graphs), including waiting for its helpers.
double rfid_diagnostics_sampling_seconds(void);

#endif
