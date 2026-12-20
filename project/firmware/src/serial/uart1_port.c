/*
 * uart1_port.c - USART1 PA9/PA10 双向底层字节通道实现（01）
 *
 * 接收：USART1_IRQHandler 读取数据寄存器写入 1024 字节静态环形缓冲；
 *       环满丢弃新字节并累加 rx_overflow；ROERR/FERR/NERR 计数并清除。
 * 发送：单槽状态机，uart1_tx_service 由 serial_tx 线程 1 ms 轮询推进；
 *       忙时提交返回失败并计数。临界区仅含游标更新。
 */
#include <stddef.h>
#include "uart1_port.h"

#ifndef UART1_PORT_HOST_TEST
#include "at32f403a_407.h"
#include "at32f403a_407_usart.h"
#endif

/* ==================== 接收环形缓冲（静态存储） ==================== */

static volatile uint8_t s_rx_ring[UART1_RX_RING_SIZE];
/* 索引为单调 uint32，访问时按 SIZE 掩码；容量即 1024（head-tail==SIZE 判满） */
static volatile uint32_t s_rx_head; /* ISR 写 */
static volatile uint32_t s_rx_tail; /* 任务读 */

static volatile uint32_t s_rx_bytes;
static volatile uint32_t s_rx_overflow;
static volatile uint32_t s_rx_overrun_errors;
static volatile uint32_t s_rx_frame_errors;
static volatile uint32_t s_rx_noise_errors;

/* ==================== 发送单槽 ==================== */

static uint8_t s_tx_slot[UART1_TX_SLOT_SIZE];
static volatile uint32_t s_tx_len;
static volatile uint32_t s_tx_idx;
static volatile uint32_t s_tx_busy;
static volatile uint32_t s_tx_bytes_done;
static volatile uint32_t s_tx_drop;

/* ==================== 临界区（仅寄存器/游标操作） ==================== */

#ifndef UART1_PORT_HOST_TEST
static inline void critical_enter(void) { __disable_irq(); }
static inline void critical_exit(void) { __enable_irq(); }
#else
static inline void critical_enter(void) { }
static inline void critical_exit(void) { }
#endif

/* ==================== 初始化 ==================== */

uint32_t uart1_port_init(void)
{
    uint32_t i;
    for (i = 0; i < UART1_RX_RING_SIZE; i++) {
        s_rx_ring[i] = 0u;
    }
    s_rx_head = 0u;
    s_rx_tail = 0u;
    s_rx_bytes = 0u;
    s_rx_overflow = 0u;
    s_rx_overrun_errors = 0u;
    s_rx_frame_errors = 0u;
    s_rx_noise_errors = 0u;

    s_tx_len = 0u;
    s_tx_idx = 0u;
    s_tx_busy = 0u;
    s_tx_bytes_done = 0u;
    s_tx_drop = 0u;

    /* RX 中断优先级 2（低于编码器 EXINT 的 1）；分组为 GROUP_2 */
    nvic_irq_enable(USART1_IRQn, 2, 0);
    usart_interrupt_enable(USART1, USART_RDBF_INT, TRUE);
    usart_interrupt_enable(USART1, USART_ERR_INT, TRUE); /* ORE/FERR/NERR */
    return 0u;
}

/* ==================== 接收 ==================== */

uint32_t uart1_rx_available(void)
{
    uint32_t head;
    uint32_t tail;
    critical_enter();
    head = s_rx_head;
    tail = s_rx_tail;
    critical_exit();
    return head - tail;
}

uint32_t uart1_read(uint8_t *byte)
{
    critical_enter();
    if (s_rx_head == s_rx_tail) {
        critical_exit();
        return 1u;
    }
    *byte = s_rx_ring[s_rx_tail & (UART1_RX_RING_SIZE - 1u)];
    s_rx_tail++;
    critical_exit();
    return 0u;
}

