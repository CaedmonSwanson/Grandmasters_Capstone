/*
 * hw_psoc6.c - the PSoC 6 side of the control board firmware (CM4, bare metal,
 * PDL only): the microsecond clock, the GPIO interrupts, the SCB5 UART to the
 * KitProg3, the SCB6 I2C master, the software UART to the chessboard, the speaker.
 * ctl_logic.c and cb_link.c hold the behaviour.
 *
 * Pins (PROTOCOL.txt "HARDWARE"; the earlier demo's board_demo.c ran on them):
 *   S500.A P12.6, S500.B P12.7 (encoder), SW500 P10.6 (its push switch),
 *   SW400 P10.5, SW900 P10.2: active low, pulled up (with RC filters) on the board;
 *   UART SCB5: RX P5.0, TX P5.1, 115200 8N1; I2C SCB6: SCL P6.4, SDA P6.5, 100 kHz;
 *   the chessboard on J302 (its J400): a UART in software, 115200 8N1, TX P9.0
 *   (pin 1), RX P9.1 (pin 2), P9.2 and P9.3 (pins 3, 4) driven low as ground
 *   wires (until 2026-12-05 this was SPI). P9.6 is the speaker's DAC: the CTDAC,
 *   its samples written by a TCPWM0 counter 1 interrupt ("The speaker" below).
 */
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic warning "-Wextra"
#pragma GCC diagnostic warning "-Wshadow"
#endif

#include "cy_pdl.h"
#include "hw_psoc6.h"
#include "ctl_logic.h"

/* ---- pins -------------------------------------------------------------------- */
#define ENC_PORT      GPIO_PRT12
#define ENC_A_PIN     6u
#define ENC_B_PIN     7u
#define ENC_IRQ       ioss_interrupts_gpio_12_IRQn
#define BTN_PORT      GPIO_PRT10
#define BTN_DIAL_PIN  6u          /* SW500.State */
#define BTN_S400_PIN  5u          /* SW400.State */
#define BTN_S900_PIN  2u          /* SW900.State */
#define BTN_IRQ       ioss_interrupts_gpio_10_IRQn
#define BTN_PINS      ((1u << BTN_DIAL_PIN) | (1u << BTN_S400_PIN) | (1u << BTN_S900_PIN))
#define ENC_PINS      ((1u << ENC_A_PIN) | (1u << ENC_B_PIN))
#define GPIO_IRQ_PRIORITY 2u      /* both ports alike: neither interrupts the other */

#define UART_SCB      SCB5
#define UART_PORT     GPIO_PRT5
#define UART_RX_PIN   0u
#define UART_TX_PIN   1u
#define UART_BAUD     115200u
#define UART_OVERSAMPLE 12u

#define I2C_SCB       SCB6
#define I2C_PORT      GPIO_PRT6
#define I2C_SCL_PIN   4u
#define I2C_SDA_PIN   5u
#define I2C_RATE_HZ   100000u
#define I2C_SCB_CLOCK_HZ 2000000u /* 1.55-3.2 MHz for a 100 kHz master (PDL) */
#define I2C_TIMEOUT_MS 2u         /* per phase; a byte takes 90 us at 100 kHz */

#define LINK_PORT     GPIO_PRT9   /* J302 to the chessboard: a software UART (below) */

/* ---- clocks: one peripheral divider each, from the top of each range (this
 * firmware uses no HAL drivers, which would allocate from the bottom) ---------- */
#define TIMER_BLOCK   TCPWM0      /* TCPWM0 counters are 32 bits wide */
#define TIMER_CNT     0u
#define TIMER_DIV     CY_SYSCLK_DIV_16_BIT, 15u
#define UART_DIV      CY_SYSCLK_DIV_16_5_BIT, 3u
#define I2C_DIV       CY_SYSCLK_DIV_8_BIT, 7u

static cy_stc_scb_uart_context_t uart_ctx;
static cy_stc_scb_i2c_context_t i2c_ctx;

