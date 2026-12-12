# Chessboard Control Board firmware

FreeRTOS firmware for the ECE453 Chessboard Control Board (PSoC 62, **CY8C624AAZI-S2D44**). The board scans 16 RFID Chess Squares modules (64 squares) through four breakout chains, detects moves, drives the square LEDs, and talks to the input board over UART (J400).

- Host link protocol: [docs/packet.md](docs/packet.md). Hand this to whoever writes the host side.
- Portable protocol code to copy to the host: [source/protocol/](source/protocol/).

## Build

Run these commands in the ModusToolbox 3.9 shell. Use the external SWD programmer and connector documented in [FLASHING.txt](release/FLASHING.txt).

```sh
make getlibs          # once, or after changing deps/
make build            # or: make vscode, then use the VS Code tasks
make program
```

### What was wrong with `make getlibs` / `make vscode`

There were not two conflicting ModusToolbox installs; only `tools_3.9` is on this machine. The project itself was broken:

1. `Makefile` had `TARGET=PSOC6-GENERIC`, but the BSP folder is `bsps/TARGET_APP_PSOC6-GENERIC`. getlibs could not find the BSP, so none of its dependencies (core-make, recipe-make, PDL, HAL) were resolved, `libs/mtb.mk` stayed empty, and `make vscode` failed with "Libraries not found". It is now `TARGET=APP_PSOC6-GENERIC`.
2. A stale `libs/app.mk` (generated for a multi-project application) and a stale `.mtbqueryapi` cache were removed.
3. The generic BSP was for **CY8C6347BZI-BLD53** (PSoC 63 BLE). The schematic uses **CY8C624AAZI-S2D44**. The BSP was switched with `bsp-assistant-cli change_mcu`, and `design.modus` was fixed for the new die (the missing `PATH_MUX5` was added).
4. FreeRTOS was added (`deps/freertos.mtb`, `COMPONENTS=FREERTOS RTOS_AWARE`, project `FreeRTOSConfig.h`).

## Firmware architecture

```
main.c                 starts tasks
source/config/         board_pins.h (schematic pin map), app_config.h (tunables)
source/drivers/        hardware, no game knowledge
  spi_bus              shared SPI master: HAL (SCB, interrupt-driven async + semaphore) or bit-bang backend, GPIO CS, mutex
  i2c_bus              shared I2C master: HAL (SCB) or bit-bang backend, mutex
  tca9534              I/O expander
  st25r100             NFC reader (ported from agminer-demo3-7segment, now multi-instance)
  nfc_a                ISO 14443-3A activation / UID read (ported from the same project)
  rfid_board           one RFID square board: expanders + reset + antenna demux + LEDs + reader,
                       and the antenna-switching interlock (see below)
  host_link            SPI-slave 80-byte frame transport (SCB7, CS-edge framing)
source/protocol/       packet_protocol.[ch]: portable wire format (shared with host)
source/app/            board_map (square <-> chain/slot/antenna/LED), leds, game_state
source/tasks/          task_chain x4, task_game, task_host
```

| Task | Prio | Role |
|---|---|---|
| `Host` | 5 | SPI-slave protocol engine, SEQ/ACK, forwards commands to `Game` |
| `Chain_A0..A3` | 3 | One per breakout. Owns that chain's SPI, I2C and IRQ; scans 4 boards × 4 antennas; writes LED expanders |
| `Game` | 2 | Debounces readings, binds tag UIDs to pieces, detects moves, executes host commands |

`game_state.c` has no RTOS/HAL dependencies and can be unit tested on a PC.

To add a feature, add a task module in `source/tasks/` that talks to the others through a queue (`task_game_post`, `host_send`) or event bits (`task_chain_signal`). Add new host commands in `packet_protocol.h` and `task_game.c:handle_host_cmd()`.

## Assumptions to verify on the real hardware

These are not on the schematics. Each is a single table or `#define`:

| Assumption | Where |
|---|---|
| RFID board expander straps: controller `0x38 + 2·slot`, LEDs `0x38 + 2·slot + 1` (slot = which of R600–R603 is fitted) | `app_config.h` `RFID_CTRL_EXP_ADDR` / `RFID_LED_EXP_ADDR` |
| Board placement: chain c = ranks 2c..2c+1, slot s = files 2s..2s+1, each board a 2×2 block. Antennas (measured): A1 bottom-right, A2 bottom-left, A3 upper-right, A4 upper-left, with "bottom" toward rank 1 | `board_map.c` |
| LED colors and squares (measured): red = odd D80x, green = even, D80n = expander Pn. A1 = D801/D800, A2 = D803/D802, A3 = D807/D806, A4 = D805/D804. Demux: A1 = Y3, A2 = Y2, A3 = Y1, A4 = Y0 | `board_map.c` |
| ST25R100 RESET is active high (held in reset by the D100/R100 pull-up until expander P2 drives low) | `RFID_RESET_ACTIVE_HIGH` |

