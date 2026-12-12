/**
 * @file packet_protocol.h
 * @brief
 * Host <-> Chessboard Control Board SPI protocol, version 1.
 *
 * PORTABLE: depends only on <stdint.h>/<stdbool.h>/<stddef.h>. Copy this file
 * and packet_protocol.c verbatim into the host (SPI master) project.
 * The full specification is docs/packet.md.
 *
 * Summary
 *   - Host = SPI master, Control Board = SPI slave. Mode 0, MSB first.
 *   - Every transaction is exactly PKT_FRAME_LEN (80) bytes, full duplex.
 *   - The frame the board returns during transaction N was prepared before N
 *     started: replies to a command arrive in a later transaction.
 *   - Stop-and-wait reliability using SEQ/ACK in the header (see docs).
 *   - All multi-byte fields are little-endian.
 */
#ifndef PACKET_PROTOCOL_H
#define PACKET_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__GNUC__) || defined(__clang__)
#define PKT_PACKED __attribute__((packed))
#else
#error "Define PKT_PACKED for this compiler"
#endif

/*****************************************************************************/
/* Frame                                                                     */
/*****************************************************************************/
#define PKT_VERSION             1u

#define PKT_FRAME_LEN           80u
#define PKT_HDR_LEN             6u
#define PKT_CRC_LEN             2u
#define PKT_MAX_PAYLOAD         (PKT_FRAME_LEN - PKT_HDR_LEN - PKT_CRC_LEN)   /* 72 */

#define PKT_SOF_HOST            0xA5u   /* Frames sent by the host (MOSI)  */
#define PKT_SOF_BOARD           0x5Au   /* Frames sent by the board (MISO) */

#define PKT_SEQ_NONE            0u      /* Frame carries nothing that needs an ACK */

typedef struct PKT_PACKED
{
    uint8_t  sof;                       /* PKT_SOF_HOST or PKT_SOF_BOARD          */
    uint8_t  version;                   /* PKT_VERSION                            */
    uint8_t  type;                      /* PKT_CMD_* / PKT_MSG_* / PKT_RSP_* / PKT_EVT_* */
    uint8_t  seq;                       /* 1..255 for ACK-able frames, 0 = none   */
    uint8_t  ack;                       /* Last good SEQ received from the peer   */
    uint8_t  len;                       /* Payload bytes used, 0..72              */
    uint8_t  payload[PKT_MAX_PAYLOAD];  /* Unused bytes are 0                     */
    uint16_t crc;                       /* CRC-16/CCITT-FALSE over bytes 0..77    */
} pkt_frame_t;

/*****************************************************************************/
/* Chess encoding (identical to chess-engine chess.h)                        */
/*****************************************************************************/
/* Square: rank * 8 + file, a1 = 0, h1 = 7, a8 = 56, h8 = 63. */
#define PKT_SQUARE_NONE         0xFFu

/* Piece byte: bits 0-2 type, bit 3 color (0 white, 1 black). */
#define PKT_PIECE_EMPTY         0u
#define PKT_PIECE_PAWN          1u
#define PKT_PIECE_KNIGHT        2u
#define PKT_PIECE_BISHOP        3u
#define PKT_PIECE_ROOK          4u
#define PKT_PIECE_QUEEN         5u
#define PKT_PIECE_KING          6u
#define PKT_PIECE_UNKNOWN       7u      /* Occupied by a tag not bound to a piece */
#define PKT_PIECE_TYPE_MASK     0x07u
#define PKT_PIECE_BLACK         0x08u

/* Move type (identical to chess_move_t.type) */
#define PKT_MOVE_NORMAL         0u
#define PKT_MOVE_PROMO_KNIGHT   1u
#define PKT_MOVE_PROMO_BISHOP   2u
#define PKT_MOVE_PROMO_ROOK     3u
#define PKT_MOVE_PROMO_QUEEN    4u
#define PKT_MOVE_CASTLE_KING    16u
#define PKT_MOVE_CASTLE_QUEEN   17u
#define PKT_MOVE_EN_PASSANT     32u

