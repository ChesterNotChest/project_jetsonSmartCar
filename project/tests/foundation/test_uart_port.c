#include <stdio.h>
#include <string.h>

#include "cmsis_os2.h"
#include "uart1_port.h"
#include "stubs.h"

#define CHECK(cond)                                                           \
    do {                                                                      \
        if (!(cond)) {                                                        \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            return 1;                                                         \
        }                                                                     \
    } while (0)

static void deliver_rx_clean(uint8_t byte)
{
    stub_uart_push_rx(byte);
    USART1_IRQHandler();
}

static void complete_one_tx(void)
{
    (void)stub_uart_finish_tx();
    USART1_IRQHandler();
}

static int test_init_config(void)
{
    stub_reset_all();
    /* Bootloader left errors and pending input before application startup. */
    stub_uart_set_error_flags(USART_PERR_FLAG | USART_FERR_FLAG | USART_ROERR_FLAG, 0xA5);
    uart1_port_init(115200U);

    CHECK(uart1_port_is_initialized());
    CHECK(stub_clock_enabled(CRM_USART1_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_GPIOA_PERIPH_CLOCK));
    CHECK(stub_clock_enabled(CRM_IOMUX_PERIPH_CLOCK));
    CHECK(stub_uart_remap_called());
    CHECK(!stub_uart_mux_enabled());

    CHECK(stub_gpio_is_configured(GPIOA, GPIO_PINS_9));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_9) == GPIO_MODE_MUX);
    CHECK(stub_gpio_out_type(GPIOA, GPIO_PINS_9) == GPIO_OUTPUT_PUSH_PULL);
    CHECK(stub_gpio_pull(GPIOA, GPIO_PINS_9) == GPIO_PULL_NONE);

    CHECK(stub_gpio_is_configured(GPIOA, GPIO_PINS_10));
    CHECK(stub_gpio_mode(GPIOA, GPIO_PINS_10) == GPIO_MODE_INPUT);
    CHECK(stub_gpio_pull(GPIOA, GPIO_PINS_10) == GPIO_PULL_UP);

    CHECK(stub_uart_baud() == 115200U);
    CHECK(stub_uart_data_bits() == USART_DATA_8BITS);
    CHECK(stub_uart_stop_bits() == USART_STOP_1_BIT);
    CHECK(stub_uart_parity() == USART_PARITY_NONE);
    CHECK(stub_uart_flow() == USART_HARDWARE_FLOW_NONE);
    CHECK(stub_uart_tx_enabled());
    CHECK(stub_uart_rx_enabled());
    CHECK(stub_uart_usart_enabled());
    CHECK(stub_uart_irq_enabled(USART_RDBF_INT));
    CHECK(stub_uart_irq_enabled(USART_ERR_INT));
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));
    CHECK(stub_uart_nvic_priority() == 2U);
    CHECK(stub_uart_nvic_subpriority() == 0U);
    CHECK(UART1_PORT_ENCODER_IRQ_PRIORITY < UART1_PORT_IRQ_PRIORITY);
    CHECK(uart1_rx_available() == 0U);
    USART1_IRQHandler();
    uart1_port_stats_t clean;
    uart1_port_get_stats(&clean);
    CHECK(clean.rx_accepted == 0U && clean.rx_overrun == 0U && clean.rx_framing_error == 0U);

    /* Repeated init resets rings/counters while preserving configuration. */
    deliver_rx_clean(0x33U);
    CHECK(uart1_rx_available() == 1U);
    uart1_port_init(115200U);
    CHECK(uart1_rx_available() == 0U);
    CHECK(stub_uart_irq_enabled(USART_RDBF_INT));
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));
    return 0;
}

