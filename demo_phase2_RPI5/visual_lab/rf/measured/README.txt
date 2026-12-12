The team's network-analyser measurement of one RFID antenna channel (prototype 1), taken on
2026-12-06 and given by the user that evening. Both files are exactly as NanoVNA Saver exported
them (Touchstone 2-port, "# HZ S RI R 50", 10.00 to 17.00 MHz, 101 points, 70 kHz steps):

  proto1.s2p            sha256 901619e61110b5fd75e9ae9ff75bb26b0df25b72259204e7c97e2f08403b56c2
  proto1_flipped.s2p    sha256 2c775e3edb7fa297deb77ac164ee1d50e83f918026ff75f09c9c729d6e36e7aa
                        (the same channel with the analyser's two ports swapped)

Each holds S11 and S21 from one sweep; S12 and S22 are written as 0. As in the team's own script
(calc_zdiff.py, final/team_data/2026-12-06-vna), the reverse terms are taken as S12 = S21 and
S22 = S11, the differential reflection is Sdd11 = (S11 - S12 - S21 + S22) / 2, and the differential
impedance Zdiff = 2 Z0 (1 + Sdd11) / (1 - Sdd11), with Z0 = 50 ohm.

WHERE: at the U.FL connector, which the user says is "connected between the selection FETs and the
series capacitors": between the antenna switch (Q300, Q302) and the series capacitors (C300, C307
with their trims C303, C306), looking toward the antenna. So Zdiff is the network of the series
capacitors, the parallel capacitors, the damping resistors and the coil; not the reader chip's
pins. In the model (rf_match.h) that is the impedance after the series capacitors, RFM_UFL.

tools/rf_data.c reads both files (make rf_data; --ufl and --ufl-check) and refuses them when they
disagree; make check_rf_data checks what it writes.
