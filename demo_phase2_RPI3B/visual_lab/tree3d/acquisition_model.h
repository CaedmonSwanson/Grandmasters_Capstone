/* acquisition_model.h - one sweep of the chessboard's 64 RFID squares, as a model: which chain, board
 * and antenna read each square in each of the 16 scan batches, and the NFC-A exchanges of each read.
 * The scan scene, the system tour's chain labels, the second display's scan and controller views and
 * the link all ask it, so every picture agrees. acquisition_model.c says more, among it the knob
 * scan.measured_map (the built board's measured order). Pure C: no raylib. */
#ifndef LAB_ACQUISITION_MODEL_H
#define LAB_ACQUISITION_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Transport-neutral transactions, NOT a proposed UART/network packet layout.
 * Bytes are NFC-A RF payloads (CRC included, parity/framing excluded), except
 * MUX/FIELD operations, which deliberately carry no invented register values.
 * UID->piece is host-side enrollment, never a claim that NFC encodes a rook. */
#define ACQ_CHAINS 4
#define ACQ_BATCHES 16
#define ACQ_BYTES 32
#define ACQ_SCAN_SECONDS 15.0
#define ACQ_MAX_EVENTS 2048

typedef enum { ACQ_MUX,ACQ_FIELD,ACQ_REQA,ACQ_ANTICOLL_CL1,ACQ_SELECT_CL1,
 ACQ_ANTICOLL_CL2,ACQ_SELECT_CL2,ACQ_UID_MAP,ACQ_READ,ACQ_HALT } AcqOperation;
typedef enum { ACQ_PENDING,ACQ_OK,ACQ_TIMEOUT,ACQ_COLLISION,ACQ_CRC_ERROR,ACQ_UNMAPPED } AcqStatus;
typedef struct {
 uint64_t timestamp_us;
 uint32_t duration_us;
 uint8_t chain,board,antenna,square;
 AcqOperation operation;
 AcqStatus status;
 uint8_t tx[ACQ_BYTES],rx[ACQ_BYTES],uid[7];
 uint8_t tx_len,rx_len,uid_len;
 uint16_t tx_bits;
 char piece;
} AcqEvent;
typedef struct {
 AcqEvent chain[ACQ_CHAINS];
 uint64_t time_us,duration_us,revealed;
 int completed,occupied,pending,batch,events_seen;
 double batch_fraction;
 bool recording,modeled,replay_rejected;
 char pieces[64];
 char source[192];
 char replay_error[192];
} AcqSnapshot;

/* The square (rank * 8 + file, a1 = 0) that chain 0..3 reads in scan batch 0..15 (batch = board * 4 +
 * antenna), and a square's batch: the show's first guess, or the built board's measured order with
 * the knob scan.measured_map (acquisition_model.c). -1 outside the board. */
int acq_square_for_batch(int batch,int chain);
int acq_batch_for_square(int square);
int acq_scan_count(double elapsed);
bool acq_revealed(int square,double elapsed);
const char *acq_operation_name(AcqOperation operation);
const char *acq_status_name(AcqStatus status);
/* elapsed: scene seconds since the scan began (SCAN time - 5). With the knob scan.board_ms_per_s on, the
 * snapshot follows the scan at the firmware's pace below; else the modelled 15 s sweep. */
void acq_snapshot(const char board[64],double elapsed,AcqSnapshot *out);
void acq_format_event(const AcqEvent *event,char *out,size_t size);

/* ---- the scan at the firmware's pace (knob scan.board_ms_per_s, board milliseconds a scene second;
 * original 0: the modelled 15 s sweep). The main CRT's SCAN scene, the SYSTEM scene's ribbons and the
 * second display's scan view all ask these, with the same knob, so both CRTs show the same sweep.
 * Each chain's read at a board time: which of its 16 reads (board * 4 + antenna, the firmware's order),
 * its square and the step of the read. read -1: the chain pauses between sweeps. */
enum { ACQ_STEP_OFF,ACQ_STEP_SELECT,ACQ_STEP_SETTLE,ACQ_STEP_GUARD,ACQ_STEP_WUPA,ACQ_STEPS };
typedef struct { int chain,read,square,step,sweep; bool tag; float step_fraction; double read_ms,board_ms; } AcqRead;
float acq_board_ms_per_s(void);                          /* 0: not paced */
double acq_board_ms(double elapsed,float ms_per_s);      /* the board time 'elapsed' scan seconds in (held after 15 s); -1 before */
float acq_step_ms(bool tag,int step);                    /* one step of a read of a square with or without a tag */
double acq_read_ms(bool tag);                            /* the whole read */
double acq_sweep_ms(const char board[64],int chain);     /* a chain's 16 reads and the pause after them */
void acq_chain_read(const char board[64],int chain,double board_ms,AcqRead *out);
double acq_first_read_end_ms(const char board[64],int square);   /* when a square's first read ends */
/* Actual ST25R100 FIFO access headers. This does not pretend the required
 * framing/timer/IRQ register setup is contained in this one SPI transaction. */
size_t acq_spi_fifo_tx(const AcqEvent *event,uint8_t *out,size_t capacity);
size_t acq_spi_fifo_rx(const AcqEvent *event,uint8_t *mosi,uint8_t *miso,size_t capacity);
/* TAB-separated schema is documented alongside the example recording.
 * Strict validation; unsuccessful loads leave the previous source intact.
 * LAB_ACQUISITION_REPLAY can set this path for both local display processes. */
bool acq_load_replay(const char *path,char *error,size_t error_size);
void acq_clear_replay(void);
bool acq_write_fixture(const char *path,const char board[64]);
#endif
