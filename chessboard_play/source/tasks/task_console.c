/**
 * @file task_console.c
 * @brief Bring-up console: tune the interlock periods, pick antennas, set the
 *        RF drive, pause, re-init, diagnostics. Ported from the
 *        Chessboard-RFID-Test-Board console; everything is forwarded to
 *        task_bringup, which owns the board.
 */
#include "task_console.h"

#include <ctype.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <FreeRTOS.h>
#include <task.h>

#include "app_config.h"
#include "board_map.h"
#include "log.h"
#include "rfid_board.h"
#include "st25r100.h"
#include "task_bringup.h"

#define CONSOLE_LINE_MAX    32u

static void print_help(void)
{
    log_printf("\r\nCommands:\r\n"
               "  s          status and statistics\r\n"
               "  a <1-4|*>  scan only antenna A1..A4 (silkscreen), or all; 'a1' works too\r\n"
               "  p          pause / resume scanning (field off while paused)\r\n"
               "  d [%u-15]   show / set TX driver resistance (higher = less RF power); re-inits\r\n"
               "  x          reader diagnostics (regulator, current limit, oscillator)\r\n"
               "  f <ms>     hold the field on the first selected antenna (up to 5000 ms)\r\n"
               "  r          reset and re-initialise the reader (clears a FAULT)\r\n"
               "  o <ms>     field-off time before S0/S1 change (interlock)\r\n"
               "  t <ms>     settle time after S0/S1 before field on (interlock)\r\n"
               "  g <ms>     guard time after field on before WUPA\r\n"
               "  v          verbose: print every read with its time\r\n"
               "  c          clear statistics\r\n"
               "  i          I2C scan of the board's expander addresses\r\n"
               "  l [0-8]    light only LED pin n (D80n), 8 = all; 'l' alone = normal\r\n"
               "  h          this help\r\n", (unsigned)TX_DRIVER_RES_MIN);
}

/* Parse "<number>" up to max; returns false if missing/invalid */
static bool parse_num(const char *args, uint32_t max, uint32_t *value)
{
    char         *end;
    unsigned long v;

    while (*args == ' ')
    {
        args++;
    }
    if (!isdigit((unsigned char)*args))
    {
        return false;
    }
    v = strtoul(args, &end, 10);
    while (*end == ' ')
    {
        end++;
    }
    if ((*end != '\0') || (v > max))
    {
        return false;
    }
    *value = (uint32_t)v;
    return true;
}