/* ======================================================================== */
/* The microsecond clock: TCPWM0 counter 0, 32 bits, CLK_PERI / 100 = 1 MHz  */
/* ======================================================================== */
static void timer_init(void)
{
    uint32_t peri = Cy_SysClk_ClkPeriGetFrequency();         /* 100 MHz in this BSP */
    uint32_t div = (peri + 500000u) / 1000000u;
    Cy_SysClk_PeriphAssignDivider(PCLK_TCPWM0_CLOCKS0, TIMER_DIV);
    Cy_SysClk_PeriphSetDivider(TIMER_DIV, div - 1u);
    Cy_SysClk_PeriphEnableDivider(TIMER_DIV);
    static const cy_stc_tcpwm_counter_config_t cfg = {
        .period = 0xFFFFFFFFu,
        .clockPrescaler = CY_TCPWM_COUNTER_PRESCALER_DIVBY_1,
        .runMode = CY_TCPWM_COUNTER_CONTINUOUS,
        .countDirection = CY_TCPWM_COUNTER_COUNT_UP,
        .compareOrCapture = CY_TCPWM_COUNTER_MODE_COMPARE,
        .compare0 = 0u,
        .compare1 = 0u,
        .enableCompareSwap = false,
        .interruptSources = CY_TCPWM_INT_NONE,
        .captureInputMode = CY_TCPWM_INPUT_LEVEL,
        .captureInput = CY_TCPWM_INPUT_0,
        .reloadInputMode = CY_TCPWM_INPUT_LEVEL,
        .reloadInput = CY_TCPWM_INPUT_0,
        .startInputMode = CY_TCPWM_INPUT_LEVEL,
        .startInput = CY_TCPWM_INPUT_0,
        .stopInputMode = CY_TCPWM_INPUT_LEVEL,
        .stopInput = CY_TCPWM_INPUT_0,
        .countInputMode = CY_TCPWM_INPUT_LEVEL,
        .countInput = CY_TCPWM_INPUT_1,
    };
    (void)Cy_TCPWM_Counter_Init(TIMER_BLOCK, TIMER_CNT, &cfg);
    Cy_TCPWM_Counter_Enable(TIMER_BLOCK, TIMER_CNT);
    Cy_TCPWM_TriggerStart(TIMER_BLOCK, 1u << TIMER_CNT);
}

uint32_t plat_now_us(void)
{
    return Cy_TCPWM_Counter_GetCounter(TIMER_BLOCK, TIMER_CNT);
}

/* ======================================================================== */
/* Inputs and their interrupts                                               */
/* ======================================================================== */
uint32_t plat_read_inputs(void)
{
    uint32_t enc = GPIO_PRT_IN(ENC_PORT), btn = GPIO_PRT_IN(BTN_PORT);
    return (((btn >> BTN_DIAL_PIN) & 1u) != 0u ? CTL_IN_DIAL : 0u) |
           (((btn >> BTN_S400_PIN) & 1u) != 0u ? CTL_IN_S400 : 0u) |
           (((btn >> BTN_S900_PIN) & 1u) != 0u ? CTL_IN_S900 : 0u) |
           (((enc >> ENC_A_PIN) & 1u) != 0u ? CTL_IN_A : 0u) |
           (((enc >> ENC_B_PIN) & 1u) != 0u ? CTL_IN_B : 0u);
}

/* Clear before reading the levels: an edge after the clear interrupts again, so
 * the last level is always seen. (The PDL reads INTR before and after a write.) */
static void encoder_isr(void)
{
    uint32_t t = plat_now_us();
    (void)GPIO_PRT_INTR(ENC_PORT);
    GPIO_PRT_INTR(ENC_PORT) = ENC_PINS;
    (void)GPIO_PRT_INTR(ENC_PORT);
    uint32_t in = GPIO_PRT_IN(ENC_PORT);
    ctl_isr_encoder(t, (((in >> ENC_A_PIN) & 1u) << 1) | ((in >> ENC_B_PIN) & 1u));
}

static void buttons_isr(void)
{
    uint32_t t = plat_now_us();
    uint32_t pending = GPIO_PRT_INTR_MASKED(BTN_PORT) & BTN_PINS;
    (void)GPIO_PRT_INTR(BTN_PORT);
    GPIO_PRT_INTR(BTN_PORT) = pending;
    (void)GPIO_PRT_INTR(BTN_PORT);
    ctl_isr_buttons(t, ((pending >> BTN_DIAL_PIN) & 1u) << CTL_BTN_DIAL |
                       ((pending >> BTN_S400_PIN) & 1u) << CTL_BTN_S400 |
                       ((pending >> BTN_S900_PIN) & 1u) << CTL_BTN_S900);
}

static void inputs_init(void)
{
    /* High impedance like the earlier demo: the board has the pull-ups. */
    static const struct { GPIO_PRT_Type *port; uint32_t pin; } pins[] = {
        { ENC_PORT, ENC_A_PIN }, { ENC_PORT, ENC_B_PIN },
        { BTN_PORT, BTN_DIAL_PIN }, { BTN_PORT, BTN_S400_PIN }, { BTN_PORT, BTN_S900_PIN },
    };
    for (uint32_t i = 0; i < sizeof pins / sizeof pins[0]; i++) {
        Cy_GPIO_Pin_FastInit(pins[i].port, pins[i].pin, CY_GPIO_DM_HIGHZ, 1u, HSIOM_SEL_GPIO);
        Cy_GPIO_SetInterruptMask(pins[i].port, pins[i].pin, 0u);
        Cy_GPIO_SetInterruptEdge(pins[i].port, pins[i].pin, CY_GPIO_INTR_BOTH);
    }
}

