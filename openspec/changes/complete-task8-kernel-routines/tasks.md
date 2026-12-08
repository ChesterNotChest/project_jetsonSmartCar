# Tasks

> 本清单是 2026-12-08 事后回填。已勾选项表示**真实发生并有文件/串口/用户事实支撑**，不是“原计划已完成”。

## 1. 构建与静态

- [x] 1.1 以课程附件 `vendor/device` 建立 `~/ohos-task8-course` 隔离树；验证方式：`README.md` 与 `evidence.md`
- [x] 1.2 安装六个示例源码与 `task8_common.h`，配置 `demo/BUILD.gn` 静态库；验证方式：`src/.../demo` 文件齐全
- [x] 1.3 通过 `task8_demo` GN 参数分别构建六个变体；验证方式：`README.md` 与 `firmware/manifest.json`
- [x] 1.4 确认 6/6 退出码 0、编译器 0 error/0 warning；验证方式：`README.md` 与 `evidence.md`
- [x] 1.5 完成 126/126 静态检查，覆盖向量/初始栈、USART1、堆边界、入口/API、镜像隔离；验证方式：`README.md` 与 `evidence.md`
- [x] 1.6 确认六个 BIN 的 SHA-256 互不相同；验证方式：`firmware/manifest.json`
- [x] 1.7 保留六个 BIN/ELF/HEX，不覆盖；验证方式：`firmware/manifest.json` 与 `firmware/SHA256SUMS`

## 2. 平台适配

- [x] 2.1 把 `LOSCFG_SYS_HEAP_SIZE` 改为链接边界差值，六变体堆终点均在 `0x20016000`；验证方式：各变体 ELF 反汇编/符号
- [x] 2.2 把日志迁到 USART1 PA9 TX / PA10 输入、115200 8N1、轮询、无 DMA；验证方式：`task8.check.json` 的 serial_config
- [x] 2.3 确认 tick 频率 1000 Hz，所有等待经 `Task8MsToTicks()` 换算；验证方式：串口横幅与源码
- [x] 2.4 确认每个镜像只链接一个示例库，无多入口同时运行；验证方式：字符串/符号隔离检查

## 3. task8_msgq 实板

- [x] 3.1 用户实板运行 `task8_msgq.bin`；验证方式：用户确认 + 会话 `20261208_170356_COM9`
- [x] 3.2 记录 3 个发送者、2 个接收者、容量 3、消息大小 8；验证方式：`osMessageQueueNew/GetCapacity/GetMsgSize`
- [x] 3.3 记录消息 0..12 的 send/get；验证方式：`[Message Test] sender... send ...` / `recevier... get ...`
- [x] 3.4 记录最终 count=0、space=3、`osMessageQueueDelete status: 0`、`message-queue demo done`；验证方式：同会话末尾
- [x] 3.5 记录 `demo done` 后 `[ERR][IdleCore000]OsMemFree check error!`；验证方式：09:04:00.017 的串口行
- [x] 3.6 分别记录“删除调用成功”与“退出回收状态”；验证方式：`evidence.md` 两段分列
- [ ] 3.7 定位 `OsMemFree check error` 的根因（线程退出/对象删除/堆元数据）；验证方式：更细调试日志或最小复现
- [ ] 3.8 修复后连续运行 msgq 多次，确认 demo 后不再报错且可继续分配；验证方式：重复烧录/运行日志与堆统计

## 4. 其余五变体

- [x] 4.1 记录五个变体的启动/运行线索，但不据此勾实板通过；验证方式：各变体会话横幅
- [ ] 4.2 逐项验收 `task8_delay` 的 osDelay/osDelayUntil tick 差；验证方式：完整日志与预期对照
- [ ] 4.3 逐项验收 `task8_thread` 的创建/状态/栈/挂起/恢复/改优先级/终止；验证方式：完整日志
- [ ] 4.4 逐项验收 `task8_mutex` 的奇偶计数、owner、持锁终止/删除；验证方式：完整日志
- [ ] 4.5 逐项验收 `task8_semaphore` 的 4 令牌/7 工人 GOT/RETURN 上限；验证方式：完整日志
- [ ] 4.6 逐项验收 `task8_chassis` 的 producer/worker/monitor/summary 与 250/500 ms 节奏；验证方式：完整日志
- [ ] 4.7 对五个变体重复检查 demo 结束后的回收异常；验证方式：各自末尾日志

## 5. 硬件门禁与证据

- [ ] 5.1 读取完整 MCU 型号、Flash/RAM 容量和选项字节；验证方式：芯片印字/Bootloader ID/选项字节记录
- [ ] 5.2 建立可恢复原固件备份并回读校验；验证方式：`backups/YYYY-MM-DD/...` 下固件、SHA-256、回读记录
- [x] 5.3 保留 msgq 的短串口摘要；验证方式：`evidence.md`
- [x] 5.4 明确本轮记录阶段未编译、未烧录、未打开 COM；验证方式：proposal/design/WORK_STATUS 的边界说明

## 6. 记录与集成

- [x] 6.1 报告 8 正文已写入 Feishu；验证方式：Feishu 文档
- [ ] 6.2 补齐报告 8 的串口/烧录截图；验证方式：Feishu 中不再保留图片 TODO（当前保留）
- [x] 6.3 在 `WORK_STATUS.md` 中按任务链接源码、固件、验证与待办；验证方式：task8 小节四类链接齐全
- [x] 6.4 运行 `openspec validate complete-task8-kernel-routines --strict` 并通过；验证方式：退出码 0、无错误（2026-12-08 已通过）
## Workflow follow-up

- `OsMemFree check error` 和其余五变体验收完成前，task8 保持“部分完成”。
- 报告 8 的图片 TODO 保留，本次不修改 Feishu。
