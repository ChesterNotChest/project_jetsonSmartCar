#include "uart1_port.h"

#include <stddef.h>

#include "cmsis_os2.h"
#include "los_interrupt.h"
#include "at32f403a_407.h"
#include "at32f403a_407_crm.h"
#include "at32f403a_407_gpio.h"
#include "at32f403a_407_misc.h"
#include "at32f403a_407_usart.h"

#define UART1_TX_PIN GPIO_PINS_9
#define UART1_RX_PIN GPIO_PINS_10
#define UART1_CONSOLE_DEFAULT_BAUD 115200U
#define UART1_RX_RING_LEN 1024U
#define UART1_RX_MASK (UART1_PORT_RX_RING_BYTES - 1U)
#define UART1_TX_MASK (UART1_PORT_TX_RING_BYTES - 1U)
#define UART1_POLL_SPIN_LIMIT 50000U

typedef char route_car_rx_ring_power_of_two[
    ((UART1_PORT_RX_RING_BYTES & (UART1_PORT_RX_RING_BYTES - 1U)) == 0U) ? 1 : -1];
typedef char route_car_tx_ring_power_of_two[
    ((UART1_PORT_TX_RING_BYTES & (UART1_PORT_TX_RING_BYTES - 1U)) == 0U) ? 1 : -1];

static uint8_t s_rx_ring[UART1_RX_RING_LEN];
static volatile uint32_t s_rx_head;
static volatile uint32_t s_rx_tail;

static uint8_t s_tx_ring[UART1_PORT_TX_RING_BYTES];
static volatile uint32_t s_tx_head;
static volatile uint32_t s_tx_tail;
static volatile uint32_t s_tx_inflight;
static volatile uint32_t s_tx_writer_busy;

static volatile uart1_port_stats_t s_stats;
static volatile bool s_initialized;

static void uart1_tx_start_next_locked(void)
{
    uint32_t tail = s_tx_tail;
    uint8_t byte;

    if (tail == s_tx_head) {
        usart_interrupt_enable(USART1, USART_TDC_INT, AT_FALSE);
        return;
    }
    byte = s_tx_ring[tail & UART1_TX_MASK];
    /* Read STS before writing DT: this sequence clears TDC and writing DT
     * clears TDBE. Register access and ring cursor update only. */
    (void)usart_flag_get(USART1, USART_TDC_FLAG);
    usart_data_transmit(USART1, byte);
    s_tx_inflight = 1U;
    usart_interrupt_enable(USART1, USART_TDC_INT, AT_TRUE);
}

__attribute__((noinline)) void route_uart_board_init(uint32_t baudrate)
{
    gpio_init_type gpio;

    if (baudrate == 0U) {
        baudrate = UART1_CONSOLE_DEFAULT_BAUD;
    }
    s_initialized = false;
    crm_periph_clock_enable(CRM_USART1_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, AT_TRUE);
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, AT_TRUE);
    usart_enable(USART1, AT_FALSE);
    /* ISP/ROM may leave DMA, interrupt enables and receive errors behind. */
    usart_reset(USART1);
    usart_interrupt_enable(USART1, USART_TDC_INT, AT_FALSE);
    usart_interrupt_enable(USART1, USART_RDBF_INT, AT_FALSE);
    usart_interrupt_enable(USART1, USART_ERR_INT, AT_FALSE);

    /* Keep USART1 on its default PA9/PA10 mapping. */
    gpio_pin_remap_config(USART1_MUX, AT_FALSE);

    gpio_default_para_init(&gpio);
    gpio.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    gpio.gpio_mode = GPIO_MODE_MUX;
    gpio.gpio_pins = UART1_TX_PIN;
    gpio.gpio_pull = GPIO_PULL_NONE;
    gpio_init(GPIOA, &gpio);

    gpio.gpio_mode = GPIO_MODE_INPUT;
    gpio.gpio_pins = UART1_RX_PIN;
    gpio.gpio_pull = GPIO_PULL_UP;
    gpio_init(GPIOA, &gpio);

    usart_init(USART1, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);
    usart_parity_selection_config(USART1, USART_PARITY_NONE);
    usart_hardware_flow_control_set(USART1, USART_HARDWARE_FLOW_NONE);
    usart_transmitter_enable(USART1, AT_TRUE);
    usart_receiver_enable(USART1, AT_TRUE);
    (void)usart_flag_get(USART1, USART_RDBF_FLAG);
    (void)usart_data_receive(USART1);
    if (usart_flag_get(USART1, USART_TDC_FLAG) != RESET) {
        usart_flag_clear(USART1, USART_TDC_FLAG);
    }

    s_rx_head = 0U;
    s_rx_tail = 0U;
    s_tx_head = 0U;
    s_tx_tail = 0U;
    s_tx_inflight = 0U;
    s_tx_writer_busy = 0U;
    s_stats.rx_accepted = 0U;
    s_stats.rx_overflow = 0U;
    s_stats.rx_overrun = 0U;
    s_stats.rx_framing_error = 0U;
    s_stats.rx_noise_error = 0U;
    s_stats.rx_parity_error = 0U;
    s_stats.tx_accepted = 0U;
    s_stats.tx_dropped = 0U;
    s_stats.tx_completed = 0U;
    s_stats.tx_errors = 0U;
    s_initialized = true;
    usart_interrupt_enable(USART1, USART_RDBF_INT, AT_TRUE);
    usart_interrupt_enable(USART1, USART_ERR_INT, AT_TRUE);
    nvic_irq_enable(USART1_IRQn, UART1_PORT_IRQ_PRIORITY, 0U);
    usart_enable(USART1, AT_TRUE);
}

