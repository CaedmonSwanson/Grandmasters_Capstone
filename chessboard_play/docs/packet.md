# Chessboard Control Board ↔ Host Protocol (v1)

This document specifies the link between the **host PSoC6 board** (it polls; the input board, which passes everything on to the Pi 5) and the **Chessboard Control Board** (it answers; scans 64 RFID squares and drives 128 square LEDs). It is written for whoever implements the host side.

> **Transport: a UART since 2026-12-05** (§2, §3). The link was first an SPI link. On the built boards nearly every SPI frame broke (bad solder joints on an MCU, fixed by reflowing), and the link was moved to a UART on the same J400 pins: it needs no clock or chip select, and it frees two pins to carry ground. The frame format, the messages and the SEQ/ACK rules (§4 onwards) did not change.

The reference definitions are in two portable C files in the control board repo. **Copy them into the host project unchanged.**

- `source/protocol/packet_protocol.h`: frame struct, every message struct, every constant.
- `source/protocol/packet_protocol.c`: `pkt_crc16()`, `pkt_build()`, `pkt_valid()`.

If this document and those files ever disagree, the files win.

---

## 1. What the link does

| Direction | Purpose |
|---|---|
| Board → host | Moves detected on the physical board, the full board state, status, diagnostics. |
| Host → board | Which LEDs to light. Typically **red on the start square, green on the destination square** of the move the engine wants played. Also calibration, configuration and queries. |

The board knows nothing about chess rules. It reports what physically happened. **The host is the authority on legality** and must reconcile board reports against its own game state (see §8).

---

## 2. Physical layer