## Antenna switching interlock

`rfid_board.c` is the only code that changes the RF field or the demux select lines (S0/S1). Every antenna change follows:

```text
field off -> ANT_SWITCH_FIELD_OFF_MS -> write S0/S1 -> ANT_SWITCH_SETTLE_MS -> field on
```

- Before S0/S1 are written, the ST25R100 Operation register is read back. If tx_en is still set (or the read fails), the switch is refused.
- The field is turned off as soon as each antenna read finishes.
- Re-initialising a running board takes the field down first, and the first field-on after power-up waits for the settle time.

Both periods are 10 ms for bring-up (`app_config.h`). At these values each antenna costs about 30 ms (10 + 10 + 5 ms ISO guard time + activation), so one chain sweep of 16 antennas takes about 0.5 s; the 4 chains run in parallel.

## RFID test console (J101)

`APP_BRINGUP_CONSOLE 1` in `app_config.h` (the current setting) replaces the normal firmware with a console-controlled test of one RFID board (`BRINGUP_CHAIN` / `BRINGUP_SLOT`, default J200_A2 CS0). It is a port of the Chessboard-RFID-Test-Board console, with the same commands and safeguards, using the chain's SCB SPI and SCB I2C exactly as the real firmware does.

Connect a 3.3 V USB-serial adapter to J101: pin 1 is the MCU's TX, pin 2 its RX. J101 has no ground pin, so run a ground wire to any board ground. Use 115200 8N1 and type `h`.

| Command | Effect |
|---|---|
| `s` | status: board, reader state, IC ID, drive, timing, per-antenna counts (A1..A4) |
| `a 1`..`a 4` / `a *` | scan one antenna (silkscreen A1..A4) or all; `a1` also works |
| `p` | pause / resume scanning (field off while paused) |
| `d <n>` | TX driver resistance, higher = less RF power; re-initialises the reader. Refused below `TX_DRIVER_RES_MIN` and while a FAULT is latched |
| `x` | reader diagnostics: IC ID, Operation, regulator mode, `d_res`, Display 1 (`i_lim`, `agd_ok`, `osc_ok`, VDD_DR setting) with the field off and on |
| `f <ms>` | hold the field on the first selected antenna for up to 5000 ms, checking `i_lim` every 10 ms and cutting the field the moment it trips. Use this to measure driver current |
| `r` | reset and re-initialise the reader; clears a latched FAULT |
| `o` / `t` / `g <ms>` | interlock field-off time, settle time, guard time |
| `v` | verbose: every read with its duration |
| `c` | clear statistics |
| `i` | I2C scan of 0x38..0x3F on the chain |
| `l <0-7>` / `l 8` / `l` | light only LED pin Pn (D80n), all eight, or back to normal: for mapping LEDs to squares and checking a dead LED |

Safeguards, always on: a current-limit FAULT stays latched with the reader held in reset until `r`; `d` is refused while it is latched; the drive drops back to the boot value after a FAULT; `d` refuses values below `TX_DRIVER_RES_MIN`; `f` cuts the field at the first `i_lim`.

`BRINGUP_MODE 0` (current, regular): boots scanning A1–A4 at `d_res 12` (lowest current that reads all four antennas), lowest allowed 8. Check the supply current with `f` on each antenna before lowering `TX_DRIVER_RES_MIN`.

`BRINGUP_MODE 1` (for a newly built board): boots **paused** with the field off, at `d_res 12`, and stays paused after `r` clears a FAULT.

The board's LEDs still follow along: green while a tag is read on a square, red while reads there fail, and all four red while the reader is not running.

## Hardware findings (rev A schematics 11/09/2026, rev B 11/30/2026)

Firmware workarounds are in place where possible. Items marked **rework** cannot be fixed in firmware.