static int test_rx_ring_full_and_recovery(void)
{
    uart1_port_stats_t stats;
    uint32_t i;
    uint8_t b;
    const uint32_t fill = UART1_PORT_RX_RING_BYTES;

    stub_reset_all();
    uart1_port_init(115200U);
    for (i = 0U; i < fill; i++) {
        deliver_rx_clean((uint8_t)(i & 0xFFU));
    }
    uart1_port_get_stats(&stats);
    CHECK(uart1_rx_available() == fill);
    CHECK(stats.rx_accepted == fill);
    CHECK(stats.rx_overflow == 0U);
    CHECK(stats.rx_overrun == 0U);

    for (i = 0U; i < 16U; i++) {
        deliver_rx_clean((uint8_t)(0xA0U + i));
    }
    uart1_rx_stats(&stats);
    CHECK(uart1_rx_available() == fill);
    CHECK(stats.rx_accepted == fill);
    CHECK(stats.rx_overflow == 16U);
    CHECK(uart1_rx_overflow() == 16U);

    for (i = 0U; i < 100U; i++) {
        CHECK(uart1_read(&b));
        CHECK(b == (uint8_t)(i & 0xFFU));
    }
    CHECK(uart1_rx_available() == fill - 100U);

    for (i = 0U; i < 100U; i++) {
        deliver_rx_clean((uint8_t)(0x80U + i));
    }
    CHECK(uart1_rx_available() == fill);
    for (i = 100U; i < fill; i++) {
        CHECK(uart1_read(&b));
        CHECK(b == (uint8_t)(i & 0xFFU));
    }
    for (i = 0U; i < 100U; i++) {
        CHECK(uart1_read(&b));
        CHECK(b == (uint8_t)(0x80U + i));
    }
    CHECK(!uart1_read(&b));
    CHECK(uart1_rx_available() == 0U);
    uart1_port_get_stats(&stats);
    CHECK(stats.rx_accepted == fill + 100U);
    CHECK(stats.rx_overflow == 16U);
    return 0;
}

static int test_rx_error_cleanup(void)
{
    uart1_port_stats_t stats;
    uint8_t b;

    stub_reset_all();
    uart1_port_init(115200U);

    stub_uart_set_error_flags(USART_PERR_FLAG | USART_FERR_FLAG |
                              USART_NERR_FLAG | USART_ROERR_FLAG, 0xAAU);
    USART1_IRQHandler();
    uart1_port_get_stats(&stats);
    CHECK(stats.rx_parity_error == 1U);
    CHECK(stats.rx_framing_error == 1U);
    CHECK(stats.rx_noise_error == 1U);
    CHECK(stats.rx_overrun == 1U);
    CHECK(stats.rx_overflow == 0U);
    CHECK(stats.rx_accepted == 0U);
    CHECK(uart1_rx_available() == 0U);
    CHECK(!uart1_read(&b));

    /* Error flags and RDBF were cleared by reading STS then DT. */
    uart1_port_get_stats(&stats);
    deliver_rx_clean(0x5AU);
    CHECK(uart1_read(&b));
    CHECK(b == 0x5AU);

    stub_uart_set_error_flags(USART_FERR_FLAG, 0xBBU);
    USART1_IRQHandler();
    uart1_port_get_stats(&stats);
    CHECK(stats.rx_framing_error == 2U);
    CHECK(stats.rx_accepted == 1U);
    deliver_rx_clean(0xC3U);
    CHECK(uart1_read(&b));
    CHECK(b == 0xC3U);
    return 0;
}