| Item | Value |
|---|---|
| Connector (control board) | J400, RJ45, `CONN-RJHSE-5080` (a straight cable to the input board's J302) |
| Pinout | 1 = host TX → board RX, 2 = board TX → host RX, 3 and 4 = **driven low by both boards** (ground wires), 5–8 not connected |
| Format | UART, **115200 baud, 8N1**, LSB first |
| Roles | The host sends a frame; the board answers every valid host frame with one frame |
| Logic level | 3.3 V |
| Control board MCU pins | SCB7 UART: P4_0 RX, P4_1 TX; P4_2 and P4_3 GPIO outputs, low |
| Input board MCU pins | P9.0 TX, P9.1 RX, a UART in software (SCB2's own UART has these two pins the other way round); P9.2 and P9.3 outputs, low |

> ⚠️ **Hardware notes**
>
> 1. **J400 has no ground pin.** Pins 3 and 4 (the SPI clock and select on the PCB) are driven low at both ends and act as ground wires; the boards should still share ground through the power cable as well.
> 2. In a standard T568A/B cable pins 1–2 are one twisted pair, so TX and RX share a pair. At 115200 baud that is harmless.

---

## 3. Transaction rules

- **Every frame is exactly 80 bytes**, sent without gaps. An exchange is one host frame and the board's 80-byte answer.
- The board finds a host frame by its start byte (`0xA5`) and its CRC. Bytes that do not form a valid frame are skipped, so the link finds its place again after noise.
- The board answers **every valid host frame with exactly one frame**, and nothing else. Its answer starts within about 2 ms (one scheduler tick); the input board waits up to 8 ms for it.
- **Recommended polling period: 20 ms.** At 115200 baud an exchange takes about 15 ms. There is no data-ready/IRQ line, so the host must poll.
- The board reads the host's frame before it builds its answer, so a reply to a command can arrive in the same exchange, if the board is not busy.
- No answer, or an answer that fails validation (SOF/version/length/CRC), means "nothing useful this time". Just poll again.

---

## 4. Frame format (80 bytes)

All multi-byte fields are **little-endian**.

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| 0 | 1 | `sof` | `0xA5` host→board, `0x5A` board→host |
| 1 | 1 | `version` | `0x01` |
| 2 | 1 | `type` | Message type (§6, §7) |
| 3 | 1 | `seq` | 1..255 for frames that need an ACK; **0 = nothing to ACK** |
| 4 | 1 | `ack` | Last valid, non-zero `seq` received *from the peer* |
| 5 | 1 | `len` | Payload bytes used, 0..72 |
| 6 | 72 | `payload` | Unused bytes are 0 |
| 78 | 2 | `crc` | CRC-16/CCITT-FALSE over bytes 0..77, little-endian |

**CRC-16/CCITT-FALSE**: poly `0x1021`, init `0xFFFF`, no input/output reflection, xorout `0x0000`. Check value: `"123456789"` → `0x29B1`.

A frame is valid when `sof` matches the direction, `version == 1`, `len <= 72` and the CRC matches (`pkt_valid()`).

### Example frames (verified against the firmware's `pkt_build()`)

Bytes 0–15 are shown; bytes 16–77 are zero unless noted; bytes 78–79 are the CRC.

| Frame | Bytes 0–15 | CRC bytes 78,79 |
|---|---|---|
| Host NOP poll, seq 0, ack 0 | `A5 01 00 00 00 00 00 00 00 00 00 00 00 00 00 00` | `E4 C2` |
| Host GET_INFO, seq 1, ack 0 | `A5 01 01 01 00 00 00 00 00 00 00 00 00 00 00 00` | `A6 D0` |
| Host SHOW_MOVE e2→e4, seq 2, ack 0 | `A5 01 04 02 00 02 0C 1C 00 00 00 00 00 00 00 00` | `DC 14` |
| Host CALIBRATE standard+clear, seq 3 | `A5 01 06 03 00 01 03 00 00 00 00 00 00 00 00 00` | `6D 43` |
| Board EVT_MOVE e2→e4, seq 1, ack 3 | `5A 01 83 01 03 08 01 00 0C 1C 00 01 00 FF 00 00` | `A3 D0` |

---

## 5. Reliability: SEQ / ACK (stop-and-wait in both directions)

The board processes the host's frame before it answers, so think of each exchange as "host drops off a letter, picks up a letter".

### Host → board (commands)

1. Pick a new `seq` (1..255, wrapping 255 → 1; never 0) and send the command.
2. Each board frame's `ack` field holds the last host `seq` the board accepted. When `ack == your seq`, the command has been accepted.
3. Until then, keep sending either NOP frames (`type 0`, `seq 0`) or the same command frame again with the **same** `seq`. The board executes a given `seq` only once, so retransmitting is safe. Recommended: send the command once, poll with NOP, and retransmit if no ACK after ~5 polls.
4. Only one command may be outstanding. Send the next command only after the previous one was ACKed.
5. **Choosing the first `seq` after host boot:** read any valid board frame first and start at `pkt_next_seq(board_frame.ack)`. Otherwise the board's remembered `ack` might equal your first `seq`, and that command would be treated as a duplicate.

The board ACKs a command when it is **queued for execution**, which is effectively immediate. Commands that produce data (`GET_*`, `CALIBRATE`, `RESYNC`) answer with a separate message, delivered as described below. Invalid commands are ACKed and answered with `PKT_RSP_NACK`.

### Board → host (messages)

1. When the board has something to say (event, reply), it sends it with `seq` 1..255.
2. It **repeats the same frame (same `seq`) in every transaction** until it sees that `seq` in the `ack` field of a host frame. Then it moves on to its next queued message.
3. The host sets `ack` = the `seq` of the last valid board frame it received with `seq != 0`, in **every** frame it sends (NOPs included).
4. **The host must de-duplicate:** a board frame whose `seq` equals the last one already processed is a repeat. Ignore it.
5. When the board has nothing queued it sends **`PKT_MSG_STATUS` with `seq = 0`**. It needs no ACK and is always the latest snapshot.

The host's ACK of a message rides in its next frame, and the board answers that frame with its next message straight away, so a steady stream moves one message per exchange: ~50 messages/s at 20 ms polling, far more than a chess game needs. (Over the old SPI link each message took at least two transactions.)

### Reference host loop (pseudo-C)

```c
static uint8_t host_seq;          // last seq we used
static uint8_t board_last_seq;    // last board seq we processed (our ack)
static bool    cmd_pending;
static pkt_frame_t cmd_frame;

void host_poll(void)              // call every 20 ms
{
    pkt_frame_t tx, rx;

    if (cmd_pending)    /* (re)send the outstanding command with a fresh ack */
        pkt_build(&tx, PKT_SOF_HOST, cmd_frame.type, cmd_frame.seq,
                  board_last_seq, cmd_frame.payload, cmd_frame.len);
    else
        pkt_build(&tx, PKT_SOF_HOST, PKT_CMD_NOP, 0, board_last_seq, NULL, 0);

    link_exchange_80(&tx, &rx);   // send 80 bytes, read the board's 80-byte answer

    if (!pkt_valid(&rx, PKT_SOF_BOARD)) return;          // board busy/noise: try later
    if (cmd_pending && rx.ack == cmd_frame.seq) cmd_pending = false;
    if (rx.seq != 0 && rx.seq != board_last_seq) {
        board_last_seq = rx.seq;                          // ACK it in our next frame
        handle_board_message(&rx);                        // EVT_MOVE, RSP_*, ...
    } else if (rx.type == PKT_MSG_STATUS) {
        handle_status((pkt_status_t *)rx.payload);
    }
}

bool host_send_cmd(uint8_t type, const void *p, uint8_t len)
{
    if (cmd_pending) return false;                        // one at a time
    host_seq = pkt_next_seq(host_seq);
    pkt_build(&cmd_frame, PKT_SOF_HOST, type, host_seq, board_last_seq, p, len);
    cmd_pending = true;
    return true;
}
```

(Production code should also retransmit after a few polls without an ACK, and pass payloads through `memcpy` rather than casting, to avoid unaligned access.)

---

## 6. Encodings (shared with `chess-engine/chess.h`)

**Square index:** `square = rank * 8 + file`, so a1 = 0, h1 = 7, e2 = 12, e4 = 28, a8 = 56, h8 = 63. `0xFF` (`PKT_SQUARE_NONE`) means "no square".

**Bitmaps:** `uint64_t`, bit *n* = square *n*.

**Piece byte:** bits 0–2 type, bit 3 color (0 white, 1 black). This is exactly `chess_state_t.board[]`.

| Type | Value | | Type | Value |
|---|---|---|---|---|
| empty | 0 | | rook | 4 |
| pawn | 1 | | queen | 5 |
| knight | 2 | | king | 6 |
| bishop | 3 | | **unknown** | **7** (occupied by a tag not yet bound to a piece; color bit meaningless) |

**Move type:** exactly `chess_move_t.type`: 0 normal, 1–4 promotion to N/B/R/Q, 16 king-side castle, 17 queen-side castle, 32 en passant.

---

## 7. Message catalog

Payload offsets are relative to frame byte 6. Struct names are from `packet_protocol.h`.

### 7.1 Host → board commands

| Type | Name | Payload | Board response |
|---:|---|---|---|
| `0x00` | `PKT_CMD_NOP` | none (use `seq 0`) | none |
| `0x01` | `PKT_CMD_GET_INFO` | none | `PKT_RSP_INFO`; also clears `JUST_BOOTED` |
| `0x02` | `PKT_CMD_GET_BOARD` | none | `PKT_RSP_BOARD_STATE` |
| `0x03` | `PKT_CMD_SET_LEDS` | `pkt_set_leds_t` (16) | none |
| `0x04` | `PKT_CMD_SHOW_MOVE` | `pkt_show_move_t` (2) | none |
| `0x05` | `PKT_CMD_CLEAR_LEDS` | none | none |
| `0x06` | `PKT_CMD_CALIBRATE` | `pkt_calibrate_t` (1 or 65) | `PKT_RSP_CALIBRATE` |
| `0x07` | `PKT_CMD_RESYNC` | none | `PKT_RSP_BOARD_STATE` |
| `0x08` | `PKT_CMD_SET_CONFIG` | `pkt_config_t` (6) | none |
| `0x09` | `PKT_CMD_GET_SQUARE` | `pkt_get_square_t` (1) | `PKT_RSP_SQUARE` |
| `0x0A` | `PKT_CMD_GET_DIAG` | none | `PKT_RSP_DIAG` |
| `0x0B` | `PKT_CMD_REINIT_READERS` | none | none (watch `STATUS`/`DIAG`) |

**`pkt_set_leds_t`** (16 bytes). This **replaces the entire LED state**.

| Off | Size | Field |
|---:|---:|---|
| 0 | 8 | `red`: bit n = red LED on square n |
| 8 | 8 | `green`: bit n = green LED on square n |

Both bits set on one square lights both LEDs.

**`pkt_show_move_t`** (2 bytes). A convenience form of `SET_LEDS`: red on `from`, green on `to`, every other LED off.

| Off | Size | Field |
|---:|---:|---|
| 0 | 1 | `from` (`0xFF` = none) |
| 1 | 1 | `to` (`0xFF` = none) |

**`pkt_calibrate_t`** (1 or 65 bytes). Binds the tags currently sitting on the board to piece identities, then makes the current physical board the move baseline (§8).

| Off | Size | Field |
|---:|---:|---|
| 0 | 1 | `flags`: bit0 `PKT_CAL_FLAG_STANDARD` = use the standard start position (then `len` may be 1); bit1 `PKT_CAL_FLAG_CLEAR` = forget all previous bindings first |
| 1 | 64 | `pieces[64]`: expected piece on each square (omitted with STANDARD) |

**`pkt_config_t`** (6 bytes)

| Off | Size | Field |
|---:|---:|---|
| 0 | 1 | `flags`: bit0 `PKT_CFG_SQUARE_EVENTS` = send `EVT_SQUARE` for every debounced change; bit1 `PKT_CFG_AUTO_STATE` = send `RSP_BOARD_STATE` after every `EVT_MOVE` |
| 1 | 1 | reserved (0) |
| 2 | 2 | `stable_ms`: quiet time before a change is evaluated as a move. Default 400. 0 = unchanged |
| 4 | 2 | `removal_ms`: quiet time before a *removal-only* change is reported. Default 3000. 0 = unchanged |

Defaults at boot: flags 0, 400 ms, 3000 ms.

**`pkt_get_square_t`** (1 byte): `square`.

### 7.2 Board → host messages

| Type | Name | Payload |
|---:|---|---|
| `0x80` | `PKT_MSG_STATUS` | `pkt_status_t` (16). Idle filler, `seq 0` |
| `0x81` | `PKT_RSP_INFO` | `pkt_info_t` (12) |
| `0x82` | `PKT_RSP_BOARD_STATE` | `pkt_board_state_t` (67) |
| `0x83` | `PKT_EVT_MOVE` | `pkt_move_t` (8) |
| `0x84` | `PKT_RSP_CALIBRATE` | `pkt_calibrate_result_t` (20) |
| `0x85` | `PKT_RSP_SQUARE` | `pkt_square_info_t` (15) |
| `0x86` | `PKT_EVT_SQUARE` | `pkt_square_event_t` (4) |
| `0x87` | `PKT_RSP_DIAG` | `pkt_diag_t` (68) |
| `0x8F` | `PKT_RSP_NACK` | `pkt_nack_t` (3) |

**`pkt_status_t`** (16)

| Off | Size | Field |
|---:|---:|---|
| 0 | 1 | `flags`: `0x01` CALIBRATED (any tag bound), `0x02` SCANNING (every present reader running), `0x04` STABLE (board quiet ≥ stable_ms), `0x08` DIFF (physical ≠ move baseline), `0x10` READER_FAULT, `0x80` JUST_BOOTED (until first `GET_INFO`) |
| 1 | 1 | `pending`: messages queued behind this frame |
| 2 | 2 | `state_seq`: increments every time the baseline changes |
| 4 | 8 | `occupancy`: live debounced occupancy bitmap |
| 12 | 2 | `boards_present`: bit (chain×4 + slot) |
| 14 | 2 | `readers_ok`: bit (chain×4 + slot) |

**`pkt_info_t`** (12): `proto_version`, `fw_major`, `fw_minor`, `fw_patch`, `num_chains` (4), `boards_per_chain` (4), `squares_per_board` (4), reserved, `uptime_ms` (u32).

**`pkt_board_state_t`** (67)

| Off | Size | Field |
|---:|---:|---|
| 0 | 2 | `state_seq` |
| 2 | 1 | `flags`: `0x01` DIFF (pieces ≠ baseline), `0x02` UNRESOLVED (sent because a change could not be classified) |
| 3 | 64 | `pieces[64]`: **physical** debounced piece on each square |

**`pkt_move_t`** (8)

| Off | Size | Field |
|---:|---:|---|
| 0 | 2 | `state_seq` after this move |
| 2 | 1 | `from`: `0xFF` = a piece was **added** to the board |
| 3 | 1 | `to`: `0xFF` = a piece was **removed** from the board |
| 4 | 1 | `type`: move type (§6) |
| 5 | 1 | `piece`: the piece that moved, as it was on `from` |
| 6 | 1 | `captured`: captured piece, or 0 |
| 7 | 1 | `captured_sq`: square of the captured piece, or `0xFF` |

**`pkt_calibrate_result_t`** (20): `bound` (u8), `duplicates` (u8, tags rebound to a different piece), `missing` (u64, expected a piece but read no tag), `unexpected` (u64, read a tag on a square expected empty), `state_seq` (u16).

**`pkt_square_info_t`** (15): `square`, `status` (0 empty, 1 tag, 2 error, 3 no reader), `piece`, `uid_len` (0/4/7/10), `uid[10]`, `last_error` (reader status code of the last read; 0 = OK, 1 = no response, 2 = collision, 3 = framing, 4 = overflow, 5 = timeout, 8 = current limit, 9 = bus).

**`pkt_square_event_t`** (4): `square`, `kind` (0 removed, 1 placed, 2 replaced), `piece` (new piece), reserved. Only sent when `PKT_CFG_SQUARE_EVENTS` is enabled. Useful for "piece lifted → show legal moves" UI.

**`pkt_diag_t`** (68): `board[16]` of {`flags` (`0x01` present, `0x02` reader OK, `0x04` current-limit fault, `0x08` LEDs OK), `ic_id`, `errors` (u16)}, then `link_crc_errors` (u16) and `link_partial_frames` (u16). Board index = chain×4 + slot.

**`pkt_nack_t`** (3): `seq` and `type` of the rejected host frame, `error` (1 unknown type, 2 bad length, 3 bad parameter, 4 busy).

---

## 8. How move detection behaves (read this before writing game logic)

The board compares the **physical** board (debounced) with a **baseline**: the board as it was after the last reported change. When the physical board has been quiet for `stable_ms`, it classifies the difference.

| Physical change vs. baseline | Report | Baseline |
|---|---|---|
| 1 square vacated, 1 filled | `EVT_MOVE` from→to. `type` = castle if a king moved two files, en passant if a pawn moved diagonally onto an empty square, promotion if a pawn reached the last rank | advances |
| 1 vacated, 1 square's tag replaced | `EVT_MOVE` capture (`captured`, `captured_sq` set; promotion possible) | advances |
| King + rook moved together (2 vacated, 2 filled) | `EVT_MOVE` king from→to with castle type | advances |
| Pawn moved diagonally *and* the passed pawn removed (2 vacated, 1 filled) | `EVT_MOVE` en passant | advances |
| Only removals, quiet for `removal_ms` | `EVT_MOVE` with `to = 0xFF`, one square per message | that square only |
| Only placements | `EVT_MOVE` with `from = 0xFF`, one square per message | that square only |
| Anything else | `RSP_BOARD_STATE` with `UNRESOLVED`, once per distinct physical state | unchanged |
| Physical board back to baseline (piece lifted and put back) | nothing | unchanged |

**Multi-step moves arrive as several messages.** The host must merge them:

- **Castling done one piece at a time:** `EVT_MOVE` e1→g1 type 16, then a separate rook move h1→f1. Treat the rook move as completing the castle.
- **En passant done one piece at a time:** `EVT_MOVE` e5→d6 type 32 (`captured_sq` = d5), then later `EVT_MOVE` d5→`0xFF` when the captured pawn is lifted off.
- **Capture by removing the victim first:** `EVT_MOVE` d5→`0xFF` (removal, after `removal_ms`), then e4→d5 as a normal move.
- **Piece held in the air for longer than `removal_ms`:** `EVT_MOVE` x→`0xFF`, then `0xFF`→y. Merge them into x→y.
- **Promotion:** the pawn moves to the last rank and the player swaps in the new piece. If the new piece's tag is bound, `type` gives the promotion piece. If not, the board reports queen (`type 4`) and `piece` on that square reads unknown (7). The host decides.

**If the host rejects a move as illegal,** the board's baseline has already advanced. Typical handling: light `SHOW_MOVE(to, from)` to ask the player to undo. The undo arrives as a normal reverse move; the host accepts it and clears the LEDs. If the board and host disagree and you just want to accept the physical board as it is, send `PKT_CMD_RESYNC`.

**`state_seq`** increments on every baseline change. Use it to detect missed events: compare it against your own count, and on mismatch request `GET_BOARD`.

---

## 9. Piece identity (calibration)

Pieces carry NFC tags. The board only sees tag UIDs, so it must learn which UID is which piece:

1. Set up the pieces in the standard start position.
2. Send `PKT_CMD_CALIBRATE` with `flags = 0x03` (STANDARD | CLEAR).
3. Check `PKT_RSP_CALIBRATE`: `bound` should be 32 and `missing` / `unexpected` should be 0. A set bit in `missing` means that square's tag was not read (bad tag or reader). Show it to the user and retry.

To calibrate from an arbitrary position (e.g. after a crash), send `flags = 0x00` plus the 64-byte expected position. Bindings for other tags are kept. Spare promotion pieces can be bound by placing them on empty squares and calibrating with those squares set to the piece (flags = 0, other squares as on the board).

Until calibrated, every occupied square reports piece 7 (unknown). Occupancy-based move detection still works, but castling, en-passant and promotion types cannot be inferred.

---

## 10. Typical host flows

**Startup**

1. Poll NOP until a valid board frame arrives. Take `ack` from it and pick your first `seq` (§5.5).
2. `GET_INFO`. Check `proto_version == 1`.
3. Optional: `SET_CONFIG` (e.g. enable `SQUARE_EVENTS`).
4. Watch `STATUS.flags & SCANNING` and `boards_present` (expect `0xFFFF` when all 16 boards are fitted). Use `GET_DIAG` if any are missing.
5. `CALIBRATE` (standard position).

**Engine's turn**

1. The engine picks a move.
2. `SHOW_MOVE {from, to}` (red start, green destination).
3. The human makes that move on the board. You receive `EVT_MOVE`.
4. If it matches, apply it and send `CLEAR_LEDS`. If not, handle it as in §8.

**Human's turn**

1. Wait for `EVT_MOVE`, validate it with the engine (`generate_legal_moves`), and apply it.
2. On an illegal move, `SHOW_MOVE {to, from}` to request an undo.

**Recovery**

- `STATUS.flags & JUST_BOOTED` seen mid-game means the board rebooted: its bindings and baseline are gone. Re-run `GET_INFO`, then `CALIBRATE` with the host's current position (flags = 0).
- If valid board frames stop arriving for > 500 ms, treat the link as down.

---

## 11. Timing summary

| Item | Value |
|---|---|
| Frame | 80 bytes, CS low throughout |
| CS high between frames | ≥ 1 ms |
| Poll period | 10–20 ms recommended |
| Board scan rate | ~16 squares per chain per sweep, 4 chains in parallel. Roughly 3–5 full-board sweeps per second (tag-dependent) |
| Move reported | `stable_ms` (default 400 ms) after the last piece settles |
| LED command → LEDs change | within one antenna read (≈ 15–25 ms) |
