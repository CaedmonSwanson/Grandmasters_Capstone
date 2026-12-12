/**
 * @file leds.c
 * @brief Square LED state and fan-out to chain tasks.
 */
#include "leds.h"

#include <FreeRTOS.h>
#include <task.h>

#include "app_config.h"
#include "board_map.h"
#include "task_chain.h"

static volatile uint8_t board_mask[NUM_CHAINS][BOARDS_PER_CHAIN];

void leds_init(void)
{
    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            board_mask[c][s] = 0;
        }
    }
}

void leds_set(uint64_t red, uint64_t green)
{
    uint8_t next[NUM_CHAINS][BOARDS_PER_CHAIN] = {{0}};
    uint8_t dirty_chains = 0;

    for (uint8_t sq = 0; sq < NUM_SQUARES; sq++)
    {
        square_loc_t loc = board_map_location(sq);

        if (red & (1ull << sq))
        {
            next[loc.chain][loc.slot] |= (uint8_t)(1u << board_map_led_bit(loc.antenna, false));
        }
        if (green & (1ull << sq))
        {
            next[loc.chain][loc.slot] |= (uint8_t)(1u << board_map_led_bit(loc.antenna, true));
        }
    }

    taskENTER_CRITICAL();
    for (uint8_t c = 0; c < NUM_CHAINS; c++)
    {
        for (uint8_t s = 0; s < BOARDS_PER_CHAIN; s++)
        {
            if (board_mask[c][s] != next[c][s])
            {
                board_mask[c][s] = next[c][s];
                dirty_chains |= (uint8_t)(1u << c);
            }
        }
    }
    taskEXIT_CRITICAL();

    if (dirty_chains != 0)
    {
        task_chain_signal(dirty_chains, CHAIN_EVT_LEDS);
    }
}

void leds_show_move(uint8_t from, uint8_t to)
{
    uint64_t red = (from < NUM_SQUARES) ? (1ull << from) : 0;
    uint64_t green = (to < NUM_SQUARES) ? (1ull << to) : 0;

    leds_set(red, green);
}

uint8_t leds_board_mask(uint8_t chain, uint8_t slot)
{
    return board_mask[chain][slot];
}
