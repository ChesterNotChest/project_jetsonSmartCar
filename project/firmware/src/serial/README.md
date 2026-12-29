# serial/ - USART1 双向底层通道（01）与 03 协议层边界

## 职责划分

| 层 | 文件 | 职责 |
| --- | --- | --- |
| 板级 | 补丁 `0002-usart1-bidirectional.patch` | USART1 时钟、PA9 复用推挽 TX、PA10 输入上拉 RX、115200 8N1、无流控、收发使能；启动前轮询 `Usart1_send_byte`（printf 重定向） |
| 字节通道（本模块） | `uart1_port.{c,h}` | NVIC（优先级 2）、RDBF/ERR 中断、1024 B 静态 RX 环、有界 TX 单槽、统计计数 |
| 协议层（03） | `serial/` 后续文件 | 行帧 `@1|...|crc\n`、CRC-16/CCITT-FALSE、session、请求去重、路线事务、8×256 B 控制队列与遥测槽 |

03 只依赖 `uart1_port` 的字节接口与计数，不直接访问 USART 寄存器。

## RX：接收中断写环

- `USART1_IRQHandler`（强符号，向量唯一性由 `verify_foundation.py` C06 核对）：
  RDBF 读 `dt` 入 1024 B 静态环；环满保留已有字节、丢弃新字节并累加
  `rx_overflow`；ROERR/FERR/NERR 分别计数并清除标志——溢出后后续字节序列
  仍可完整接收。
- 任务侧：`uart1_read()` / `uart1_rx_available()`；临界区仅含游标读取更新。
- 中断优先级 2（编码器 EXINT 为 1，NVIC_PRIORITY_GROUP_2）；处理函数不含
  printf/锁/堆操作。

## TX：有界单槽状态机

- `uart1_tx_start(buf,len)`：空闲时接受（≤256 B 单槽），忙时返回 1 并计
  `tx_drop`。
- `uart1_tx_service()`：由 `serial_tx` 线程 1 ms 轮询，查询 TDBE 逐字节写入，
  完成时累加 `tx_bytes_done`；不阻塞控制周期。
- `uart1_tx_bounded_putc(byte,max_spins)`：仅启动前日志路径使用；调度器启动后
  禁止调用（03 接入后统一走 TX 队列）。
- 03 使用 `tx_bytes_done` 计算 ACK 发送完成时刻（500 ms 超时判定）。

## 与 03 的接口约定

1. 03 的接收解析线程从 `uart1_rx_read` 逐字节取数，在换行处重新同步；
   `rx_overflow` 增量即帧失步信号。
2. 03 的发送线程从 `tx_control_q` 取帧，逐帧 `uart1_tx_start`，忙时保留重试，
   遥测槽可丢弃并计数。
3. 帧上限 256 字节与 `UART1_TX_SLOT_SIZE` 一致；完整帧处理（CRC、幂等）在
   03 层完成，本模块不做任何协议解析。

## 主机验证示例

```bash
make -C tests/foundation test_uart_port && ./tests/foundation/build/test_uart_port
```

覆盖：逐字节/满环/溢出恢复/2000 字节突发、TX 完成计数、忙拒绝、有界 putc 超时、
错误标志计数清除（`test_uart_port.c` 断言 U1–U8）。
