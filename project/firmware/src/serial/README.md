# route_car USART1 字节通道

`serial/uart1_port.{c,h}` 实现 route_car 的 USART1 底层双向字节通道：PA9 TX（复用推挽，默认映射）、PA10 RX（输入上拉），115200、8 位数据、1 停止位、无校验、无硬件流控，`USART1_MUX` 保持关闭。源文件安装后对应 `vendor/hihope/route_car/demo/route_car/serial/`。

## BSP 桥接接口

BSP 补丁 `0002-usart1-bidirectional.patch` 将 `at32f403a_407_board.c` 的旧 USART2 轮询日志实现替换为以下委托接口，函数名和原型固定：

```c
void route_uart_board_init(uint32_t baudrate);
void route_uart_putchar(int ch);
```

- `uart_print_init(baudrate)` 调用 `route_uart_board_init(baudrate)`。
- `fputc(ch, file)` 调用 `route_uart_putchar(ch)` 并返回 `ch`。
- `route_uart_board_init()` 完成 USART1/GPIOA/IOMUX 时钟、PA9/PA10 配置、USART1 参数、RDBF 与错误中断、NVIC 优先级 2 和收发使能。
- `route_uart_putchar()` 在调度器启动前走短时有界轮询发送，在调度器运行后转发到非阻塞 TX 环形缓冲。

## 中断与优先级

`USART1_IRQHandler` 为强符号 Flash 向量实现，处理接收和发送完成事件：

- NVIC 优先级为 2，编码器 EXINT 优先级为 1，串口中断低于编码器中断。
- 接收中断开启 `USART_RDBF_INT` 与 `USART_ERR_INT`；发送完成中断 `USART_TDC_INT` 仅在 TX 环非空时开启，队列排空后关闭。
- 中断读取状态寄存器后读取数据寄存器，清除 RDBF 以及 PERR/FERR/NERR/ROERR 标志。
- 发送中断在 `USART_TDC_FLAG` 置位时完成一个字节的发送计数，并从 TX 环写入下一个字节；最后一个字节完成时清除 TDC 标志并关闭 TDC 中断。
- 中断服务例程仅包含寄存器读写、标志清理、游标更新和单字节写入，无格式化、无循环等待、无系统调用。

## 接收路径

- 静态环形缓冲 `s_rx_ring[1024]`，容量 1024 字节。
- 正常字节写入环后递增 `rx_accepted`；环满时保留已有字节，丢弃新字节并递增 `rx_overflow`。
- PERR/FERR/NERR/ROERR 分别递增 `rx_parity_error`、`rx_framing_error`、`rx_noise_error`、`rx_overrun`，错误帧字节丢弃；读取数据寄存器后错误标志清除，后续干净字节继续接收。
- 消费接口：`uart1_read(uint8_t *byte)`、`uart1_rx_available()`、`uart1_rx_stats(uart1_port_stats_t *stats)`、`uart1_rx_overflow()`。

## 发送路径

- 静态环形缓冲 `s_tx_ring[512]`，容量 512 字节，有界非阻塞写入。
- `uart1_write(data, len)` 返回接受的字节数；空间不足时接受可容纳部分，其余字节计入 `tx_dropped`；写者占用时返回 0 并计入 `tx_dropped`。
- 字节拷贝在关中断区外完成；`LOS_IntLock()/LOS_IntRestore()` 仅保护写者标志、环游标提交、寄存器触发和统计更新。
- `tx_completed` 只在 `USART_TDC_FLAG` 发送完成事件中递增，表示字节已完整移出；`tx_dropped` 表示有界 TX 环拒绝的字节数；`tx_errors` 表示启动轮询超时次数。
- 03 协议层通过 `uart1_tx_completed()` 获取字节级完成计数，用它计算 ACK 最终字节发送时刻与 500 ms 超时。
- 调度器运行后的运行路径保持非阻塞，调用 `uart1_write()` 不等待发送标志，不调用 `printf` 或延时。

## 与 03 协议层边界

`uart1_port` 负责字节级收发、环形缓冲、错误与完成计数以及 `USART1_IRQHandler`。03 协议层位于 `firmware/src/serial/` 后续文件，负责 256 字节行帧、CRC-16/CCITT-FALSE、会话与请求去重、路线事务、8 × 256 B 控制队列、遥测单槽与发送线程调度。协议层调用以下接口：

```c
uint32_t uart1_write(const uint8_t *data, uint32_t len);
bool uart1_read(uint8_t *byte);
uint32_t uart1_rx_available(void);
void uart1_rx_stats(uart1_port_stats_t *stats);
void uart1_port_get_stats(uart1_port_stats_t *stats);
uint32_t uart1_tx_completed(void);
uint32_t uart1_tx_dropped(void);
uint32_t uart1_rx_overflow(void);
```

格式化在调用线程的局部缓冲中完成，随后通过 `uart1_write()` 发送；启动标识在调度器启动前通过 `uart1_port_console_write()` 逐字节短轮询输出。

## 主机验证

```bash
cd project/tests/foundation
bash run_tests.sh
```

`test_uart_port.c` 编译真实 `uart1_port.c` 并挂接虚拟 AT32 寄存器/CMSIS 桩，覆盖：PA9/PA10 与 115200 8N1 配置、NVIC 优先级、1024 字节 RX 满环与溢出后恢复顺序、错误标志计数与清除、512 字节 TX 满环与部分接受、丢弃计数、逐字节 TDC 完成计数、启动轮询超时、运行时非阻塞发送、临界区配对与 RX/TX 独立性。
