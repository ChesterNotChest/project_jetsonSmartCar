/*
 * route_car USART1 byte port (PA9 TX / PA10 RX, 115200 8N1, no flow control).
 *
 * The port owns the strong USART1_IRQHandler, a 1024-byte static RX ring,
 * a bounded 512-byte TX ring, error/overflow counters and exact TX completion
 * counting. The BSP console bridge delegates to route_uart_board_init() and
 * route_uart_putchar(); the 03 protocol layer consumes uart1_write(),
 * uart1_read(), uart1_rx_available(), uart1_rx_stats() and completion counts.
 */
#ifndef ROUTE_CAR_UART1_PORT_H
#define ROUTE_CAR_UART1_PORT_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UART1_PORT_BAUDRATE 115200U
#define UART1_PORT_RX_RING_BYTES 1024U
#define UART1_PORT_TX_RING_BYTES 512U
#define UART1_PORT_IRQ_PRIORITY 2U
#define UART1_PORT_ENCODER_IRQ_PRIORITY 1U

typedef struct {
    uint32_t rx_accepted;
    uint32_t rx_overflow;      /* RX ring full, new byte dropped */
    uint32_t rx_overrun;       /* hardware receiver overrun (ROERR) */
    uint32_t rx_framing_error;
    uint32_t rx_noise_error;
    uint32_t rx_parity_error;
    uint32_t tx_accepted;      /* bytes accepted into the TX ring */
    uint32_t tx_dropped;       /* bytes rejected because the TX ring is full */
    uint32_t tx_completed;     /* bytes fully shifted out (TDC completion) */
    uint32_t tx_errors;        /* bounded poll timeout / TX error */
} uart1_port_stats_t;

/* BSP console bridge targets required by 0002-usart1-bidirectional.patch. */
void route_uart_board_init(uint32_t baudrate);
void route_uart_putchar(int ch);

/* Port interface for platform and the 03 protocol layer. */
void uart1_port_init(uint32_t baudrate);
bool uart1_port_ensure_init(uint32_t baudrate);
bool uart1_port_is_initialized(void);

/* Non-blocking bounded write. Returns the number of bytes accepted. Rejected
 * bytes are counted in tx_dropped. Safe from thread context after startup. */
uint32_t uart1_write(const uint8_t *data, uint32_t len);

/* Byte reads from the static RX ring. */
bool uart1_read(uint8_t *byte);
uint32_t uart1_rx_available(void);

/* Counter snapshots. */
void uart1_port_get_stats(uart1_port_stats_t *stats);
void uart1_rx_stats(uart1_port_stats_t *stats);
uint32_t uart1_tx_completed(void);
uint32_t uart1_tx_dropped(void);
uint32_t uart1_rx_overflow(void);

/* Pre-scheduler console output uses short bounded polling; after the
 * scheduler is running it forwards to the non-blocking TX ring. */
void uart1_port_console_putc(uint8_t ch);
void uart1_port_console_write(const char *data, uint32_t len);

/* Strong Flash vector handler (RX RDBF/error + TX TDC completion). */
void USART1_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* ROUTE_CAR_UART1_PORT_H */
