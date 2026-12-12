/* hw_facts.h - every hardware fact the talk's captions state, each with the file that says it and a
 * needle: a piece of that file's text that must still be there (deck_hw.md 2.13).
 *
 * The hardware slides' captions (TK/hw_captions.c and the overlay pages) take their claims from here,
 * and tools/check_talk_facts.py (make check_talk_hw) opens every file and fails when a needle is gone,
 * so a change in the firmware or the design files cannot leave a false caption on the CRT. A fact with
 * several sources has one row for each, with the same id and the same text. Files: chessboard_play/
 * is the chessboard's firmware (the team's repository; LAB_CHESSBOARD_FW, else ../../../chessboard_play
 * or ../chessboard_play), control_board_fw/ and demo_phase2_RPI3B/ sit beside this project, every other
 * path is inside demo_phase2_RPI5. A needle is found with every run of white space taken as one space,
 * and where it starts or ends with a letter or a digit it must stand as a whole word there ("= 70"
 * does not pass for "= 700"). F01 to F33 are deck_hw.md's (it has no F32; F23-IN is F23's 12 V input
 * on its own); F34 to F37 are claims its captions make besides them. Pure C: both programs may include it. */
#ifndef TALK_HW_FACTS_H
#define TALK_HW_FACTS_H
#include <stddef.h>
#include <string.h>

/* The two figures the team wrote down and nobody here measured (OPEN.md A9, F24 and F23-IN below).
 * Every caption reads them from these lines; if the user says they are wrong, the fall-backs are
 * "several sweeps a second" and "DC in". */
#define HW_SWEEP_RATE "3 to 5 sweeps a second"
#define HW_POWER_IN "12 V"

typedef struct { const char *id, *text, *file, *needle; } HwFact;