1. **Fixed in rev B: chain A2 SPI pins.** Rev A put CS0–3 on P7_0–P7_3 and MISO/MOSI/SCLK on P7_4/P7_5/P7_6, which no SCB can use, so A2 was bit-banged. Rev B has MOSI P7_0, MISO P7_1, SCLK P7_2, CS0–3 P7_3–P7_6, and A2 now runs on SCB4 like the other chains. Firmware built for rev A drives the wrong A2 pins on a rev B board.
2. **Fixed in rev B: SDA/SCL swap across the breakout connector.** Rev A had pin 9 = SCL, pin 10 = SDA, the reverse of the RFID board's J601. Rev B matches (9 = SDA, 10 = SCL), so `RFID_I2C_SDA_SCL_SWAPPED` is 0 and the SCB I2C blocks are used. Set it to 1 only for a rev A board.
3. **Rework: every signal series resistor is DNP.** Control board R200–R208 (I2C + SPI to each breakout) and, on the RFID boards, R101–R103 (SPI) and R503/R504 (I2C). Nothing reaches the connectors until these are fitted (0 Ω, or 22–33 Ω for damping).
4. **No I2C pull-ups fitted.** Rev B adds pads (R209/R210 per breakout) but marks them DNP. *Workaround:* MCU internal ~5.6 kΩ pull-ups (`RFID_I2C_INTERNAL_PULLUPS`). Marginal for a 4-board cable chain at 100 kHz; fit 2.2–4.7 kΩ to 3V3.
5. **The breakout IRQ lines** are wired-OR open-drain TCA9534 `/INT` outputs. Rev B adds pull-up pads R105–R108, marked DNP. *Workaround:* internal pull-ups on P9_2–P9_5.
6. **Reset supervisor (U102, MCP1316T-29LE): no change needed.** Per DS20001985F §4.5, the watchdog powers up disabled and only arms on the first falling edge at WDI. R101 holds WDI high (it duplicates the internal 52 kΩ pull-up), so the watchdog never arms, and U102 acts purely as a 2.9 V brown-out/power-on reset (200 ms release) plus the SW100 manual reset. Keep R101. Do not route WDI to a GPIO unless the firmware will toggle it at least every 1.12 s. Optional: add a 0.1 µF bypass right at U102 VDD (datasheet §4.3/§5.1, for transient immunity); none is shown on the schematic.
7. **J400 (host SPI) has no ground pin,** and MOSI/MISO share twisted pair 1-2. The boards must share ground another way; keep SCLK ≤ 1 MHz. See docs/packet.md §2.
8. **RFID board:** the NC7SZ19 demux runs on 5 V while S0/S1 come from a 3.3 V TCA9534. Its datasheet gives VIH(min) = 0.7 × VCC = 3.5 V at 5 V, so the logic high is out of spec. Two fixes:
   - Power the demux from 3V3. The NC7SZ19 inputs are 5.5 V tolerant, and VIH at 3.3 V is 2.31 V. The catch is that EN then drives the grounding-FET gates (Q300B/Q302B) and Q301A at 3.3 V instead of 5 V, so check NTJD5121N R_DS(on) at V_GS = 3.3 V.
   - Replace all three NC7SZ19s with one 74AHCT139 (2-to-4 decoder, active-low outputs) on 5 V. Its TTL inputs (VIH 2.0 V) accept 3.3 V logic, and it keeps 5 V gate drive. This is the preferred fix.
9. **The 20 MHz crystal (Y100)** is started at run time by `clock_eco_start()` (`source/drivers/clock_eco.c`, `APP_ENABLE_ECO`), and the PLL that drives CLK_HF0 (144 MHz) is moved onto it. It is not enabled in `design.modus` on purpose: the generated startup code waits forever for a crystal that will not start. The run-time code falls back to the IMO instead. Load caps C100/C101 are now 33 pF for the crystal's 20 pF load. Check `ECO_ESR_OHM` and `ECO_DRIVE_UW` against the RH100 datasheet. Deep Sleep idle is turned off (`APP_LOW_POWER_IDLE 0` in `FreeRTOSConfig.h`): Deep Sleep stops the ECO and PLL, and the board froze on its first wake-up once the PLL ran from the crystal.

## Bring-up checklist

1. Fit the series resistors (finding 3) and confirm 3V3/5V/12V reach each breakout.
2. With one RFID board on chain A0: send `PKT_CMD_GET_DIAG` (or inspect `chains[0].boards[]` in the debugger). Expect `present`, `leds_ok`, `reader_ok` and `ic_id = 0xA9` (0xA8 on rev 1.0 silicon).
3. `PKT_CMD_SET_LEDS` with all bits set confirms the LED mapping; fix `board_map.c` if the colors or squares are off.
4. Place a tagged piece on each square and use `PKT_CMD_GET_SQUARE` to confirm the square mapping.
