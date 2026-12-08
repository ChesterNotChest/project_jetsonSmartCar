# 提案：任务 8 内核调度例程（事后归类）

## 为什么

课程任务 8 要求完成通用等待、线程管理、互斥锁、信号量、消息队列五类 LiteOS-M/CMSIS-RTOS2 例程，并用一个综合底盘调度示例串联。实际工作已完成六个独立变体的构建和 126/126 静态核验；`task8_msgq` 经用户实板确认收发和删除成功，但 `demo done` 后立即出现 `OsMemFree check error`，退出回收异常未定位。实板记录只覆盖 msgq 的功能路径，其余五变体未逐项验收。

本 change 是 **2026-12-08 事后补记**：原始工作先有实现与运行，后补记录；本次按真实构建、串口会话和用户实板反馈整理，并把回收异常保留为未解决。

## 变更内容

- 记录六个变体：`task8_delay`、`task8_thread`、`task8_mutex`、`task8_msgq`、`task8_semaphore`、`task8_chassis`；6/6 构建成功、126/126 静态通过。
- 记录每个变体通过 GN 参数 `task8_demo` 单独链接，一次只链一个示例库，避免六个 `APP_FEATURE_INIT` 同时运行。
- 记录 USART1 PA9/PA10、115200 8N1、tick 1000 Hz 和链接边界堆修复。
- 记录 `task8_msgq` 的实板收发与删除成功：消息 0..12、容量 3、消息大小 8、删除返回 0、`demo done`。
- 记录 `demo done` 后的 `[ERR][IdleCore000]OsMemFree check error!`；根因/退出回收路径未定位。
- 记录其余五个变体虽有启动/运行会话，但本次只确认 msgq；五变体保持未逐项验收。
- 报告 8 正文已写入 Feishu，图片 TODO 保留；Feishu 保持原样。

## 能力

### 新增能力

- `course-task8-kernel-routines`：规定任务 8 的六变体独立构建、GN 隔离、tick/堆/串口、msgq 实板功能通过和回收异常未决的记录方式。

### 修改能力

- 无。

## 影响

- 记录与证据摘要位于 `openspec/changes/complete-task8-kernel-routines/`。
- `exp_3/task8/` 的源码、固件、日志和报告草稿保持原样。
- 后续工作：定位 `OsMemFree check error`，逐项验收其余五个变体。