void uart1_port_init(uint32_t baudrate)
{
    route_uart_board_init(baudrate);
}

bool uart1_port_ensure_init(uint32_t baudrate)
{
    if (!s_initialized) {
        uart1_port_init(baudrate);
    }
    return s_initialized;
}

bool uart1_port_is_initialized(void)
{
    return s_initialized;
}

uint32_t uart1_write(const uint8_t *data, uint32_t len)
{
    uint32_t state;
    uint32_t head;
    uint32_t tail;
    uint32_t used;
    uint32_t free_bytes;
    uint32_t accept;
    uint32_t drop;
    uint32_t i;
    bool busy;

    if (!s_initialized || data == NULL || len == 0U) {
        return 0U;
    }

    state = LOS_IntLock();
    busy = (s_tx_writer_busy != 0U);
    if (!busy) {
        s_tx_writer_busy = 1U;
    } else {
        s_stats.tx_dropped += len;
    }
    LOS_IntRestore(state);
    if (busy) {
        return 0U;
    }

    head = s_tx_head;
    tail = s_tx_tail;
    used = head - tail;
    free_bytes = (used >= UART1_PORT_TX_RING_BYTES) ? 0U : (UART1_PORT_TX_RING_BYTES - used);
    accept = (len < free_bytes) ? len : free_bytes;

    /* Copy outside the interrupt-disabled section; slots are not visible
     * until s_tx_head is committed below. */
    for (i = 0U; i < accept; i++) {
        s_tx_ring[(head + i) & UART1_TX_MASK] = data[i];
    }
    drop = len - accept;

    state = LOS_IntLock();
    if (accept > 0U) {
        s_tx_head = head + accept;
        s_stats.tx_accepted += accept;
    }
    if (drop > 0U) {
        s_stats.tx_dropped += drop;
    }
    if (accept > 0U && s_tx_inflight == 0U && s_tx_tail != s_tx_head) {
        uart1_tx_start_next_locked();
    }
    s_tx_writer_busy = 0U;
    LOS_IntRestore(state);
    return accept;
}

bool uart1_read(uint8_t *byte)
{
    uint32_t head;
    uint32_t tail;

    if (byte == NULL) {
        return false;
    }
    head = s_rx_head;
    tail = s_rx_tail;
    if (head == tail) {
        return false;
    }
    *byte = s_rx_ring[tail & UART1_RX_MASK];
    s_rx_tail = tail + 1U;
    return true;
}

uint32_t uart1_rx_available(void)
{
    return s_rx_head - s_rx_tail;
}

void uart1_port_get_stats(uart1_port_stats_t *stats)
{
    uint32_t state;
    if (stats == NULL) {
        return;
    }
    state = LOS_IntLock();
    *stats = s_stats;
    LOS_IntRestore(state);
}

void uart1_rx_stats(uart1_port_stats_t *stats)
{
    uart1_port_get_stats(stats);
}

