# Altium designs

| Project | What it does |
| --- | --- |
| [RFID chess squares](rfid-chess-squares/) | Four square antennas, RFID reader, switching circuitry, and LEDs for each module. |
| [Chessboard control board](chessboard-control-board/) | PSoC 62, board breakouts, and the host link. |
| [Input board](input-board/) | PSoC 6, dial, buttons, seven-segment display, and Pi interface. |
| [Power board](power-board/) | 5 V and 3.3 V power rails and distribution connectors. |
| [VGA DAC](vga-dac/) | Resistor DAC and VGA output for the Pi DPI signals. |

Run `git submodule update --init --recursive` from the repository root to fetch the shared ECE 453 Altium parts library. Each design has a `.PrjPcb` to open in Altium Designer with its own schematic and board files. Use the project's `.OutJob` and `.BomDoc` to generate outputs where supplied.

The [reference sheets](reference/) include connector pinouts, the RFID parts list and antenna calculations, and the power budget. The [chessboard firmware](../chessboard_play/README.md#hardware-findings-rev-a-schematics-11092026-rev-b-11302026) records the rework and bring-up notes for the fabricated boards.