static int test_tx_bounded_completion(void)
{
    uint8_t payload[UART1_PORT_TX_RING_BYTES];
    const uint8_t extra[10] = {9, 8, 7, 6, 5, 4, 3, 2, 1, 0};
    const uint8_t small[3] = {'A', 'B', 'C'};
    uart1_port_stats_t stats;
    uint32_t i;
    uint32_t flags_before;
    uint32_t delays_before;
    uint32_t locks_before;

    stub_reset_all();
    uart1_port_init(115200U);
    for (i = 0U; i < UART1_PORT_TX_RING_BYTES; i++) {
        payload[i] = (uint8_t)(i * 7U + 3U);
    }
    stub_uart_reset_counters();
    stub_lock_reset_counters();
    flags_before = stub_uart_flag_gets();
    delays_before = stub_os_delay_calls();
    locks_before = stub_lock_sections();

    CHECK(uart1_write(payload, UART1_PORT_TX_RING_BYTES) == UART1_PORT_TX_RING_BYTES);
    CHECK(stub_uart_tx_count() == 1U);
    CHECK(stub_uart_tx_data()[0] == payload[0]);
    CHECK(uart1_tx_completed() == 0U);
    CHECK(stub_uart_irq_enabled(USART_TDC_INT));
    CHECK(stub_os_delay_calls() == delays_before);
    CHECK(stub_lock_depth() == 0U);
    CHECK(stub_lock_sections() > locks_before);
    CHECK(stub_lock_sections() - locks_before <= 2U);
    CHECK(stub_uart_flag_gets() - flags_before <= 2U);

    /* Ring is full: non-blocking failure increments dropped count. */
    flags_before = stub_uart_flag_gets();
    CHECK(uart1_write(extra, sizeof(extra)) == 0U);
    uart1_port_get_stats(&stats);
    CHECK(stats.tx_accepted == UART1_PORT_TX_RING_BYTES);
    CHECK(stats.tx_dropped == sizeof(extra));
    CHECK(uart1_tx_dropped() == sizeof(extra));
    CHECK(stub_uart_flag_gets() == flags_before);
    CHECK(stub_uart_tx_count() == 1U);
    CHECK(stub_lock_depth() == 0U);

    for (i = 0U; i < UART1_PORT_TX_RING_BYTES; i++) {
        complete_one_tx();
    }
    uart1_port_get_stats(&stats);
    CHECK(stats.tx_completed == UART1_PORT_TX_RING_BYTES);
    CHECK(uart1_tx_completed() == UART1_PORT_TX_RING_BYTES);
    CHECK(stub_uart_tx_count() == UART1_PORT_TX_RING_BYTES);
    for (i = 0U; i < UART1_PORT_TX_RING_BYTES; i++) {
        CHECK(stub_uart_tx_data()[i] == payload[i]);
    }
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));

    /* Capacity is available again after completions. */
    CHECK(uart1_write(small, sizeof(small)) == sizeof(small));
    CHECK(stub_uart_tx_count() == UART1_PORT_TX_RING_BYTES + 1U);
    for (i = 0U; i < sizeof(small); i++) {
        complete_one_tx();
    }
    CHECK(uart1_tx_completed() == UART1_PORT_TX_RING_BYTES + sizeof(small));
    CHECK(stub_uart_tx_count() == UART1_PORT_TX_RING_BYTES + sizeof(small));
    for (i = 0U; i < sizeof(small); i++) {
        CHECK(stub_uart_tx_data()[UART1_PORT_TX_RING_BYTES + i] == small[i]);
    }
    return 0;
}

static int test_tx_partial_accept(void)
{
    uint8_t chunk[500];
    uint8_t more[100];
    uart1_port_stats_t stats;
    uint32_t i;

    stub_reset_all();
    uart1_port_init(115200U);
    for (i = 0U; i < sizeof(chunk); i++) {
        chunk[i] = (uint8_t)i;
    }
    memset(more, 0x55, sizeof(more));
    CHECK(uart1_write(chunk, sizeof(chunk)) == sizeof(chunk));
    CHECK(uart1_write(more, sizeof(more)) == 12U);
    uart1_port_get_stats(&stats);
    CHECK(stats.tx_accepted == 512U);
    CHECK(stats.tx_dropped == 88U);
    CHECK(uart1_tx_dropped() == 88U);
    CHECK(stub_uart_tx_count() == 1U);
    return 0;
}