void uart1_rx_stats(uart1_stats_t *stats)
{
    if (stats == NULL) {
        return;
    }
    critical_enter();
    stats->rx_bytes = s_rx_bytes;
    stats->rx_overflow = s_rx_overflow;
    stats->rx_overrun_errors = s_rx_overrun_errors;
    stats->rx_frame_errors = s_rx_frame_errors;
    stats->rx_noise_errors = s_rx_noise_errors;
    critical_exit();
}

/* ==================== 发送 ==================== */

uint32_t uart1_tx_busy(void)
{
    return s_tx_busy;
}

uint32_t uart1_tx_start(const uint8_t *data, uint32_t len)
{
    uint32_t i;
    if (data == NULL || len == 0u || len > UART1_TX_SLOT_SIZE) {
        s_tx_drop++;
        return 1u;
    }
    critical_enter();
    if (s_tx_busy) {
        critical_exit();
        s_tx_drop++;
        return 1u;
    }
    for (i = 0; i < len; i++) {
        s_tx_slot[i] = data[i];
    }
    s_tx_len = len;
    s_tx_idx = 0u;
    s_tx_busy = 1u;
    critical_exit();
    return 0u;
}

void uart1_tx_service(void)
{
    uint32_t idx;
    uint32_t len;
    uint32_t busy;
    critical_enter();
    busy = s_tx_busy;
    idx = s_tx_idx;
    len = s_tx_len;
    critical_exit();

    if (!busy) {
        return;
    }

    /* TDBE 就绪则写入下一个字节；不在中断中发送，由线程轮询推进 */
    while (idx < len) {
        if (usart_flag_get(USART1, USART_TDBE_FLAG) == RESET) {
            break;
        }
        usart_data_transmit(USART1, s_tx_slot[idx]);
        idx++;
    }

    critical_enter();
    s_tx_idx = idx;
    if (idx >= len) {
        s_tx_busy = 0u;
        s_tx_len = 0u;
        s_tx_bytes_done += len;
    }
    critical_exit();
}

void uart1_tx_stats(uart1_stats_t *stats)
{
    if (stats == NULL) {
        return;
    }
    critical_enter();
    stats->tx_bytes_done = s_tx_bytes_done;
    stats->tx_drop = s_tx_drop;
    critical_exit();
}

uint32_t uart1_tx_bounded_putc(uint8_t byte, uint32_t max_spins)
{
    uint32_t spins = 0u;
    while (usart_flag_get(USART1, USART_TDBE_FLAG) == RESET) {
        spins++;
        if (spins > max_spins) {
            s_tx_drop++;
            return 1u;
        }
    }
    usart_data_transmit(USART1, byte);
    return 0u;
}

/* ==================== USART1 中断处理（强符号） ==================== */

void USART1_IRQHandler(void)
{
    /* 读数据缓冲满：入环；环满保留已有字节，丢弃新字节并计数 */
    if (usart_flag_get(USART1, USART_RDBF_FLAG) != RESET) {
        uint16_t data = usart_data_receive(USART1);
        uint32_t head = s_rx_head;
        if ((head - s_rx_tail) >= UART1_RX_RING_SIZE) {
            s_rx_overflow++; /* 满：丢弃，不覆盖 */
        } else {
            s_rx_ring[head & (UART1_RX_RING_SIZE - 1u)] =
                (uint8_t)(data & 0xFFu);
            s_rx_head = head + 1u;
            s_rx_bytes++;
        }
    }

    /* 溢出错误：计数并清除，后续字节序列仍可完整接收 */
    if (usart_flag_get(USART1, USART_ROERR_FLAG) != RESET) {
        s_rx_overrun_errors++;
        usart_flag_clear(USART1, USART_ROERR_FLAG);
    }
    if (usart_flag_get(USART1, USART_FERR_FLAG) != RESET) {
        s_rx_frame_errors++;
        usart_flag_clear(USART1, USART_FERR_FLAG);
    }
    if (usart_flag_get(USART1, USART_NERR_FLAG) != RESET) {
        s_rx_noise_errors++;
        usart_flag_clear(USART1, USART_NERR_FLAG);
    }
}