static void run_line(char *line)
{
    char        cmd;
    const char *args;
    uint32_t    n;

    while (*line == ' ')
    {
        line++;
    }
    if (*line == '\0')
    {
        return;
    }
    cmd = (char)tolower((unsigned char)line[0]);
    args = &line[1];

    switch (cmd)
    {
        case 's': (void)task_bringup_post(BRINGUP_CMD_STATUS, 0);          break;
        case 'p': (void)task_bringup_post(BRINGUP_CMD_PAUSE_TOGGLE, 0);    break;
        case 'r': (void)task_bringup_post(BRINGUP_CMD_REINIT, 0);          break;
        case 'v': (void)task_bringup_post(BRINGUP_CMD_VERBOSE_TOGGLE, 0);  break;
        case 'c': (void)task_bringup_post(BRINGUP_CMD_CLEAR_STATS, 0);     break;
        case 'x': (void)task_bringup_post(BRINGUP_CMD_DIAG, 0);            break;
        case 'i': (void)task_bringup_post(BRINGUP_CMD_I2C_SCAN, 0);        break;
        case 'h':
        case '?': print_help();                                             break;

        case 'o':
        case 't':
        case 'g':
            if (!parse_num(args, ANT_SWITCH_MAX_MS, &n))
            {
                log_printf("usage: %c <0..%u ms>\r\n", cmd, (unsigned)ANT_SWITCH_MAX_MS);
                break;
            }
            (void)task_bringup_post((cmd == 'o') ? BRINGUP_CMD_SET_FIELD_OFF :
                                    (cmd == 't') ? BRINGUP_CMD_SET_SETTLE : BRINGUP_CMD_SET_GUARD, n);
            break;

        case 'd':
            while (*args == ' ')
            {
                args++;
            }
            if (*args == '\0')
            {
                (void)task_bringup_post(BRINGUP_CMD_SHOW_DRIVER_RES, 0);
                break;
            }
            if (!parse_num(args, ST25R100_TX_DRIVER_RES_MAX, &n))
            {
                log_printf("usage: d <0..%u> (higher = less power)\r\n",
                           (unsigned)ST25R100_TX_DRIVER_RES_MAX);
                break;
            }
            (void)task_bringup_post(BRINGUP_CMD_SET_DRIVER_RES, n);
            break;

        case 'f':
            if (!parse_num(args, RFIDB_FIELD_HOLD_MAX_MS, &n))
            {
                log_printf("usage: f <0..%u ms> (field on the first antenna in 'a')\r\n",
                           (unsigned)RFIDB_FIELD_HOLD_MAX_MS);
                break;
            }
            (void)task_bringup_post(BRINGUP_CMD_FIELD_HOLD, n);
            break;

        case 'l':
            while (*args == ' ')
            {
                args++;
            }
            if ((args[0] == '\0') || (args[0] == '*'))
            {
                (void)task_bringup_post(BRINGUP_CMD_LED_TEST, 0xFFu);
            }
            else if (parse_num(args, 8u, &n))
            {
                (void)task_bringup_post(BRINGUP_CMD_LED_TEST, n);
            }
            else
            {
                log_printf("usage: l <0-7> one LED pin (P0..P7 = D800..D807), l 8 all, l = normal\r\n");
            }
            break;

        case 'a':
            while (*args == ' ')
            {
                args++;
            }
            if ((args[0] == '*') || (args[0] == '\0'))
            {
                (void)task_bringup_post(BRINGUP_CMD_ANTENNA_MASK, 0);   /* 0 = all */
            }
            else if (parse_num(args, ANTENNAS_PER_BOARD, &n) && (n >= 1u))
            {
                uint8_t a = board_map_antenna_from_label((uint8_t)n);

                (void)task_bringup_post(BRINGUP_CMD_ANTENNA_MASK, 1u << a);
            }
            else
            {
                log_printf("usage: a <1..%u|*>  (A1..A4 as on the silkscreen)\r\n",
                           (unsigned)ANTENNAS_PER_BOARD);
            }
            break;

        default:
            log_printf("? '%s' (h for help)\r\n", line);
            break;
    }
}

static void console_task_fn(void *arg)
{
    char    line[CONSOLE_LINE_MAX];
    size_t  len = 0;
    uint8_t c;

    (void)arg;
    print_help();

    for (;;)
    {
        /* Poll rather than block in cyhal_uart_getc(), which busy-waits */
        if (!log_getc(&c))
        {
            vTaskDelay(pdMS_TO_TICKS(CONSOLE_POLL_MS));
            continue;
        }

        if ((c == '\r') || (c == '\n'))
        {
            if (len > 0u)
            {
                log_printf("\r\n");
                line[len] = '\0';
                run_line(line);
                len = 0;
            }
        }
        else if ((c == '\b') || (c == 0x7Fu))
        {
            if (len > 0u)
            {
                len--;
                log_printf("\b \b");
            }
        }
        else if ((c >= 0x20u) && (c < 0x7Fu) && (len < (CONSOLE_LINE_MAX - 1u)))
        {
            line[len++] = (char)c;
            log_printf("%c", (char)c);
        }
    }
}

void task_console_start(void)
{
    (void)xTaskCreate(console_task_fn, "Console", CONSOLE_TASK_STACK_WORDS, NULL,
                      CONSOLE_TASK_PRIORITY, NULL);
}