static const HwFact hw_facts[] = {
    /* the chessboard: its RFID boards and their reader */
    { "F01", "16 RFID boards", "chessboard_play/README.md", "scans 16 \"RFID Chess Squares\" boards (64 squares)" },
    { "F01", "16 RFID boards", "chessboard_play/source/config/app_config.h", "#define NUM_CHAINS 4" },
    { "F01", "16 RFID boards", "chessboard_play/source/config/app_config.h", "#define BOARDS_PER_CHAIN 4" },
    { "F02", "64 squares, 4 on each board", "chessboard_play/source/config/app_config.h", "#define NUM_SQUARES 64" },
    { "F02", "64 squares, 4 on each board", "chessboard_play/source/config/app_config.h", "#define ANTENNAS_PER_BOARD 4" },
    { "F03", "one ST25R100 reader on each board (U100)", "chessboard_play/source/drivers/rfid_board.h", "One \"RFID Chess Squares\" board: an ST25R100 reader, four antennas" },
    { "F03", "one ST25R100 reader on each board (U100)", "visual_lab/assets/schematics/rfid_8.schviz", "ST25R100-CMET" },
    { "F03", "one ST25R100 reader on each board (U100)", "visual_lab/assets/boards/rfid.pcbviz", "U100 QFN50P400X400X60-25N" },
    { "F04", "13.56 MHz, NFC-A tags", "chessboard_play/source/drivers/st25r100.h", "NFC-A (ISO 14443A, 106 kbps)" },
    { "F04", "13.56 MHz, NFC-A tags", "visual_lab/assets/schematics/rfid_8.schviz", "XRCGB27 27.12 MHz" },
    { "F04", "13.56 MHz, NFC-A tags", "visual_lab/tree3d/rfid_model.h", "#define RFID_CARRIER_HZ 13560000.0" },
    { "F36", "one antenna at a time, through a 2-to-4 demultiplexer", "chessboard_play/source/drivers/rfid_board.h", "2-to-4 demultiplexer, and eight LEDs" },
    { "F36", "one antenna at a time, through a 2-to-4 demultiplexer", "chessboard_play/source/drivers/rfid_board.h", "exactly one antenna EN is always active" },
    { "F31", "the RFID board: 100 x 100 mm, four copper layers", "visual_lab/assets/boards/rfid.pcbviz", "BOUNDS 0 0 100.0000007 100.0000007" },
    { "F31", "the RFID board: 100 x 100 mm, four copper layers", "visual_lab/assets/boards/rfid.pcbviz", "LAYER 1 0.7756004 Top Layer" },
    { "F31", "the RFID board: 100 x 100 mm, four copper layers", "visual_lab/assets/boards/rfid.pcbviz", "LAYER 2 0.5400992 Layer 1" },
    { "F31", "the RFID board: 100 x 100 mm, four copper layers", "visual_lab/assets/boards/rfid.pcbviz", "LAYER 3 -0.5400992 Layer 2" },
    { "F31", "the RFID board: 100 x 100 mm, four copper layers", "visual_lab/assets/boards/rfid.pcbviz", "LAYER 32 -0.7756004 Bottom Layer" },

    /* the chessboard control board */
    { "F05", "PSoC 62, CY8C624AAZI-S2D44", "chessboard_play/README.md", "(PSoC 62, **CY8C624AAZI-S2D44**)" },
    { "F05", "PSoC 62, CY8C624AAZI-S2D44", "chessboard_play/source/config/board_pins.h", "CY8C624AAZI-S2D44, 128-TQFP" },
    { "F06", "FreeRTOS, six tasks: the host link, four chains, the game", "chessboard_play/README.md", "FreeRTOS firmware for the ECE453 Chessboard Control Board" },
    { "F06", "FreeRTOS, six tasks: the host link, four chains, the game", "chessboard_play/README.md", "| `Host` | 5 |" },
    { "F06", "FreeRTOS, six tasks: the host link, four chains, the game", "chessboard_play/README.md", "| `Chain_A0..A3` | 3 |" },
    { "F06", "FreeRTOS, six tasks: the host link, four chains, the game", "chessboard_play/README.md", "| `Game` | 2 |" },
    { "F06", "FreeRTOS, six tasks: the host link, four chains, the game", "chessboard_play/main.c", "task_game_start(); task_host_start(); task_chain_start();" },
    { "F07", "four chains read at once, one task each", "chessboard_play/README.md", "the 4 chains run in parallel" },
    { "F07", "four chains read at once, one task each", "chessboard_play/source/tasks/task_chain.c", "ok = xTaskCreate(task_chain, names[c], TASK_CHAIN_STACK, ctx, TASK_CHAIN_PRIORITY, NULL);" },
    { "F33", "4 SPI and 4 I2C buses, 16 chip selects", "chessboard_play/source/config/board_pins.h", "A0 SPI -> SCB1" },
    { "F33", "4 SPI and 4 I2C buses, 16 chip selects", "chessboard_play/source/config/board_pins.h", "A3 SPI -> SCB3" },
    { "F33", "4 SPI and 4 I2C buses, 16 chip selects", "chessboard_play/source/config/board_pins.h", "I2C -> SCB11 (A0), SCB2 (A1), SCB6 (A2), SCB12 (A3)" },
    { "F33", "4 SPI and 4 I2C buses, 16 chip selects", "chessboard_play/source/config/board_pins.h", "#define CHAIN3_SPI_CS3 P5_7" },
    { "F16", "4 FFC ports; SPI at 2 MHz, I2C at 100 kHz", "visual_lab/tree3d/circuit_sources.txt", "Four distinct J200 FFC instances on chess controller: A0,A1,A2,A3." },
    { "F16", "4 FFC ports; SPI at 2 MHz, I2C at 100 kHz", "chessboard_play/source/config/app_config.h", "#define RFID_SPI_FREQ_HZ 2000000u" },
    { "F16", "4 FFC ports; SPI at 2 MHz, I2C at 100 kHz", "chessboard_play/source/config/app_config.h", "#define RFID_I2C_FREQ_HZ 100000u" },
    { "F08", "128 square LEDs", "chessboard_play/docs/packet.md", "drives 128 square LEDs" },
    { "F09", "reports every change", "chessboard_play/docs/packet.md", "| `0x86` | `PKT_EVT_SQUARE` |" },
    { "F09", "reports every change", "visual_lab/play/chessboard.c", "#define CONFIG_SQUARE_EVENTS 0x01" },
    { "F10", "knows no chess rules", "chessboard_play/docs/packet.md", "The board knows nothing about chess rules." },
    { "F24", HW_SWEEP_RATE, "chessboard_play/docs/packet.md", "Roughly 3–5 full-board sweeps per second (tag-dependent)" },
    { "F25", "a tag read counts at once; an empty square needs two reads", "chessboard_play/source/config/app_config.h", "#define GAME_DEBOUNCE_READS 2" },
    { "F25", "a tag read counts at once; an empty square needs two reads", "chessboard_play/source/config/app_config.h", "(a tag read counts at once)" },
    { "F25", "a tag read counts at once; an empty square needs two reads", "chessboard_play/source/app/game_state.c", "An empty square needs GAME_DEBOUNCE_READS reads in a row" },
    { "F26", "each change goes to the Pi 5 as a square event", "chessboard_play/docs/packet.md", "| `0x86` | `PKT_EVT_SQUARE` |" },
    { "F26", "each change goes to the Pi 5 as a square event", "visual_lab/play/chessboard.c", "EVT_SQUARE changes one" },
    { "F27", "the Pi 5 matches it to a legal move; GO confirms it", "visual_lab/play/README.txt", "Put it down: a legal move lights its path in green" },
    { "F27", "the Pi 5 matches it to a legal move; GO confirms it", "visual_lab/play/README.txt", "GO (the input board's right-hand button) plays it." },
    { "F27", "the Pi 5 matches it to a legal move; GO confirms it", "visual_lab/play/play_game.c", "if (go && G.check.verdict == CHECK_MOVE) {" },
    { "F28", "each antenna read waits on the field: 2 + 2 + 5 ms", "chessboard_play/source/config/app_config.h", "#define ANT_SWITCH_FIELD_OFF_MS 2" },
    { "F28", "each antenna read waits on the field: 2 + 2 + 5 ms", "chessboard_play/source/config/app_config.h", "#define ANT_SWITCH_SETTLE_MS 2" },
    { "F28", "each antenna read waits on the field: 2 + 2 + 5 ms", "chessboard_play/source/config/app_config.h", "#define SCAN_GUARD_TIME_MS 5" },
    /* the multiplexing on ctrl_scan (lane scan-board, round 1): who shares what so 64 squares are read */
    { "F38", "a chain's four boards share its buses: one chip select each, CS0 to CS3", "chessboard_play/source/config/app_config.h", "#define BOARDS_PER_CHAIN 4 /* One RFID board per chip select */" },
    { "F38", "a chain's four boards share its buses: one chip select each, CS0 to CS3", "chessboard_play/source/config/board_pins.h", "#define CHAIN3_SPI_CS3 P5_7" },
    { "F38", "a chain's four boards share its buses: one chip select each, CS0 to CS3", "visual_lab/assets/schematics/rfid_4.schviz", "SPI Chip Select" },
    { "F38", "a chain's four boards share its buses: one chip select each, CS0 to CS3", "chessboard_play/source/config/app_config.h", "#define RFID_CTRL_EXP_ADDR(slot) (uint8_t)(TCA9534A_BASE_ADDR + 2u * (slot))" },
    { "F39", "S0 and S1 pick the antenna: a 2-to-4 demux turns on its FETs", "chessboard_play/source/drivers/rfid_board.h", "P0 = S0, P1 = S1 antenna select" },
    { "F39", "S0 and S1 pick the antenna: a 2-to-4 demux turns on its FETs", "visual_lab/assets/schematics/rfid_2.schviz", "Thus, we make a 2-4 demux by allowing the top bit, S1, to select which of" },
    { "F39", "S0 and S1 pick the antenna: a 2-to-4 demux turns on its FETs", "visual_lab/assets/schematics/rfid_3.schviz", "This in turn opens the Multiplexer FETs Q300A and Q302A and" },
    { "F40", "WUPA; an empty square gives no answer within 1 ms", "chessboard_play/source/drivers/nfc_a.c", "#define NFC_A_WUPA_TIMEOUT_US 1000u" },
    { "F40", "WUPA; an empty square gives no answer within 1 ms", "chessboard_play/source/drivers/nfc_a.c", "cmd[0] = NFC_A_CMD_WUPA;" },
    { "F41", "a chain pauses 2 ms between sweeps", "chessboard_play/source/config/app_config.h", "#define SCAN_SWEEP_IDLE_MS 2" },
    { "F41", "a chain pauses 2 ms between sweeps", "chessboard_play/source/tasks/task_chain.c", "vTaskDelay(pdMS_TO_TICKS(SCAN_SWEEP_IDLE_MS));" },

    /* the link between the chessboard control board and the input board */
    { "F17", "UART 115200 on the RJ45, 80-byte frames, CRC-16, every 20 ms", "chessboard_play/docs/packet.md", "| Connector (control board) | J400, RJ45" },
    { "F17", "UART 115200 on the RJ45, 80-byte frames, CRC-16, every 20 ms", "chessboard_play/docs/packet.md", "| Format | UART, **115200 baud, 8N1**, LSB first |" },
    { "F17", "UART 115200 on the RJ45, 80-byte frames, CRC-16, every 20 ms", "chessboard_play/docs/packet.md", "**Every frame is exactly 80 bytes**" },
    { "F17", "UART 115200 on the RJ45, 80-byte frames, CRC-16, every 20 ms", "chessboard_play/docs/packet.md", "**CRC-16/CCITT-FALSE**" },
    { "F17", "UART 115200 on the RJ45, 80-byte frames, CRC-16, every 20 ms", "control_board_fw/source/cb_link.h", "#define CB_LINK_POLL_US 20000u" },
    { "F34", "two wires and two grounds", "chessboard_play/docs/packet.md", "3 and 4 = **driven low by both boards** (ground wires)" },

    /* the input board */
    { "F11", "PSoC 6 module, CYBLE-416045-02", "visual_lab/board_io/PROTOCOL.txt", "SWD to the PSoC 6 (U300, CYBLE-416045-02)" },
    { "F12", "a push dial, two buttons, four digits, three lamps", "visual_lab/board_io/PROTOCOL.txt", "leds: bit 0 D401 (beside SW400), bit 1 D900 (beside SW900), bit 2 D510 (beside the dial)" },
    { "F12", "a push dial, two buttons, four digits, three lamps", "visual_lab/board_io/PROTOCOL.txt", "buttons: bit 0 the dial's push switch (SW500), bit 1 SW400, bit 2 SW900" },
    { "F12", "a push dial, two buttons, four digits, three lamps", "visual_lab/board_io/PROTOCOL.txt", "TCA9534 U800-U803 at 0x24-0x27 -> DS800-DS803" },
    { "F12", "a push dial, two buttons, four digits, three lamps", "visual_lab/board_io/PROTOCOL.txt", "Encoder S500 (Bourns PEC11R-4220F-S0024: 24 detents" },
    { "F13", "edges caught in interrupts, stamped by a 1 MHz clock", "control_board_fw/source/hw_psoc6.c", "The microsecond clock: TCPWM0 counter 0, 32 bits, CLK_PERI / 100 = 1 MHz" },
    { "F13", "edges caught in interrupts, stamped by a 1 MHz clock", "control_board_fw/source/hw_psoc6.c", "static void encoder_isr(void)" },
    { "F13", "edges caught in interrupts, stamped by a 1 MHz clock", "control_board_fw/source/hw_psoc6.c", "static void buttons_isr(void)" },
    { "F13", "edges caught in interrupts, stamped by a 1 MHz clock", "visual_lab/board_io/PROTOCOL.txt", "T is the board's microsecond clock" },
    { "F14", "the bridge to USB", "visual_lab/board_io/PROTOCOL.txt", "The board has its own KitProg3 (U305)" },
    { "F14", "the bridge to USB", "visual_lab/board_io/PROTOCOL.txt", "a USB-UART bridge to the PSoC's SCB5 UART" },
    { "F37", "one cable to the Pi 5 for both boards", "visual_lab/board_io/PROTOCOL.txt", "The Pi never talks to it directly: its commands go in CB lines, its messages come back as @CB lines." },
    { "F18", "USB, UART 115200, text lines", "visual_lab/board_io/PROTOCOL.txt", "115200 baud, 8 data bits, no parity, 1 stop bit, no flow control." },
    { "F18", "USB, UART 115200, text lines", "visual_lab/board_io/PROTOCOL.txt", "ASCII text lines ending in" },

    /* the power board */
    { "F23", "a TPS543820 buck makes 5 V (2.2 MHz, 1 uH coil); a TLV1117LV33 makes 3.3 V from it; the rails go out on RJ45", "visual_lab/tree3d/circuit_sources.txt", "U300 TPS543820RPYR; L300 IHLP2525CZER1R0M01 = 1 uH." },
    { "F23", "a TPS543820 buck makes 5 V (2.2 MHz, 1 uH coil); a TLV1117LV33 makes 3.3 V from it; the rails go out on RJ45", "visual_lab/tree3d/circuit_sources.txt", "R305=4.7k (FSEL→GND): 2.2 MHz." },
    { "F23", "a TPS543820 buck makes 5 V (2.2 MHz, 1 uH coil); a TLV1117LV33 makes 3.3 V from it; the rails go out on RJ45", "visual_lab/tree3d/circuit_sources.txt", "U200 TLV1117LV33DCYT is a linear 3.3V regulator powered from V5P0." },
    { "F23", "a TPS543820 buck makes 5 V (2.2 MHz, 1 uH coil); a TLV1117LV33 makes 3.3 V from it; the rails go out on RJ45", "visual_lab/tree3d/circuit_sources.txt", "POWER J602 / CHESS J300..303 / SENSOR J100 RJ45 rail pinout: 1,2=3V3;3,6=V_USR(12V scenario);4,5=GND;7,8=5V." },
    { "F23-IN", HW_POWER_IN, "chessboard_play/README.md", "confirm 3V3/5V/12V reach each breakout" },
    { "F35", "the input: a barrel jack, J400", "visual_lab/assets/schematics/power_3.schviz", "Barrel Jack" },
    { "F35", "the input: a barrel jack, J400", "visual_lab/assets/boards/power.pcbviz", "J400 TENSILITY_54-00129" },

    /* the Pis, the link between them and the CRTs */
    { "F15", "the game, the engine and the graphics; 1600 x 1200 at 70 Hz", "visual_lab/play/play_game.c", "a person plays the bot on the real chessboard" },
    { "F15", "the game, the engine and the graphics; 1600 x 1200 at 70 Hz", "chess.h", "void generate_legal_moves(chess_state_t *chess_state, chess_move_list_t *legal_moves);" },
    { "F15", "the game, the engine and the graphics; 1600 x 1200 at 70 Hz", "platform/display.ini", "width = 1600 height = 1200" },
    { "F15", "the game, the engine and the graphics; 1600 x 1200 at 70 Hz", "platform/display.ini", "refresh_hz = 70" },
    { "F19", "Ethernet, the state 30 times a second", "config/link.conf", "The two Pis talk over their Ethernet cable only" },
    { "F19", "Ethernet, the state 30 times a second", "config/link.conf", "state_hz = 30" },
    { "F20", "the Pi 3B+ has no rules and no engine", "tools/sync_rpi3b.py", "FORBIDDEN = [\"chess.c\", \"search.c\", \"bot_worker.c\"" },
    { "F22", "1024 x 768 at 60 Hz", "demo_phase2_RPI3B/platform/display.ini", "width = 1024 height = 768 refresh_hz = 60" },

    /* the VGA adapter */
    { "F21", "18 bits: red on GPIO 16-21, green 10-15, blue 4-9; sync on GPIO 2 and 3", "platform/display.ini", "B0..B5 = BCM4..9, G0..G5 = BCM10..15, R0..R5 = BCM16..21." },
    { "F21", "18 bits: red on GPIO 16-21, green 10-15, blue 4-9; sync on GPIO 2 and 3", "visual_lab/tree3d/VGA_NOTES.txt", "VSYNC GPIO2 / physical3; HSYNC GPIO3 / physical5." },
    { "F21", "18 bits: red on GPIO 16-21, green 10-15, blue 4-9; sync on GPIO 2 and 3", "visual_lab/tree3d/vga_signal.c", "static const int header_gpio[40]={-1,-1,2,-1,3," },
    /* 0.70 V is computed from these resistors (vga_dac_voltage(63) = 0.6989 V; tests/talk_hw_test.c checks it) */
    { "F29", "six resistors a colour, 549 ohm to 17.6 k, into 75 ohm: 0 to 0.70 V", "visual_lab/tree3d/vga_signal.c", "const double vga_dac_resistors[6]={549,1100,2200,4420,8760,17600};" },
    { "F29", "six resistors a colour, 549 ohm to 17.6 k, into 75 ohm: 0 to 0.70 V", "visual_lab/tree3d/vga_signal.c", "double g=1.0/75.0,n=0;" },
    { "F29", "six resistors a colour, 549 ohm to 17.6 k, into 75 ohm: 0 to 0.70 V", "visual_lab/tree3d/VGA_NOTES.txt", "Physical schematic bits 0..5 use 549, 1100, 2200, 4420, 8760 and 17600 ohms respectively." },
    { "F29", "six resistors a colour, 549 ohm to 17.6 k, into 75 ohm: 0 to 0.70 V", "visual_lab/assets/schematics/dac_0.schviz", "549 Ohm" },
    { "F29", "six resistors a colour, 549 ohm to 17.6 k, into 75 ohm: 0 to 0.70 V", "visual_lab/assets/schematics/dac_0.schviz", "17.6K Ohm" },
    /* 70 = 189,000,000 / (2160 x 1250), checked by tests/talk_hw_test.c */
    { "F30", "a 189 MHz pixel clock: 2160 x 1250 dots in all, 70 pictures a second", "visual_lab/tree3d/vga_signal_data.h", "#define VGA_PIXEL_CLOCK_HZ 189000000.0" },
    { "F30", "a 189 MHz pixel clock: 2160 x 1250 dots in all, 70 pictures a second", "visual_lab/tree3d/vga_signal_data.h", "#define VGA_H_TOTAL 2160" },
    { "F30", "a 189 MHz pixel clock: 2160 x 1250 dots in all, 70 pictures a second", "visual_lab/tree3d/vga_signal_data.h", "#define VGA_V_TOTAL 1250" },
    { "F30", "a 189 MHz pixel clock: 2160 x 1250 dots in all, 70 pictures a second", "platform/crtctl.py", "(1600, 1200, 70): (189000000, 64, 192, 304, 1, 3, 46, False, False)," },
};
#define HW_FACT_ROWS ((int)(sizeof hw_facts / sizeof hw_facts[0]))

/* A fact's text by its id ("F24"); NULL for an id the table does not have. */
static inline const char *hw_fact_text(const char *id)
{
    for (int i = 0; id && i < HW_FACT_ROWS; i++)
        if (!strcmp(hw_facts[i].id, id)) return hw_facts[i].text;
    return NULL;
}
#endif
