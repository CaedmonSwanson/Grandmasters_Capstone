/**
 * @file main.c
 * @brief
 * Chessboard Control Board firmware entry point (PSoC 62, CY8C624AAZI-S2D44).
 *
 * Task layout (see README section "Firmware architecture"):
 *   Host      (prio 5)  SPI-slave link to the host PSoC6 over J400
 *   Chain_A0..A3 (3)    one RFID scanner per Board Breakout connector
 *   Game      (prio 2)  debounce, move detection, host command execution
 *
 * Adding functionality: create a new task module under source/tasks, give it
 * a queue or event bits, and start it below. Drivers under source/drivers
 * have no task dependencies beyond FreeRTOS primitives.
 */
#include "cy_pdl.h"
#include "cyhal.h"
#include "cybsp.h"

#include <FreeRTOS.h>
#include <task.h>

#include "app_config.h"
#include "board_map.h"
#include "clock_eco.h"
#include "leds.h"
#include "task_chain.h"
#include "task_game.h"
#include "task_host.h"
#include "task_bringup.h"
#include "task_console.h"
#include "task_led_test.h"
#include "log.h"

int main(void)
{
    cy_rslt_t result;

#if defined(CY_DEVICE_SECURE)
    cyhal_wdt_t wdt_obj;

    /* Clear watchdog timer so that it doesn't trigger a reset */
    result = cyhal_wdt_init(&wdt_obj, cyhal_wdt_get_max_timeout_ms());
    CY_ASSERT(CY_RSLT_SUCCESS == result);
    cyhal_wdt_free(&wdt_obj);
#endif

    result = cybsp_init();
    if (result != CY_RSLT_SUCCESS)
    {
        CY_ASSERT(0);
    }

    /* Before any peripheral clock divider is set up: CLK_HF0 moves briefly */
    (void)clock_eco_start();

    __enable_irq();

#if APP_BRINGUP_CONSOLE
    /* One-board bring-up with the J101 console: no host link, no other chains */
    if (log_init() == CY_RSLT_SUCCESS)
    {
        static const char *const eco_str[] =
        {
            "disabled", "running (PLL on the 20 MHz crystal)", "rejected the ECO_* parameters",
            "did not start (on the internal oscillator)", "running, but the PLL would not lock on it",
        };

        log_printf("\r\n\x1b[2J\x1b[H"
                   "Chessboard Control Board (rev B) -- RFID test console (type h)\r\n"
                   "CPU %lu MHz; crystal %s\r\n",
                   (unsigned long)(SystemCoreClock / 1000000u),
                   eco_str[(clock_eco_status <= CLOCK_ECO_PLL_FAILED) ? clock_eco_status : 0]);
    }
    task_bringup_start();
    task_console_start();
#elif APP_LED_TEST
    /* LED test only: no host link */
    task_led_test_start();
#else
    board_map_init();
    leds_init();

    /* Order matters only for queues: game and host queues exist before the
     * chain tasks start posting readings. */
    task_game_start();
    task_host_start();
    task_chain_start();
#endif

    vTaskStartScheduler();

    /* Only reached if the scheduler could not start (out of heap) */
    CY_ASSERT(0);
    for (;;)
    {
    }
}

/******************************************************************************/
/* FreeRTOS hooks                                                             */
/******************************************************************************/
void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task;
    (void)name;
    CY_ASSERT(0);   /* Inspect 'name' in the debugger */
    for (;;)
    {
    }
}

void vApplicationMallocFailedHook(void)
{
    CY_ASSERT(0);
    for (;;)
    {
    }
}