/*****************************************************************************/
/* Message types                                                             */
/*****************************************************************************/
/* Host -> board */
#define PKT_CMD_NOP             0x00u   /* len 0  - poll; use SEQ 0                 */
#define PKT_CMD_GET_INFO        0x01u   /* len 0  -> PKT_RSP_INFO                   */
#define PKT_CMD_GET_BOARD       0x02u   /* len 0  -> PKT_RSP_BOARD_STATE            */
#define PKT_CMD_SET_LEDS        0x03u   /* pkt_set_leds_t                           */
#define PKT_CMD_SHOW_MOVE       0x04u   /* pkt_show_move_t                          */
#define PKT_CMD_CLEAR_LEDS      0x05u   /* len 0                                    */
#define PKT_CMD_CALIBRATE       0x06u   /* pkt_calibrate_t -> PKT_RSP_CALIBRATE     */
#define PKT_CMD_RESYNC          0x07u   /* len 0  -> PKT_RSP_BOARD_STATE            */
#define PKT_CMD_SET_CONFIG      0x08u   /* pkt_config_t                             */
#define PKT_CMD_GET_SQUARE      0x09u   /* pkt_get_square_t -> PKT_RSP_SQUARE       */
#define PKT_CMD_GET_DIAG        0x0Au   /* len 0  -> PKT_RSP_DIAG                   */
#define PKT_CMD_REINIT_READERS  0x0Bu   /* len 0                                    */

/* Board -> host */
#define PKT_MSG_STATUS          0x80u   /* pkt_status_t, idle filler, SEQ 0         */
#define PKT_RSP_INFO            0x81u   /* pkt_info_t                               */
#define PKT_RSP_BOARD_STATE     0x82u   /* pkt_board_state_t                        */
#define PKT_EVT_MOVE            0x83u   /* pkt_move_t                               */
#define PKT_RSP_CALIBRATE       0x84u   /* pkt_calibrate_result_t                   */
#define PKT_RSP_SQUARE          0x85u   /* pkt_square_info_t                        */
#define PKT_EVT_SQUARE          0x86u   /* pkt_square_event_t                       */
#define PKT_RSP_DIAG            0x87u   /* pkt_diag_t                               */
#define PKT_RSP_NACK            0x8Fu   /* pkt_nack_t                               */

/*****************************************************************************/
/* Host -> board payloads                                                    */
/*****************************************************************************/
typedef struct PKT_PACKED
{
    uint64_t red;                       /* bit n = red LED on square n   */
    uint64_t green;                     /* bit n = green LED on square n */
} pkt_set_leds_t;                       /* 16 */

typedef struct PKT_PACKED
{
    uint8_t from;                       /* red;   PKT_SQUARE_NONE = none */
    uint8_t to;                         /* green; PKT_SQUARE_NONE = none */
} pkt_show_move_t;                      /* 2 */

#define PKT_CAL_FLAG_STANDARD   0x01u   /* Use the standard start position; pieces[] may be omitted */
#define PKT_CAL_FLAG_CLEAR      0x02u   /* Forget every existing UID binding first */

typedef struct PKT_PACKED
{
    uint8_t flags;
    uint8_t pieces[64];                 /* Expected piece on each square */
} pkt_calibrate_t;                      /* 65 (or 1 with PKT_CAL_FLAG_STANDARD) */

#define PKT_CFG_SQUARE_EVENTS   0x01u   /* Send PKT_EVT_SQUARE for every debounced change */
#define PKT_CFG_AUTO_STATE      0x02u   /* Send PKT_RSP_BOARD_STATE after every PKT_EVT_MOVE */

