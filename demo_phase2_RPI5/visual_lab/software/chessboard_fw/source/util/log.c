/**
 * @file log.c
 */
#include "log.h"

#include <stdarg.h>
#include <stdio.h>

#include "cyhal.h"
#include <FreeRTOS.h>
#include <semphr.h>
#include <task.h>

#include "app_config.h"
#include "board_pins.h"

#define LOG_LINE_MAX    320u

static cyhal_uart_t      log_uart;
static bool              log_ready;
static SemaphoreHandle_t log_lock;
static StaticSemaphore_t log_lock_buf;
static char              log_buf[LOG_LINE_MAX];

cy_rslt_t log_init(void)
{
    const cyhal_uart_cfg_t cfg =
    {
        .data_bits      = 8,
        .stop_bits      = 1,
        .parity         = CYHAL_UART_PARITY_NONE,
        .rx_buffer      = NULL,     /* The SCB RX FIFO is plenty for typed commands */
        .rx_buffer_size = 0,
    };
    cy_rslt_t rslt;

    log_lock = xSemaphoreCreateMutexStatic(&log_lock_buf);
    rslt = cyhal_uart_init(&log_uart, BOARD_DBG_UART_TX, BOARD_DBG_UART_RX, NC, NC, NULL, &cfg);
    if (rslt == CY_RSLT_SUCCESS)
    {
        rslt = cyhal_uart_set_baud(&log_uart, DBG_UART_BAUD, NULL);
    }
    log_ready = (rslt == CY_RSLT_SUCCESS);
    return rslt;
}

void log_printf(const char *fmt, ...)
{
    va_list args;
    int     n;
    size_t  len;
    bool    locked = (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING);

    if (!log_ready)
    {
        return;
    }
    if (locked)
    {
        (void)xSemaphoreTake(log_lock, portMAX_DELAY);
    }
    va_start(args, fmt);
    n = vsnprintf(log_buf, sizeof(log_buf), fmt, args);
    va_end(args);
    if (n > 0)
    {
        size_t total = ((size_t)n < sizeof(log_buf)) ? (size_t)n : (sizeof(log_buf) - 1u);
        size_t off = 0;

        /* cyhal_uart_write() only queues what fits in the TX FIFO and returns
         * the count it took, so keep feeding it until the whole line is out */
        while (off < total)
        {
            len = total - off;
            if (cyhal_uart_write(&log_uart, &log_buf[off], &len) != CY_RSLT_SUCCESS)
            {
                break;
            }
            off += len;
            if (off < total)
            {
                if (locked)
                {
                    vTaskDelay(1);      /* ~11 characters drain per ms at 115200 */
                }
                else
                {
                    Cy_SysLib_DelayUs(500);
                }
            }
        }
    }
    if (locked)
    {
        (void)xSemaphoreGive(log_lock);
    }
}

bool log_getc(uint8_t *c)
{
    if (!log_ready || (cyhal_uart_readable(&log_uart) == 0u))
    {
        return false;
    }
    return cyhal_uart_getc(&log_uart, c, 1) == CY_RSLT_SUCCESS;
}