static int test_tx_completion_is_tdc_based(void)
{
    const uint8_t two[2] = {0x11U, 0x22U};

    stub_reset_all();
    uart1_port_init(115200U);
    CHECK(uart1_write(two, 2U) == 2U);
    CHECK(stub_uart_tx_count() == 1U);
    CHECK(stub_uart_tx_data()[0] == 0x11U);
    CHECK(uart1_tx_completed() == 0U);
    complete_one_tx();
    CHECK(uart1_tx_completed() == 1U);
    CHECK(stub_uart_tx_count() == 2U);
    CHECK(stub_uart_tx_data()[1] == 0x22U);
    CHECK(stub_uart_irq_enabled(USART_TDC_INT));
    complete_one_tx();
    CHECK(uart1_tx_completed() == 2U);
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));
    return 0;
}

static int test_polled_console_and_runtime_mode(void)
{
    uart1_port_stats_t stats;
    uint8_t b;

    stub_reset_all();
    uart1_port_init(115200U);
    stub_uart_set_auto_tx(1U);
    stub_os_set_kernel_state(osKernelInactive);
    uart1_port_console_putc('A');
    uart1_port_console_write("BC", 2U);
    uart1_port_get_stats(&stats);
    CHECK(stub_uart_tx_count() == 3U);
    CHECK(stub_uart_tx_data()[0] == 'A');
    CHECK(stub_uart_tx_data()[1] == 'B');
    CHECK(stub_uart_tx_data()[2] == 'C');
    CHECK(stats.tx_completed == 3U);
    CHECK(stats.tx_errors == 0U);
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));

    /* Forced poll timeout returns after bounded spins and counts an error. */
    stub_uart_set_auto_tx(0U);
    uart1_port_console_putc('D');
    uart1_port_get_stats(&stats);
    CHECK(stub_uart_tx_count() == 4U);
    CHECK(stub_uart_tx_data()[3] == 'D');
    CHECK(stats.tx_errors == 1U);
    CHECK(stats.tx_completed == 3U);

    /* Runtime mode uses the TX ring and TDC interrupt completion path. */
    CHECK(stub_uart_finish_tx());
    stub_uart_clear_flags(USART_TDC_FLAG);
    stub_uart_set_auto_tx(1U);
    stub_os_set_kernel_state(osKernelRunning);
    uart1_port_console_putc('E');
    CHECK(stub_uart_tx_count() == 5U);
    CHECK(stub_uart_tx_data()[4] == 'E');
    CHECK(stub_uart_irq_enabled(USART_TDC_INT));
    CHECK(uart1_tx_completed() == 3U);
    complete_one_tx();
    CHECK(uart1_tx_completed() == 4U);
    CHECK(!stub_uart_irq_enabled(USART_TDC_INT));

    /* RX independent from TX load. */
    deliver_rx_clean(0x7EU);
    CHECK(uart1_read(&b));
    CHECK(b == 0x7EU);
    return 0;
}

int main(void)
{
    struct {
        const char *name;
        int (*fn)(void);
    } tests[] = {
        {"init_config", test_init_config},
        {"rx_ring_full_and_recovery", test_rx_ring_full_and_recovery},
        {"rx_error_cleanup", test_rx_error_cleanup},
        {"tx_bounded_completion", test_tx_bounded_completion},
        {"tx_partial_accept", test_tx_partial_accept},
        {"tx_completion_is_tdc_based", test_tx_completion_is_tdc_based},
        {"polled_console_and_runtime_mode", test_polled_console_and_runtime_mode},
    };
    uint32_t i;

    for (i = 0U; i < (uint32_t)(sizeof(tests) / sizeof(tests[0])); i++) {
        if (tests[i].fn() != 0) {
            fprintf(stderr, "test_uart_port: %s failed\n", tests[i].name);
            return 1;
        }
        printf("PASS uart_port.%s\n", tests[i].name);
    }
    return 0;
}