void hw_start_interrupts(void)
{
    static const cy_stc_sysint_t enc_irq = { .intrSrc = ENC_IRQ, .intrPriority = GPIO_IRQ_PRIORITY };
    static const cy_stc_sysint_t btn_irq = { .intrSrc = BTN_IRQ, .intrPriority = GPIO_IRQ_PRIORITY };
    (void)Cy_SysInt_Init(&enc_irq, encoder_isr);
    (void)Cy_SysInt_Init(&btn_irq, buttons_isr);
    (void)GPIO_PRT_INTR(ENC_PORT);
    GPIO_PRT_INTR(ENC_PORT) = ENC_PINS;
    (void)GPIO_PRT_INTR(BTN_PORT);
    GPIO_PRT_INTR(BTN_PORT) = BTN_PINS;
    (void)GPIO_PRT_INTR(BTN_PORT);
    Cy_GPIO_SetInterruptMask(ENC_PORT, ENC_A_PIN, 1u);
    Cy_GPIO_SetInterruptMask(ENC_PORT, ENC_B_PIN, 1u);
    Cy_GPIO_SetInterruptMask(BTN_PORT, BTN_DIAL_PIN, 1u);
    Cy_GPIO_SetInterruptMask(BTN_PORT, BTN_S400_PIN, 1u);
    Cy_GPIO_SetInterruptMask(BTN_PORT, BTN_S900_PIN, 1u);
    NVIC_ClearPendingIRQ(ENC_IRQ);
    NVIC_ClearPendingIRQ(BTN_IRQ);
    NVIC_EnableIRQ(ENC_IRQ);
    NVIC_EnableIRQ(BTN_IRQ);
}

uint32_t plat_irq_save(void)
{
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    return primask;
}

void plat_irq_restore(uint32_t state)
{
    __set_PRIMASK(state);
}

/* ======================================================================== */
/* UART (SCB5), polled: 128-byte FIFOs, about 11 ms of line time each way    */
/* ======================================================================== */
static void uart_init(void)
{
    Cy_GPIO_Pin_FastInit(UART_PORT, UART_RX_PIN, CY_GPIO_DM_HIGHZ, 1u, P5_0_SCB5_UART_RX);
    Cy_GPIO_Pin_FastInit(UART_PORT, UART_TX_PIN, CY_GPIO_DM_STRONG_IN_OFF, 1u, P5_1_SCB5_UART_TX);
    /* 16.5 fractional divider: CLK_PERI / (baud * oversample), in 1/32 steps.
     * 100 MHz / 1.3824 MHz = 72 + 11/32: 115191 baud (-0.01 %). */
    uint32_t peri = Cy_SysClk_ClkPeriGetFrequency();
    uint32_t clk = UART_BAUD * UART_OVERSAMPLE;
    uint32_t div32 = (uint32_t)(((uint64_t)peri * 32u + clk / 2u) / clk);
    Cy_SysClk_PeriphAssignDivider(PCLK_SCB5_CLOCK, UART_DIV);
    Cy_SysClk_PeriphSetFracDivider(UART_DIV, div32 / 32u - 1u, div32 % 32u);
    Cy_SysClk_PeriphEnableDivider(UART_DIV);
    static const cy_stc_scb_uart_config_t cfg = {
        .uartMode = CY_SCB_UART_STANDARD,
        .enableMutliProcessorMode = false,
        .smartCardRetryOnNack = false,
        .irdaInvertRx = false,
        .irdaEnableLowPowerReceiver = false,
        .oversample = UART_OVERSAMPLE,
        .enableMsbFirst = false,
        .dataWidth = 8u,
        .parity = CY_SCB_UART_PARITY_NONE,
        .stopBits = CY_SCB_UART_STOP_BITS_1,
        .enableInputFilter = true,           /* median filter on RX */
        .breakWidth = 11u,
        .dropOnFrameError = true,
        .dropOnParityError = true,
        .receiverAddress = 0u,
        .receiverAddressMask = 0u,
        .acceptAddrInFifo = false,
        .enableCts = false,
        .ctsPolarity = CY_SCB_UART_ACTIVE_LOW,
        .rtsRxFifoLevel = 0u,
        .rtsPolarity = CY_SCB_UART_ACTIVE_LOW,
        .rxFifoTriggerLevel = 0u,
        .rxFifoIntEnableMask = 0u,
        .txFifoTriggerLevel = 0u,
        .txFifoIntEnableMask = 0u,
    };
    (void)Cy_SCB_UART_Init(UART_SCB, &cfg, &uart_ctx);
    Cy_SCB_UART_Enable(UART_SCB);
}

uint32_t plat_uart_tx_room(void)
{
    return Cy_SCB_GetFifoSize(UART_SCB) - Cy_SCB_UART_GetNumInTxFifo(UART_SCB);
}

void plat_uart_tx_byte(uint8_t byte)
{
    (void)Cy_SCB_UART_Put(UART_SCB, byte);
}

int plat_uart_rx_byte(void)
{
    const uint32_t errors = CY_SCB_UART_RX_OVERFLOW | CY_SCB_UART_RX_ERR_FRAME |
                            CY_SCB_UART_RX_ERR_PARITY | CY_SCB_UART_RX_BREAK_DETECT;
    uint32_t status = Cy_SCB_UART_GetRxFifoStatus(UART_SCB) & errors;
    if (status != 0u) {
        Cy_SCB_UART_ClearRxFifoStatus(UART_SCB, status);
        return -2;
    }
    if (Cy_SCB_UART_GetNumInRxFifo(UART_SCB) == 0u) return -1;
    return (int)(Cy_SCB_UART_Get(UART_SCB) & 0xFFu);
}

