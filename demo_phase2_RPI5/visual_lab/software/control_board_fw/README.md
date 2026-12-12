# Input board firmware

ModusToolbox firmware for the sensor and input PCB. It reads both buttons and the rotary dial, drives the seven-segment display and indicators, and relays chessboard packets to the Pi 5 over the KitProg3 USB serial port.

- [`source/ctl_logic.c`](source/ctl_logic.c) handles controls and display logic.
- [`source/cb_link.c`](source/cb_link.c) handles the board-to-board UART link.
- [`source/packet_protocol.c`](source/packet_protocol.c) encodes and decodes the serial packets.
- [`source/hw_psoc6.c`](source/hw_psoc6.c) connects the firmware to the PSoC peripherals.
- [`test`](test) provides host tests and a pseudo-terminal hardware simulator.

Install [Infineon ModusToolbox](https://www.infineon.com/design-resources/development-tools/sdk/modustoolbox-software) 3.9 and use its shell to run `make getlibs`, then `make build` and `make program` with the input board attached. `make release` builds the flash image used by the Pi 5's `tools/board_flash.sh`. Run `make host-test` on a machine with Clang to exercise the portable firmware logic.

See the [input board design](../hardware/input-board/) and the [chessboard link protocol](../chessboard_play/docs/packet.md) for wiring.