uint32_t uart1_tx_completed(void)
{
    return s_stats.tx_completed;
}

uint32_t uart1_tx_dropped(void)
{
    return s_stats.tx_dropped;
}

uint32_t uart1_rx_overflow(void)
{
    return s_stats.rx_overflow;
}

void uart1_port_console_putc(uint8_t ch)
{
    uint32_t spins;

    if (!s_initialized) {
        return;
    }
    if (osKernelGetState() == osKernelRunning) {
        (void)uart1_write(&ch, 1U);
        return;
    }

    /* Pre-scheduler startup log: bounded short poll, one byte at a time. */
    for (spins = 0U; spins < UART1_POLL_SPIN_LIMIT; spins++) {
        if (usart_flag_get(USART1, USART_TDBE_FLAG) != RESET) {
            break;
        }
    }
    if (spins >= UART1_POLL_SPIN_LIMIT) {
        s_stats.tx_errors++;
        return;
    }
    (void)usart_flag_get(USART1, USART_TDC_FLAG);
    usart_data_transmit(USART1, ch);
    for (spins = 0U; spins < UART1_POLL_SPIN_LIMIT; spins++) {
        if (usart_flag_get(USART1, USART_TDC_FLAG) != RESET) {
            s_stats.tx_completed++;
            return;
        }
    }
    s_stats.tx_errors++;
}

void uart1_port_console_write(const char *data, uint32_t len)
{
    uint32_t i;

    if (data == NULL) {
        return;
    }
    for (i = 0U; i < len; i++) {
        uart1_port_console_putc((uint8_t)data[i]);
    }
}

void route_uart_putchar(int ch)
{
    uart1_port_console_putc((uint8_t)ch);
}

static void uart1_irq_handle_rx(void)
{
    flag_status rdbf = usart_flag_get(USART1, USART_RDBF_FLAG);
    flag_status perr = usart_flag_get(USART1, USART_PERR_FLAG);
    flag_status ferr = usart_flag_get(USART1, USART_FERR_FLAG);
    flag_status nerr = usart_flag_get(USART1, USART_NERR_FLAG);
    flag_status roerr = usart_flag_get(USART1, USART_ROERR_FLAG);
    uint16_t data;
    uint32_t head;

    if (rdbf == RESET && perr == RESET && ferr == RESET &&
        nerr == RESET && roerr == RESET) {
        return;
    }

    /* Read STS above, then read DT to clear RDBF and all error flags. */
    data = usart_data_receive(USART1);
    if (perr != RESET) {
        s_stats.rx_parity_error++;
    }
    if (ferr != RESET) {
        s_stats.rx_framing_error++;
    }
    if (nerr != RESET) {
        s_stats.rx_noise_error++;
    }
    if (roerr != RESET) {
        s_stats.rx_overrun++;
    }
    if (rdbf == RESET || perr != RESET || ferr != RESET ||
        nerr != RESET || roerr != RESET) {
        return;
    }

    head = s_rx_head;
    if ((head - s_rx_tail) >= UART1_PORT_RX_RING_BYTES) {
        s_stats.rx_overflow++;
        return;
    }
    s_rx_ring[head & UART1_RX_MASK] = (uint8_t)(data & 0xFFU);
    s_rx_head = head + 1U;
    s_stats.rx_accepted++;
}

static void uart1_irq_handle_tx(void)
{
    if (usart_flag_get(USART1, USART_TDC_FLAG) == RESET) {
        return;
    }
    if (s_tx_inflight != 0U) {
        s_tx_inflight = 0U;
        s_stats.tx_completed++;
        s_tx_tail++;
    }
    if (s_tx_tail != s_tx_head) {
        uint8_t byte = s_tx_ring[s_tx_tail & UART1_TX_MASK];
        /* The STS read above followed by the DT write clears TDC. */
        usart_data_transmit(USART1, byte);
        s_tx_inflight = 1U;
    } else {
        usart_flag_clear(USART1, USART_TDC_FLAG);
        usart_interrupt_enable(USART1, USART_TDC_INT, AT_FALSE);
    }
}

__attribute__((used)) void USART1_IRQHandler(void)
{
    uart1_irq_handle_rx();
    uart1_irq_handle_tx();
}