/* ======================================================================== */
/* I2C (SCB6), master, the PDL's polled low-level calls                      */
/* ======================================================================== */
static void i2c_pins(en_hsiom_sel_t scl, en_hsiom_sel_t sda)
{
    Cy_GPIO_Pin_FastInit(I2C_PORT, I2C_SCL_PIN, CY_GPIO_DM_OD_DRIVESLOW, 1u, scl);
    Cy_GPIO_Pin_FastInit(I2C_PORT, I2C_SDA_PIN, CY_GPIO_DM_OD_DRIVESLOW, 1u, sda);
}

/* The earlier demo's i2c_bus_recover, completed: a device stopped mid-byte by a
 * reset holds SDA low until it is clocked to the end of its byte; then a START
 * and a STOP put every device back to idle. Returns CTL_BUS_*. */
static int i2c_bus_recover(uint32_t *clocks)
{
    i2c_pins(HSIOM_SEL_GPIO, HSIOM_SEL_GPIO);               /* both released (high) */
    Cy_SysLib_DelayUs(10u);
    *clocks = 0u;
    if (Cy_GPIO_Read(I2C_PORT, I2C_SCL_PIN) == 0u) return CTL_BUS_SCL_STUCK;
    bool sda_was_low = Cy_GPIO_Read(I2C_PORT, I2C_SDA_PIN) == 0u;
    while (Cy_GPIO_Read(I2C_PORT, I2C_SDA_PIN) == 0u && *clocks < 16u) {
        Cy_GPIO_Write(I2C_PORT, I2C_SCL_PIN, 0u);
        Cy_SysLib_DelayUs(5u);
        Cy_GPIO_Write(I2C_PORT, I2C_SCL_PIN, 1u);
        Cy_SysLib_DelayUs(5u);
        (*clocks)++;
    }
    if (Cy_GPIO_Read(I2C_PORT, I2C_SDA_PIN) == 0u) return CTL_BUS_SDA_STUCK;
    Cy_GPIO_Write(I2C_PORT, I2C_SDA_PIN, 0u);                /* START (SCL high) */
    Cy_SysLib_DelayUs(5u);
    Cy_GPIO_Write(I2C_PORT, I2C_SDA_PIN, 1u);                /* STOP */
    Cy_SysLib_DelayUs(5u);
    return sda_was_low ? CTL_BUS_FREED : CTL_BUS_OK;
}

static void i2c_block_init(void)
{
    uint32_t peri = Cy_SysClk_ClkPeriGetFrequency();
    uint32_t div = (peri + I2C_SCB_CLOCK_HZ / 2u) / I2C_SCB_CLOCK_HZ;   /* 50: 2 MHz */
    Cy_SysClk_PeriphAssignDivider(PCLK_SCB6_CLOCK, I2C_DIV);
    Cy_SysClk_PeriphSetDivider(I2C_DIV, div - 1u);
    Cy_SysClk_PeriphEnableDivider(I2C_DIV);
    static const cy_stc_scb_i2c_config_t cfg = {
        .i2cMode = CY_SCB_I2C_MASTER,
        .useRxFifo = false,
        .useTxFifo = true,
        .slaveAddress = 0u,
        .slaveAddressMask = 0u,
        .acceptAddrInFifo = false,
        .ackGeneralAddr = false,
        .enableWakeFromSleep = false,
        .enableDigitalFilter = false,
        .lowPhaseDutyCycle = 8u,
        .highPhaseDutyCycle = 8u,
    };
    (void)Cy_SCB_I2C_Init(I2C_SCB, &cfg, &i2c_ctx);
    (void)Cy_SCB_I2C_SetDataRate(I2C_SCB, I2C_RATE_HZ, peri / div);
    i2c_pins(P6_4_SCB6_I2C_SCL, P6_5_SCB6_I2C_SDA);
    Cy_SCB_I2C_Enable(I2C_SCB);
}

/* After a timeout, a lost arbitration or a bus error (the PDL has reset the
 * block): free the bus by hand and hand it back to the block. */
static void i2c_bus_reset(void)
{
    uint32_t clocks;
    Cy_SCB_I2C_Disable(I2C_SCB, &i2c_ctx);
    (void)i2c_bus_recover(&clocks);
    i2c_pins(P6_4_SCB6_I2C_SCL, P6_5_SCB6_I2C_SDA);
    Cy_SCB_I2C_Enable(I2C_SCB);
}

