/**
 * @file board_map.c
 * @brief Square <-> reader/antenna/LED mapping tables.
 */
#include "board_map.h"

#include "app_config.h"

/* Lower-left square (file, rank) of the 2x2 block each board covers.
 *
 * Measured in the built chessboard (2026-12-05: the start position read as files
 * a, b, g, h full, and lifting a1/b1/a2/b2 and h8/h7/g8/g7 one at a time): the
 * chains run along the files (A0 = files a-b ... A3 = files g-h) and the boards
 * of a chain along the ranks (CS0 = ranks 1-2 ... CS3 = ranks 7-8). */
typedef struct
{
    uint8_t file;
    uint8_t rank;
} board_origin_t;

static const board_origin_t board_origin[NUM_CHAINS][BOARDS_PER_CHAIN] =
{
    /*        CS0      CS1      CS2      CS3     */
    /* A0 */ {{0, 0}, {0, 2}, {0, 4}, {0, 6}},
    /* A1 */ {{2, 0}, {2, 2}, {2, 4}, {2, 6}},
    /* A2 */ {{4, 0}, {4, 2}, {4, 4}, {4, 6}},
    /* A3 */ {{6, 0}, {6, 2}, {6, 4}, {6, 6}},
};

/*
 * Offset (file, rank) of each antenna inside its board's 2x2 block, as the boards
 * sit in the chessboard: A1 upper-left, A2 upper-right, A3 bottom-left, A4
 * bottom-right ("bottom" = lower rank, "left" = lower file, seen from White).
 * That is the bench measurement (A1 bottom-right ... A4 upper-left) turned 180
 * degrees: the boards are mounted the other way round.
 */
static const board_origin_t antenna_offset[ANTENNAS_PER_BOARD] =
{
    {1, 0},     /* Y0 = A4, bottom-right */
    {0, 0},     /* Y1 = A3, bottom-left  */
    {1, 1},     /* Y2 = A2, upper-right  */
    {0, 1},     /* Y3 = A1, upper-left   */
};

/*
 * LED expander pin of each antenna's [red, green] LED.
 *
 * Measured on the RFID board: odd silkscreen (D801/3/5/7) = red, even
 * (D800/2/4/6) = green, and D80n = expander Pn (checked pin by pin with the
 * console 'l' command). Per square: A1 = D801/D800, A2 = D803/D802,
 * A3 = D807/D806, A4 = D805/D804.
 *
 * Antenna index (demux output Yn) -> antenna channel, measured on the board
 * with tags: the channels run in reverse demux order, A1 = Y3, A2 = Y2,
 * A3 = Y1, A4 = Y0.
 */
static const uint8_t led_pin[ANTENNAS_PER_BOARD][2] =
{
    /* red green */
    {5, 4},     /* Y0 = A4: D805 red, D804 green */
    {7, 6},     /* Y1 = A3: D807 red, D806 green */
    {3, 2},     /* Y2 = A2: D803 red, D802 green */
    {1, 0},     /* Y3 = A1: D801 red, D800 green */
};

/* Silkscreen label of each demux output (see led_pin above) */
static const uint8_t antenna_label[ANTENNAS_PER_BOARD] = { 4u, 3u, 2u, 1u };

static square_loc_t square_loc[NUM_SQUARES];

void board_map_init(void)
{
    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            for (uint8_t a = 0; a < ANTENNAS_PER_BOARD; a++)
            {
                uint8_t sq = board_map_square(c, s, a);
                square_loc[sq].chain = c;
                square_loc[sq].slot = s;
                square_loc[sq].antenna = a;
            }
        }
    }
}

uint8_t board_map_square(uint8_t chain, uint8_t slot, uint8_t antenna)
{
    uint8_t file = (uint8_t)(board_origin[chain][slot].file + antenna_offset[antenna].file);
    uint8_t rank = (uint8_t)(board_origin[chain][slot].rank + antenna_offset[antenna].rank);

    return (uint8_t)(rank * 8u + file);
}

square_loc_t board_map_location(uint8_t square)
{
    return square_loc[square & 63u];
}

uint8_t board_map_led_bit(uint8_t antenna, bool green)
{
    return led_pin[antenna][green ? 1 : 0];
}

uint8_t board_map_antenna_label(uint8_t antenna)
{
    return (antenna < ANTENNAS_PER_BOARD) ? antenna_label[antenna] : 0u;
}

uint8_t board_map_antenna_from_label(uint8_t label)
{
    for (uint8_t a = 0; a < ANTENNAS_PER_BOARD; a++)
    {
        if (antenna_label[a] == label)
        {
            return a;
        }
    }
    return 0xFFu;
}
