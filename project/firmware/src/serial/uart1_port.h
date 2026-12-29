/*
 * uart1_port.h - USART1 PA9/PA10 双向底层字节通道（01）
 *
 * 边界（design 决策 4 / spec "USART1 双向底层通道"）：
 *  - 板级补丁 0002 负责 USART1 时钟、PA9 复用推挽 TX、PA10 输入上拉 RX、
 *    115200 8N1 无流控并使能收发；本模块负责 NVIC、RDBF/ERR 中断、
 *    接收环形缓冲与有界发送状态机。
 *  - 03 协议层在本模块之上实现行帧/CRC/会话/队列；本模块只提供字节与计数。
 *  - 临界区仅覆盖寄存器访问与环形游标更新。
 *  - RX 中断优先级 2（低于编码器 EXINT 的 1）；NVIC 分组由内核 main 设为
 *    NVIC_PRIORITY_GROUP_2（见 at32f403a_407 内核 main.c）。
 */
#ifndef UART1_PORT_H
#define UART1_PORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UART1_RX_RING_SIZE 1024u /* 与 RC_RX_RING_SIZE 一致 */
#define UART1_TX_SLOT_SIZE 256u  /* 单帧上限（03 行帧 256 字节） */

typedef struct {
    uint32_t rx_bytes;          /* 累计接收并成功入环的字节 */
    uint32_t rx_overflow;       /* 环满被丢弃的字节 */
    uint32_t rx_overrun_errors; /* USART ROERR 计数 */
    uint32_t rx_frame_errors;   /* USART FERR 计数 */
    uint32_t rx_noise_errors;   /* USART NERR 计数 */
    uint32_t tx_bytes_done;     /* 已发送完成字节 */
    uint32_t tx_drop;           /* 忙时拒绝/超时丢弃的发送次数 */
} uart1_stats_t;

/*
 * 初始化：重置环形缓冲与统计，使能 USART1_IRQn（优先级 2）与
 * RDBF/ERR 中断。板级 115200 8N1 与引脚配置已由内核 main 完成。
 * 返回 0 成功。
 */
uint32_t uart1_port_init(void);

/* ---- 接收（中断写环，任务读） ---- */

/* 从环形缓冲取一个字节；返回 0 成功，1 缓冲空 */
uint32_t uart1_read(uint8_t *byte);

/* 当前可读字节数 */
uint32_t uart1_rx_available(void);

/* 接收统计快照（读清不复位计数，仅供诊断） */
void uart1_rx_stats(uart1_stats_t *stats);

/* ---- 发送（单槽状态机，由 serial_tx 线程 1 ms 轮询推进） ---- */

/* 提交一帧：空闲时接受并拷贝到发送槽，返回 0；忙时返回 1 并计 tx_drop */
uint32_t uart1_tx_start(const uint8_t *data, uint32_t len);

/* 发送是否进行中 */
uint32_t uart1_tx_busy(void);

/* 推进发送：查询 TDBE 并写入下一个字节（临界区外轮询，不阻塞） */
void uart1_tx_service(void);

/* 发送统计快照 */
void uart1_tx_stats(uart1_stats_t *stats);

/* 有界轮询发送单字节：最多空转 max_spins 次等待 TDBE；成功返回 0，
 * 超时返回 1。仅用于启动前日志路径（调度器启动后禁止调用）。 */
uint32_t uart1_tx_bounded_putc(uint8_t byte, uint32_t max_spins);

/* USART1 中断处理（强符号；RDBF 入环，ORE/FERR/NERR 计数并清除） */
void USART1_IRQHandler(void);

#ifdef __cplusplus
}
#endif

#endif /* UART1_PORT_H */
