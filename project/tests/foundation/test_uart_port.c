/*
 * test_uart_port.c - USART1 环形缓冲/溢出恢复/TX 有界发送主机测试（tasks.md 3.1/3.2）
 *
 * 编译：gcc -DUART1_PORT_HOST_TEST ../../firmware/src/serial/uart1_port.c
 *            test_uart_port.c host_stubs/at32_fake.c
 * 断言：
 *  U1 初始化：NVIC(USART1_IRQn,2,0) + RDBF/ERR 中断使能，统计清零
 *  U2 逐字节入环/读出（顺序保持）
 *  U3 环满保留已有字节，新字节丢弃计数
 *  U4 溢出后恢复：排出后可继续完整接收
 *  U5 大突发：1024 保留 + 976 溢出
 *  U6 ROERR/FERR/NERR 计数并清除
 *  U7 TX 单槽推进、完成计数、忙拒绝、超长拒绝
 *  U8 有界 putc 超时与成功路径
 */
#include <stdio.h>
#include <string.h>
#include "uart1_port.h"
#include "at32_fake.h"

static int failures;

#define CHECK(cond, msg)                                                    \
    do {                                                                    \
        if (cond) {                                                         \
            printf("  PASS: %s\n", msg);                                    \
        } else {                                                            \
            printf("  FAIL: %s\n", msg);                                    \
            failures++;                                                     \
        }                                                                   \
    } while (0)

static void feed_rx(uint8_t b)
{
    g_fake_usart.dt = b;
    g_fake_usart.sr |= USART_RDBF_FLAG;
    USART1_IRQHandler();
}