plat_i2c_result_t plat_i2c_write(uint8_t addr, const uint8_t *bytes, uint32_t n, uint32_t *t_start, uint32_t *dur_us)
{
    uint32_t t0 = plat_now_us();
    cy_en_scb_i2c_status_t s = Cy_SCB_I2C_MasterSendStart(I2C_SCB, addr, CY_SCB_I2C_WRITE_XFER, I2C_TIMEOUT_MS, &i2c_ctx);
    for (uint32_t i = 0; s == CY_SCB_I2C_SUCCESS && i < n; i++)
        s = Cy_SCB_I2C_MasterWriteByte(I2C_SCB, bytes[i], I2C_TIMEOUT_MS, &i2c_ctx);
    if (s == CY_SCB_I2C_SUCCESS || s == CY_SCB_I2C_MASTER_MANUAL_ADDR_NAK || s == CY_SCB_I2C_MASTER_MANUAL_NAK) {
        /* STOP after a NAK too (the PDL requires it). A STOP that fails (timeout, lost
         * arbitration, bus error: the PDL has reset the block) makes it a bus error. */
        cy_en_scb_i2c_status_t stop = Cy_SCB_I2C_MasterSendStop(I2C_SCB, I2C_TIMEOUT_MS, &i2c_ctx);
        if (stop != CY_SCB_I2C_SUCCESS) s = stop;
    }
    *t_start = t0;
    *dur_us = plat_now_us() - t0;
    if (s == CY_SCB_I2C_SUCCESS) return PLAT_I2C_ACK;
    if (s == CY_SCB_I2C_MASTER_MANUAL_ADDR_NAK || s == CY_SCB_I2C_MASTER_MANUAL_NAK) return PLAT_I2C_NAK;
    i2c_bus_reset();
    return PLAT_I2C_BUS_ERROR;
}

/* ======================================================================== */
/* The chessboard link: a UART in software on J302                          */
/* ======================================================================== */
/* Until 2026-12-05 the link was SPI, but on the built boards the SPI clock (J302
 * pin 3) coupled into chip select (pin 4), and J302 has no ground pin: nearly
 * every frame broke. It is now a UART at 115200 8N1, which has neither a clock nor
 * a select: TX on P9.0 (pin 1, to the chessboard's RX), RX on P9.1 (pin 2, from its
 * TX), and pins 3 and 4 (P9.2, P9.3) driven low, so the cable carries two ground
 * wires. SCB2's own UART has these two pins the other way round, so the UART runs
 * in software, timed by the CPU's cycle counter; each received bit is read three
 * times around its middle and decided by majority, which ignores short spikes. */
#define LINK_BAUD          115200u
#define LINK_TX_PIN        0u           /* P9.0, J302 pin 1 */
#define LINK_RX_PIN        1u           /* P9.1, J302 pin 2 */
#define LINK_GND_A_PIN     2u           /* P9.2, J302 pin 3: a ground wire */
#define LINK_GND_B_PIN     3u           /* P9.3, J302 pin 4: a ground wire */
#define LINK_ANSWER_US     8000u        /* the chessboard starts its answer within this */
#define LINK_GAP_US        1000u        /* ...and sends it without gaps */

static uint32_t cycles_per_bit;
static void tone_sample(void);      /* the speaker (below): one sample now, also inside a byte here */

static void link_init(void)
{
    Cy_GPIO_Pin_FastInit(LINK_PORT, LINK_TX_PIN, CY_GPIO_DM_STRONG_IN_OFF, 1u, HSIOM_SEL_GPIO);     /* idle high */
    Cy_GPIO_Pin_FastInit(LINK_PORT, LINK_RX_PIN, CY_GPIO_DM_PULLUP, 1u, HSIOM_SEL_GPIO);            /* idle high */
    Cy_GPIO_Pin_FastInit(LINK_PORT, LINK_GND_A_PIN, CY_GPIO_DM_STRONG_IN_OFF, 0u, HSIOM_SEL_GPIO);
    Cy_GPIO_Pin_FastInit(LINK_PORT, LINK_GND_B_PIN, CY_GPIO_DM_STRONG_IN_OFF, 0u, HSIOM_SEL_GPIO);
    Cy_GPIO_SetSlewRate(LINK_PORT, LINK_TX_PIN, CY_GPIO_SLEW_SLOW);
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;                /* the cycle counter */
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    cycles_per_bit = SystemCoreClock / LINK_BAUD;
}

static void wait_cycles_until(uint32_t t)
{
    while ((int32_t)(DWT->CYCCNT - t) < 0) {
    }
}

static void link_send_byte(uint8_t byte)
{
    uint32_t bits = ((uint32_t)byte << 1) | 0x200u;               /* start 0, data LSB first, stop 1 */
    uint32_t saved = Cy_SysLib_EnterCriticalSection();
    uint32_t t = DWT->CYCCNT;
    for (int i = 0; i < 10; i++) {
        Cy_GPIO_Write(LINK_PORT, LINK_TX_PIN, bits & 1u);
        bits >>= 1;
        t += cycles_per_bit;
        tone_sample();                                            /* ~1 us of the bit's 8.7 */
        wait_cycles_until(t);
    }
    Cy_SysLib_ExitCriticalSection(saved);
}