typedef struct PKT_PACKED
{
    uint8_t  flags;                     /* PKT_CFG_*                                    */
    uint8_t  reserved;
    uint16_t stable_ms;                 /* 0 = keep current. Quiet time before a move is evaluated */
    uint16_t removal_ms;                /* 0 = keep current. Quiet time before a removal-only change is reported */
} pkt_config_t;                         /* 6 */

typedef struct PKT_PACKED
{
    uint8_t square;
} pkt_get_square_t;                     /* 1 */

/*****************************************************************************/
/* Board -> host payloads                                                    */
/*****************************************************************************/
#define PKT_STATUS_CALIBRATED   0x01u   /* At least one UID binding exists                 */
#define PKT_STATUS_SCANNING     0x02u   /* Every present reader is scanning                */
#define PKT_STATUS_STABLE       0x04u   /* Physical board unchanged for stable_ms          */
#define PKT_STATUS_DIFF         0x08u   /* Physical board differs from the move baseline   */
#define PKT_STATUS_READER_FAULT 0x10u   /* A reader failed init or hit its current limit   */
#define PKT_STATUS_JUST_BOOTED  0x80u   /* Cleared by the first PKT_CMD_GET_INFO           */

typedef struct PKT_PACKED
{
    uint8_t  flags;                     /* PKT_STATUS_*                       */
    uint8_t  pending;                   /* Board messages queued behind this  */
    uint16_t state_seq;                 /* Increments on every baseline change */
    uint64_t occupancy;                 /* bit n = square n physically occupied */
    uint16_t boards_present;            /* bit (chain*4 + slot)               */
    uint16_t readers_ok;                /* bit (chain*4 + slot)               */
} pkt_status_t;                         /* 16 */

typedef struct PKT_PACKED
{
    uint8_t  proto_version;             /* PKT_VERSION */
    uint8_t  fw_major;
    uint8_t  fw_minor;
    uint8_t  fw_patch;
    uint8_t  num_chains;                /* 4  */
    uint8_t  boards_per_chain;          /* 4  */
    uint8_t  squares_per_board;         /* 4  */
    uint8_t  reserved;
    uint32_t uptime_ms;
} pkt_info_t;                           /* 12 */

#define PKT_BOARD_DIFF          0x01u   /* pieces[] differs from the move baseline */
#define PKT_BOARD_UNRESOLVED    0x02u   /* Sent because the change could not be classified as a move */

typedef struct PKT_PACKED
{
    uint16_t state_seq;
    uint8_t  flags;                     /* PKT_BOARD_* */
    uint8_t  pieces[64];                /* Physical (debounced) piece on each square */
} pkt_board_state_t;                    /* 67 */

typedef struct PKT_PACKED
{
    uint16_t state_seq;                 /* state_seq after this move was applied        */
    uint8_t  from;                      /* PKT_SQUARE_NONE = piece added to the board   */
    uint8_t  to;                        /* PKT_SQUARE_NONE = piece removed from board   */
    uint8_t  type;                      /* PKT_MOVE_*                                   */
    uint8_t  piece;                     /* Piece that moved (as it left 'from')         */
    uint8_t  captured;                  /* Captured piece or PKT_PIECE_EMPTY            */
    uint8_t  captured_sq;               /* Square of the captured piece or NONE         */
} pkt_move_t;                           /* 8 */

typedef struct PKT_PACKED
{
    uint8_t  bound;                     /* Tags bound to pieces by this command          */
    uint8_t  duplicates;                /* Tags already bound to a different piece (rebound) */
    uint64_t missing;                   /* Expected a piece, no tag read                 */
    uint64_t unexpected;                /* Tag read where the square should be empty     */
    uint16_t state_seq;
} pkt_calibrate_result_t;               /* 20 */

#define PKT_SQ_EMPTY            0u
#define PKT_SQ_TAG              1u
#define PKT_SQ_ERROR            2u
#define PKT_SQ_NO_READER        3u