int main(void)
{
    uint32_t i;
    uint8_t byte;
    uart1_stats_t st;

    printf("U1: init\n");
    at32_fake_reset();
    CHECK(uart1_port_init() == 0u, "init returns 0");
    CHECK(g_fake_nvic_count == 1 && g_fake_nvic_enables[0] == USART1_IRQn &&
          g_fake_nvic_enables[1] == 2 && g_fake_nvic_enables[2] == 0,
          "NVIC USART1_IRQn priority (2,0)");
    CHECK(g_fake_usart_int_count == 2 &&
          g_fake_usart_int_enables[0] == (int)USART_RDBF_INT &&
          g_fake_usart_int_enables[1] == (int)USART_ERR_INT,
          "RDBF + ERR interrupts enabled");
    uart1_rx_stats(&st);
    uart1_tx_stats(&st);
    CHECK(st.rx_bytes == 0 && st.rx_overflow == 0 && st.tx_bytes_done == 0,
          "stats zero after init");

    printf("U2: byte-by-byte roundtrip\n");
    for (i = 0; i < 100; i++) {
        feed_rx((uint8_t)i);
    }
    CHECK(uart1_rx_available() == 100, "100 bytes available");
    {
        int ok = 1;
        for (i = 0; i < 100; i++) {
            if (uart1_read(&byte) != 0u || byte != (uint8_t)i) {
                ok = 0;
            }
        }
        CHECK(ok, "roundtrip order preserved");
    }
    CHECK(uart1_read(&byte) == 1u, "read on empty returns 1");

    printf("U3/U4: ring full, overflow, recovery\n");
    at32_fake_reset();
    uart1_port_init();
    for (i = 0; i < UART1_RX_RING_SIZE; i++) {
        feed_rx('A');
    }
    CHECK(uart1_rx_available() == UART1_RX_RING_SIZE, "ring holds 1024");
    feed_rx('B');
    uart1_rx_stats(&st);
    CHECK(st.rx_bytes == 1024 && st.rx_overflow == 1,
          "overflow counted, existing bytes kept");
    {
        int ok = 1;
        for (i = 0; i < UART1_RX_RING_SIZE; i++) {
            if (uart1_read(&byte) != 0u || byte != 'A') {
                ok = 0;
            }
        }
        CHECK(ok, "all 1024 existing bytes intact after overflow");
    }
    feed_rx('C');
    CHECK(uart1_read(&byte) == 0u && byte == 'C',
          "reception works again after drain");

    printf("U5: big burst\n");
    at32_fake_reset();
    uart1_port_init();
    for (i = 0; i < 2000; i++) {
        feed_rx('Z');
    }
    uart1_rx_stats(&st);
    CHECK(st.rx_bytes == 1024 && st.rx_overflow == 976,
          "2000-byte burst: 1024 kept, 976 dropped");

    printf("U6: error flags\n");
    at32_fake_reset();
    uart1_port_init();
    g_fake_usart.sr |= USART_ROERR_FLAG | USART_FERR_FLAG | USART_NERR_FLAG;
    USART1_IRQHandler();
    uart1_rx_stats(&st);
    CHECK(st.rx_overrun_errors == 1 && st.rx_frame_errors == 1 &&
          st.rx_noise_errors == 1,
          "three error counts incremented");
    CHECK(!(g_fake_usart.sr & (USART_ROERR_FLAG | USART_FERR_FLAG |
                               USART_NERR_FLAG)),
          "error flags cleared");

    printf("U7: TX slot state machine\n");
    at32_fake_reset();
    uart1_port_init();
    {
        /* 真实 TDBE 语义：写入 dt 后标志清除，移位寄存器腾空后重新置位；
         * 每次 service 最多发出当前 TDBE 就绪的字节 */
        const uint8_t frame[3] = {0xAA, 0xBB, 0xCC};
        CHECK(uart1_tx_start(frame, 3) == 0u, "tx_start accepted when idle");
        CHECK(uart1_tx_busy() == 1u, "busy after start");
        uart1_tx_service(); /* TDBE 置位（复位默认）：发出第 1 字节 */
        CHECK(uart1_tx_busy() == 1u && g_fake_usart.dt == 0xAAu,
              "first service sends byte 0xAA");
        g_fake_usart.sr |= USART_TDBE_FLAG;
        uart1_tx_service();
        CHECK(g_fake_usart.dt == 0xBBu, "second service sends 0xBB");
        g_fake_usart.sr |= USART_TDBE_FLAG;
        uart1_tx_service();
        uart1_tx_stats(&st);
        CHECK(uart1_tx_busy() == 0u && st.tx_bytes_done == 3,
              "third service completes and counts 3 bytes");
    }
    {
        const uint8_t f2[2] = {1, 2};
        uart1_tx_stats(&st);
        CHECK(uart1_tx_start(f2, 2) == 0u, "second frame accepted");
        CHECK(uart1_tx_start(f2, 2) == 1u, "busy reject returns 1");
        uart1_tx_stats(&st);
        CHECK(st.tx_drop == 1, "busy reject counted as drop");
        /* 清除 TDBE（忙）再 service：无进展 */
        g_fake_usart.sr &= ~USART_TDBE_FLAG;
        uart1_tx_service();
        CHECK(uart1_tx_busy() == 1u, "no progress while TDBE clear");
        g_fake_usart.sr |= USART_TDBE_FLAG;
        uart1_tx_service();
        g_fake_usart.sr |= USART_TDBE_FLAG;
        uart1_tx_service();
        CHECK(uart1_tx_busy() == 0u, "completes after TDBE set");
    }
    {
        uint8_t big[UART1_TX_SLOT_SIZE + 1];
        memset(big, 0xEE, sizeof(big));
        uart1_tx_stats(&st);
        CHECK(uart1_tx_start(big, sizeof(big)) == 1u,
              "oversize frame rejected");
        uart1_tx_stats(&st);
        CHECK(st.tx_drop == 2, "oversize reject counted");
    }

    printf("U8: bounded putc\n");
    at32_fake_reset();
    uart1_port_init();
    g_fake_usart.sr &= ~USART_TDBE_FLAG; /* 忙 */
    CHECK(uart1_tx_bounded_putc('x', 3) == 1u, "bounded putc times out");
    g_fake_usart.sr |= USART_TDBE_FLAG;
    CHECK(uart1_tx_bounded_putc('y', 3) == 0u && g_fake_usart.dt == 'y',
          "bounded putc succeeds when ready");

    printf("\n%s (%d failures)\n", failures ? "FAILED" : "ALL PASS", failures);
    return failures ? 1 : 0;
}