/* A byte whose start bit begins within timeout_us; false if none does. */
static bool link_receive_byte(uint8_t *out, uint32_t timeout_us)
{
    uint32_t t0 = plat_now_us();
    while (Cy_GPIO_Read(LINK_PORT, LINK_RX_PIN) != 0u) {          /* idle high until a start bit */
        if (plat_now_us() - t0 >= timeout_us) return false;
    }
    uint32_t saved = Cy_SysLib_EnterCriticalSection();
    uint32_t edge = DWT->CYCCNT, value = 0u, eighth = cycles_per_bit / 8u;
    for (uint32_t bit = 0u; bit < 9u; bit++) {                   /* the start bit, then 8 data bits */
        uint32_t mid = edge + cycles_per_bit / 2u + bit * cycles_per_bit, votes = 0u;
        wait_cycles_until(mid - eighth);
        votes += Cy_GPIO_Read(LINK_PORT, LINK_RX_PIN);
        wait_cycles_until(mid);
        votes += Cy_GPIO_Read(LINK_PORT, LINK_RX_PIN);
        wait_cycles_until(mid + eighth);
        votes += Cy_GPIO_Read(LINK_PORT, LINK_RX_PIN);
        tone_sample();                                            /* ~1 us of the 6.5 before the next vote */
        if (bit == 0u && votes >= 2u) {                           /* a spike, not a start bit */
            Cy_SysLib_ExitCriticalSection(saved);
            *out = 0xFFu;
            return true;
        }
        if (bit > 0u && votes >= 2u) value |= 1u << (bit - 1u);
    }
    wait_cycles_until(edge + cycles_per_bit / 2u + 9u * cycles_per_bit);   /* into the stop bit */
    Cy_SysLib_ExitCriticalSection(saved);
    *out = (uint8_t)value;
    return true;
}

void plat_cb_exchange(const uint8_t *tx, uint8_t *rx, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) link_send_byte(tx[i]);
    uint32_t got = 0;
    while (got < n && link_receive_byte(&rx[got], got == 0u ? LINK_ANSWER_US : LINK_GAP_US)) got++;
    while (got < n) rx[got++] = 0u;                               /* nothing (more) came */
}

/* ======================================================================== */
/* The speaker: the CTDAC on P9.6, a sample interrupt from TCPWM0 counter 1  */
/* ======================================================================== */
/* As the teammate's audio firmware drives it (software/agminer-demo2-audio/
 * audio-amplifier, source/app_hw/task_dac.c, through the HAL's cyhal_dac_init on
 * P9_6; here the same set-up in PDL calls): CTDAC0 with the VDDA reference, the
 * unbuffered output on P9.6 (switch CO6), unsigned codes written directly. P9.6 is
 * AC coupled through C600 into IN_P of the TAS5441 amplifier U600 (C504 and U500
 * in the teammate's comments; sensor.pcbviz names them C600, U600), so silence is
 * mid-scale (2048 of 4096). The amplifier stops producing output when the DAC
 * swings much more than 25 % of its range: vol 100 is +-512 codes (their 100 %),
 * the default 75 is +-384 (their default).
 * TCPWM0 counter 1, on the microsecond clock's 1 MHz divider, interrupts every
 * 31 us (32.3 kHz) while a tone plays and writes one sample from a 256-entry sine
 * table. The phase advances by the time since the last sample on the microsecond
 * clock, not by a fixed step, so a late sample still has the right phase and the
 * pitch holds. The chessboard link's software UART masks interrupts for 87 us a
 * byte, most of every 20 ms: it takes a sample itself once a bit (tone_sample),
 * in the slack before its next bit edge or vote. A tone ends at its first zero
 * crossing after its length, then the interrupt is masked again. */
#define DAC_BLOCK        CTDAC0
#define DAC_PORT         GPIO_PRT9
#define DAC_PIN          6u
#define DAC_MID          2048
#define DAC_PEAK_AT_100  512u
#define TONE_CNT         1u
#define TONE_PERIOD_US   31u
#define TONE_IRQ         tcpwm_0_interrupts_1_IRQn
#define TONE_IRQ_PRIORITY 1u      /* above the GPIO interrupts (2): the samples keep time */

