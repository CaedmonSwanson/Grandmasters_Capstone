/**
 * @file host_link.c
 * @brief
 * The link to the host on J400 as a UART (see host_link.h).
 *
 * Received bytes collect in the HAL's software buffer (filled by the SCB
 * interrupt). host_link_receive() moves them into a frame candidate that must
 * start with the host's start byte (PKT_SOF_HOST); once it holds a whole frame
 * whose CRC checks, it is a frame. A candidate that fails is shifted by one byte
 * and the search goes on, so the link finds its place again after noise.
 */
#include "host_link.h"

#include <string.h>

#include <FreeRTOS.h>
#include <task.h>

#include "board_pins.h"

static cyhal_uart_t uart;
static uint8_t      rx_ring[1024];          /* the HAL's receive buffer */
static uint8_t      cand[PKT_FRAME_LEN];    /* a frame being assembled */
static uint32_t     cand_len;

static volatile uint32_t frames_received;  /* valid host frames (SWD) */
static volatile uint32_t bytes_skipped;    /* bytes that did not start a valid frame (SWD) */

static void skip(uint32_t n)
{
    memmove(cand, cand + n, cand_len - n);
    cand_len -= n;
    bytes_skipped += n;
}

cy_rslt_t host_link_init(void)
{
    static const cyhal_uart_cfg_t cfg =
    {
        .data_bits = 8u, .stop_bits = 1u, .parity = CYHAL_UART_PARITY_NONE,
        .rx_buffer = rx_ring, .rx_buffer_size = sizeof(rx_ring),
    };
    cy_rslt_t rslt = cyhal_uart_init(&uart, HOST_UART_TX, HOST_UART_RX, NC, NC, NULL, &cfg);

    if (rslt == CY_RSLT_SUCCESS)
    {
        rslt = cyhal_uart_set_baud(&uart, HOST_UART_BAUD, NULL);
    }
    /* J400 pins 3 and 4 as ground wires for the cable (the host drives its ends low too) */
    (void)cyhal_gpio_init(HOST_GND_A, CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, false);
    (void)cyhal_gpio_init(HOST_GND_B, CYHAL_GPIO_DIR_OUTPUT, CYHAL_GPIO_DRIVE_STRONG, false);
    return rslt;
}

bool host_link_receive(pkt_frame_t *rx, uint32_t timeout_ms)
{
    TickType_t start = xTaskGetTickCount();

    for (;;)
    {
        size_t n = PKT_FRAME_LEN - cand_len;
        if ((n > 0u) && (cyhal_uart_readable(&uart) > 0u))
        {
            (void)cyhal_uart_read(&uart, cand + cand_len, &n);
            cand_len += (uint32_t)n;
        }

        /* A frame starts with the host's start byte */
        uint32_t lead = 0;
        while ((lead < cand_len) && (cand[lead] != PKT_SOF_HOST))
        {
            lead++;
        }
        if (lead > 0u)
        {
            skip(lead);
        }

        if (cand_len == PKT_FRAME_LEN)
        {
            memcpy(rx, cand, PKT_FRAME_LEN);
            if (pkt_valid(rx, PKT_SOF_HOST))
            {
                cand_len = 0;
                frames_received++;
                return true;
            }
            skip(1);                    /* not a frame: look from the next byte on */
            continue;
        }

        if ((xTaskGetTickCount() - start) >= pdMS_TO_TICKS(timeout_ms))
        {
            return false;
        }
        vTaskDelay(1);
    }
}

void host_link_send(const pkt_frame_t *tx)
{
    const uint8_t *p = (const uint8_t *)tx;
    size_t         left = PKT_FRAME_LEN;

    while (left > 0u)                   /* the TX FIFO takes a whole frame at once */
    {
        size_t n = left;
        (void)cyhal_uart_write(&uart, (void *)p, &n);
        p += n;
        left -= n;
        if (left > 0u)
        {
            vTaskDelay(1);
        }
    }
}

void host_link_stats(uint32_t *frames, uint32_t *skipped)
{
    *frames = frames_received;
    *skipped = bytes_skipped;
}