typedef struct PKT_PACKED
{
    uint8_t square;
    uint8_t status;                     /* PKT_SQ_*                         */
    uint8_t piece;
    uint8_t uid_len;                    /* 0, 4, 7 or 10                    */
    uint8_t uid[10];
    uint8_t last_error;                 /* Reader status code of last read  */
} pkt_square_info_t;                    /* 15 */

#define PKT_SQEVT_REMOVED       0u
#define PKT_SQEVT_PLACED        1u
#define PKT_SQEVT_REPLACED      2u

typedef struct PKT_PACKED
{
    uint8_t square;
    uint8_t kind;                       /* PKT_SQEVT_* */
    uint8_t piece;                      /* New piece (EMPTY for REMOVED) */
    uint8_t reserved;
} pkt_square_event_t;                   /* 4 */

#define PKT_DIAG_PRESENT        0x01u
#define PKT_DIAG_READER_OK      0x02u
#define PKT_DIAG_FAULT          0x04u
#define PKT_DIAG_LEDS_OK        0x08u

typedef struct PKT_PACKED
{
    uint8_t  flags;                     /* PKT_DIAG_* */
    uint8_t  ic_id;                     /* ST25R100 IC identity register */
    uint16_t errors;
} pkt_diag_board_t;                     /* 4 */

typedef struct PKT_PACKED
{
    pkt_diag_board_t board[16];         /* index chain*4 + slot */
    uint16_t link_crc_errors;
    uint16_t link_partial_frames;
} pkt_diag_t;                           /* 68 */

#define PKT_NACK_UNKNOWN_TYPE   1u
#define PKT_NACK_BAD_LENGTH     2u
#define PKT_NACK_BAD_PARAM      3u
#define PKT_NACK_BUSY           4u

typedef struct PKT_PACKED
{
    uint8_t seq;                        /* SEQ of the rejected host frame  */
    uint8_t type;                       /* TYPE of the rejected host frame */
    uint8_t error;                      /* PKT_NACK_*                      */
} pkt_nack_t;                           /* 3 */

/*****************************************************************************/
/* Size checks                                                               */
/*****************************************************************************/
_Static_assert(sizeof(pkt_frame_t) == PKT_FRAME_LEN, "frame size");
_Static_assert(sizeof(pkt_set_leds_t) == 16, "set_leds");
_Static_assert(sizeof(pkt_calibrate_t) == 65, "calibrate");
_Static_assert(sizeof(pkt_config_t) == 6, "config");
_Static_assert(sizeof(pkt_status_t) == 16, "status");
_Static_assert(sizeof(pkt_info_t) == 12, "info");
_Static_assert(sizeof(pkt_board_state_t) == 67, "board_state");
_Static_assert(sizeof(pkt_move_t) == 8, "move");
_Static_assert(sizeof(pkt_calibrate_result_t) == 20, "calibrate_result");
_Static_assert(sizeof(pkt_square_info_t) == 15, "square_info");
_Static_assert(sizeof(pkt_square_event_t) == 4, "square_event");
_Static_assert(sizeof(pkt_diag_t) == 68, "diag");
_Static_assert(sizeof(pkt_nack_t) == 3, "nack");

/*****************************************************************************/
/* Helpers (packet_protocol.c)                                               */
/*****************************************************************************/
uint16_t pkt_crc16(const uint8_t *data, size_t len);

/* Fill header, copy payload, zero the rest, compute CRC. */
void pkt_build(pkt_frame_t *f, uint8_t sof, uint8_t type, uint8_t seq, uint8_t ack,
               const void *payload, uint8_t len);

/* True if SOF, version, length and CRC are all valid. */
bool pkt_valid(const pkt_frame_t *f, uint8_t expected_sof);

/* Next sequence number in 1..255 (skips PKT_SEQ_NONE). */
static inline uint8_t pkt_next_seq(uint8_t seq)
{
    return (seq >= 255u) ? 1u : (uint8_t)(seq + 1u);
}

#endif /* PACKET_PROTOCOL_H */