static const int16_t sine_q15[256] = {
         0,    804,   1608,   2410,   3212,   4011,   4808,   5602,   6393,   7179,   7962,   8739,
      9512,  10278,  11039,  11793,  12539,  13279,  14010,  14732,  15446,  16151,  16846,  17530,
     18204,  18868,  19519,  20159,  20787,  21403,  22005,  22594,  23170,  23731,  24279,  24811,
     25329,  25832,  26319,  26790,  27245,  27683,  28105,  28510,  28898,  29268,  29621,  29956,
     30273,  30571,  30852,  31113,  31356,  31580,  31785,  31971,  32137,  32285,  32412,  32521,
     32609,  32678,  32728,  32757,  32767,  32757,  32728,  32678,  32609,  32521,  32412,  32285,
     32137,  31971,  31785,  31580,  31356,  31113,  30852,  30571,  30273,  29956,  29621,  29268,
     28898,  28510,  28105,  27683,  27245,  26790,  26319,  25832,  25329,  24811,  24279,  23731,
     23170,  22594,  22005,  21403,  20787,  20159,  19519,  18868,  18204,  17530,  16846,  16151,
     15446,  14732,  14010,  13279,  12539,  11793,  11039,  10278,   9512,   8739,   7962,   7179,
      6393,   5602,   4808,   4011,   3212,   2410,   1608,    804,      0,   -804,  -1608,  -2410,
     -3212,  -4011,  -4808,  -5602,  -6393,  -7179,  -7962,  -8739,  -9512, -10278, -11039, -11793,
    -12539, -13279, -14010, -14732, -15446, -16151, -16846, -17530, -18204, -18868, -19519, -20159,
    -20787, -21403, -22005, -22594, -23170, -23731, -24279, -24811, -25329, -25832, -26319, -26790,
    -27245, -27683, -28105, -28510, -28898, -29268, -29621, -29956, -30273, -30571, -30852, -31113,
    -31356, -31580, -31785, -31971, -32137, -32285, -32412, -32521, -32609, -32678, -32728, -32757,
    -32767, -32757, -32728, -32678, -32609, -32521, -32412, -32285, -32137, -31971, -31785, -31580,
    -31356, -31113, -30852, -30571, -30273, -29956, -29621, -29268, -28898, -28510, -28105, -27683,
    -27245, -26790, -26319, -25832, -25329, -24811, -24279, -23731, -23170, -22594, -22005, -21403,
    -20787, -20159, -19519, -18868, -18204, -17530, -16846, -16151, -15446, -14732, -14010, -13279,
    -12539, -11793, -11039, -10278,  -9512,  -8739,  -7962,  -7179,  -6393,  -5602,  -4808,  -4011,
     -3212,  -2410,  -1608,   -804,
};

/* Written by plat_tone with interrupts masked, read and ended by the interrupt. */
static volatile struct {
    bool on;
    uint32_t phase;              /* 2^32 is one period; the top 8 bits index sine_q15 */
    uint32_t step_per_us;        /* hz * 2^32 / 1e6 */
    uint32_t last_us;            /* the microsecond clock at the last sample */
    uint32_t start_us, length_us;
    int32_t peak;                /* codes */
} tone;

/* One sample at the time it is now: from the interrupt, and with interrupts masked inside each
 * byte of the chessboard link (once a bit), whose critical sections would otherwise hold the
 * interrupt back for 87 us. Nothing when no tone sounds. */
static void tone_sample(void)
{
    if (!tone.on) return;
    uint32_t now = plat_now_us(), before = tone.phase;
    uint32_t phase = before + (now - tone.last_us) * tone.step_per_us;   /* modulo one period */
    tone.phase = phase;
    tone.last_us = now;
    if (now - tone.start_us >= tone.length_us && ((phase ^ before) & 0x80000000u) != 0u) {
        tone.on = false;                                  /* over, and the wave crossed zero */
        Cy_TCPWM_SetInterruptMask(TIMER_BLOCK, TONE_CNT, CY_TCPWM_INT_NONE);
        Cy_CTDAC_SetValue(DAC_BLOCK, DAC_MID);
        return;
    }
    Cy_CTDAC_SetValue(DAC_BLOCK, DAC_MID + (sine_q15[phase >> 24] * tone.peak) / 32768);
}

static void tone_isr(void)
{
    Cy_TCPWM_ClearInterrupt(TIMER_BLOCK, TONE_CNT, CY_TCPWM_INT_ON_TC);
    tone_sample();
}

