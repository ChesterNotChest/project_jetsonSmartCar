# Spec Delta

## Purpose

定义课程任务 8 在真实 AT32 小车上完成通用等待、线程管理、互斥锁、信号量、消息队列和综合底盘调度六变体的能力，覆盖独立构建、GN 隔离、tick/堆/串口适配、msgq 实板功能通过和退出回收异常未决的记录方式。

## ADDED Requirements

### Requirement: 任务 8 记录必须标注事后归类

任务 8 记录 SHALL 明确说明这是 2026-12-08 事后补记，并把构建、静态、串口实测、用户实板确认、未解决项分别标注；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅时能识别来源

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写有“事后归类/事后补记”，且 msgq 实板事实标为用户确认

#### Scenario: 构建成功不被扩大

- **WHEN** 六变体均构建成功
- **THEN** 只记录构建/静态完成，不自动推导六变体实板通过

### Requirement: 六个变体必须独立构建并静态核验

任务 8 MUST 构建 `task8_delay`、`task8_thread`、`task8_mutex`、`task8_msgq`、`task8_semaphore`、`task8_chassis` 六个独立变体；每个变体 MUST 完成 21 项静态检查，合计 126/126。

#### Scenario: 六变体固件存在

- **WHEN** 检查任务 8 固件
- **THEN** 六个 BIN 均存在，大小分别为 148,564、151,188、149,836、150,372、150,892、152,908 字节，SHA-256 互不相同

#### Scenario: 静态汇总通过

- **WHEN** 读取 `README.md` 与 `evidence.md`
- **THEN** 6/6 构建退出 0、编译器 0 error/0 warning，126/126 静态检查通过

### Requirement: 六变体必须通过 GN 参数隔离，一次只链一个入口

产品构建 MUST 通过 `task8_demo` GN 参数选择单个示例库，MUST 使用 `--whole-archive` 保留该示例入口，MUST NOT 把六个 `APP_FEATURE_INIT` 同时链入一个镜像。

#### Scenario: 只出现选中示例

- **WHEN** 检查某个变体 ELF/字符串
- **THEN** 只包含选中示例的入口/日志，不包含其他示例的入口；六个 BIN 哈希不同

#### Scenario: 排除多入口同时运行

- **WHEN** 构建 `task8_msgq`
- **THEN** 只链接 `task8_msgq` 库，不链接 delay/thread/mutex/semaphore/chassis 示例入口

### Requirement: tick 与等待必须按实际频率换算

所有毫秒到 tick 的换算 MUST 使用 `osKernelGetTickFreq()`，MUST NOT 把 Hi3861 的 100 tick/s 或固定 `osDelay(100)=1 s` 照搬到本板；`osDelay/osDelayUntil` 的耗时 MUST 可记录。

#### Scenario: 本板 1000 Hz

- **WHEN** 启动任一变体
- **THEN** 串口横幅打印 `tick_freq=1000 Hz`，等待参数按 1000 Hz 换算

#### Scenario: 通用等待可核对

- **WHEN** 运行 `task8_delay`
- **THEN** 日志同时给出 `osDelay`/`osDelayUntil` 的状态与实际 tick 差；100 tick 仅在 100 Hz 时对应 1 秒

### Requirement: 堆与串口必须满足六变体运行条件

六变体 MUST 使用 `__heap_end - __heap_start` 作为堆大小，MUST NOT 使用固定 200 KiB；日志 MUST 走 USART1 PA9 TX / PA10 输入、115200 8N1、轮询发送。

#### Scenario: 堆终点在边界内

- **WHEN** 检查任一变体 ELF
- **THEN** 堆终点为 `0x20016000`，堆大小在 `0x14678..0x14710`，反汇编中没有固定 204800

#### Scenario: 串口可从 CH340 观察

- **WHEN** 检查 `uart_print_init` 与 `fputc`
- **THEN** 使用 USART1 基址 `0x40013800`、GPIOA、PA9 掩码 `0x200`，接收器关闭，无 DMA/USART2 日志路径

### Requirement: task8_msgq 实板收发与删除成功必须记录

`task8_msgq` 的实板事实 MUST 记录：3 个发送者、2 个接收者、容量 3、消息 0..12 的 send/get、最终 count=0/space=3、`osMessageQueueDelete status: 0`、`demo done`。

#### Scenario: 收发路径跑通

- **WHEN** 读取 `20261208_170356_COM9`
- **THEN** 可见 sender1/2/3 与 recevier1/2 的 send/get，消息计数从 0 到 12，容量 3、消息大小 8

#### Scenario: 删除返回成功

- **WHEN** 读取会话末尾
- **THEN** 可见 `final queue count=0, space=3`、`osMessageQueueDelete, status: 0`、`message-queue demo done`

### Requirement: demo done 后的 OsMemFree 异常必须保持未解决

`demo done` 后出现的 `[ERR][IdleCore000]OsMemFree check error!` MUST 记录为未解决异常；MUST NOT 写成已修复、已定性或“删除成功所以堆正常”。

#### Scenario: 异常紧随 done

- **WHEN** 读取 `20261208_170356_COM9` 的 09:04:00.017
- **THEN** 可见 `[ERR][IdleCore000]OsMemFree check error!`，之后到断开前没有新的正常输出

#### Scenario: 删除成功与回收状态分别记录

- **WHEN** 总结 msgq
- **THEN** 分别记录“队列删除返回 0”和“线程退出/堆回收状态”；后者仍未验证

### Requirement: 其余五变体保持未验收

`task8_delay`、`task8_thread`、`task8_mutex`、`task8_semaphore`、`task8_chassis` 的启动/运行线索 MUST 只作线索记录；没有逐项确认时 MUST NOT 勾成实板通过。

#### Scenario: 只有启动横幅

- **WHEN** 某变体只看到启动三行横幅或零散输出
- **THEN** 记录为“有运行线索、未逐项验收”，不写业务路径/清理通过

#### Scenario: msgq 只覆盖自身路径

- **WHEN** 总结六变体实板状态
- **THEN** 只把 msgq 标为功能通过（清理异常未决），其余五变体保持未验收