static void tone_init(void)
{
    /* The analog reference the CTDAC runs on, started as the HAL starts it. */
    (void)Cy_SysAnalog_Init(&Cy_SysAnalog_Fast_Local);
    Cy_SysAnalog_Enable();
    static const cy_stc_ctdac_config_t dac = {
        .refSource = CY_CTDAC_REFSOURCE_VDDA,
        .formatMode = CY_CTDAC_FORMAT_UNSIGNED,
        .updateMode = CY_CTDAC_UPDATE_DIRECT_WRITE,
        .deglitchMode = CY_CTDAC_DEGLITCHMODE_UNBUFFERED,
        .outputMode = CY_CTDAC_OUTPUT_VALUE,
        .outputBuffer = CY_CTDAC_OUTPUT_UNBUFFERED,
        .deepSleep = CY_CTDAC_DEEPSLEEP_ENABLE,
        .deglitchCycles = 0u,
        .value = DAC_MID,                                 /* silence from the start */
        .nextValue = DAC_MID,
        .enableInterrupt = false,
        .configClock = false,
        .dividerType = CY_SYSCLK_DIV_8_BIT,
        .dividerNum = 0u,
        .dividerIntValue = 0u,
        .dividerFracValue = 0u,
    };
    Cy_GPIO_Pin_FastInit(DAC_PORT, DAC_PIN, CY_GPIO_DM_ANALOG, 0u, HSIOM_SEL_GPIO);
    (void)Cy_CTDAC_Init(DAC_BLOCK, &dac);
    Cy_CTDAC_Enable(DAC_BLOCK);
    Cy_CTDAC_SetValue(DAC_BLOCK, DAC_MID);

    Cy_SysClk_PeriphAssignDivider(PCLK_TCPWM0_CLOCKS1, TIMER_DIV);    /* the microsecond clock's 1 MHz */
    static const cy_stc_tcpwm_counter_config_t cnt = {
        .period = TONE_PERIOD_US - 1u,
        .clockPrescaler = CY_TCPWM_COUNTER_PRESCALER_DIVBY_1,
        .runMode = CY_TCPWM_COUNTER_CONTINUOUS,
        .countDirection = CY_TCPWM_COUNTER_COUNT_UP,
        .compareOrCapture = CY_TCPWM_COUNTER_MODE_COMPARE,
        .compare0 = 0u,
        .compare1 = 0u,
        .enableCompareSwap = false,
        .interruptSources = CY_TCPWM_INT_NONE,           /* unmasked only while a tone plays */
        .captureInputMode = CY_TCPWM_INPUT_LEVEL,
        .captureInput = CY_TCPWM_INPUT_0,
        .reloadInputMode = CY_TCPWM_INPUT_LEVEL,
        .reloadInput = CY_TCPWM_INPUT_0,
        .startInputMode = CY_TCPWM_INPUT_LEVEL,
        .startInput = CY_TCPWM_INPUT_0,
        .stopInputMode = CY_TCPWM_INPUT_LEVEL,
        .stopInput = CY_TCPWM_INPUT_0,
        .countInputMode = CY_TCPWM_INPUT_LEVEL,
        .countInput = CY_TCPWM_INPUT_1,
    };
    (void)Cy_TCPWM_Counter_Init(TIMER_BLOCK, TONE_CNT, &cnt);
    Cy_TCPWM_Counter_Enable(TIMER_BLOCK, TONE_CNT);
    Cy_TCPWM_TriggerStart(TIMER_BLOCK, 1u << TONE_CNT);
    static const cy_stc_sysint_t irq = { .intrSrc = TONE_IRQ, .intrPriority = TONE_IRQ_PRIORITY };
    (void)Cy_SysInt_Init(&irq, tone_isr);
    NVIC_ClearPendingIRQ(TONE_IRQ);
    NVIC_EnableIRQ(TONE_IRQ);
}

void plat_tone(uint32_t hz, uint32_t ms, uint32_t vol)
{
    /* hz * 2^32 / 1e6 outside the critical section (a 64-bit division) */
    uint32_t step = hz != 0u ? (uint32_t)((((uint64_t)hz << 32) + 500000u) / 1000000u) : 0u;
    uint32_t saved = Cy_SysLib_EnterCriticalSection();
    if (hz == 0u || ms == 0u || vol == 0u) {
        tone.on = false;
        Cy_TCPWM_SetInterruptMask(TIMER_BLOCK, TONE_CNT, CY_TCPWM_INT_NONE);
        Cy_CTDAC_SetValue(DAC_BLOCK, DAC_MID);
    } else {
        uint32_t now = plat_now_us();
        if (!tone.on) {                                   /* a new tone starts at a zero crossing */
            tone.phase = 0u;
            tone.last_us = now;
        }
        tone.step_per_us = step;
        tone.peak = (int32_t)(vol * DAC_PEAK_AT_100 / 100u);
        tone.start_us = now;
        tone.length_us = ms * 1000u;
        tone.on = true;
        Cy_TCPWM_SetInterruptMask(TIMER_BLOCK, TONE_CNT, CY_TCPWM_INT_ON_TC);
    }
    Cy_SysLib_ExitCriticalSection(saved);
}

/* ======================================================================== */
/* Start-up and faults                                                        */
/* ======================================================================== */
void hw_init(uint32_t *bus_clocks, int *bus_state)
{
    timer_init();
    uart_init();
    inputs_init();
    *bus_state = i2c_bus_recover(bus_clocks);
    i2c_block_init();
    link_init();
    tone_init();
}

/* A fault restarts the board (it then says so) instead of stopping it. The
 * PDL's fault handler has stored the faulting frame in cy_faultFrame (no-init
 * RAM, kept across the reset). */
#define FAULT_MAGIC 0x46A17C0Du
static CY_NOINIT uint32_t fault_marker[2];

void Cy_SysLib_ProcessingFault(void)
{
    fault_marker[0] = FAULT_MAGIC;
    fault_marker[1] = ~FAULT_MAGIC;
    NVIC_SystemReset();
}

bool hw_take_fault(uint32_t *pc)
{
    if (fault_marker[0] != FAULT_MAGIC || fault_marker[1] != ~FAULT_MAGIC) return false;
    fault_marker[0] = fault_marker[1] = 0u;
    *pc = cy_faultFrame.pc;
    return true;
}
