# Design

## Context

依赖 01 的单产品、有界线程资源与 Flash 保留页/双页存储后端。现有 `exp_2/task4/serialfix/usart1_log_path.patch` 将日志映射到 USART1，但 RX 关闭，printf 发送存在长关中断路径。协议与字段采用 `project/docs/contracts.md`；02 提供标定处理（含 `SAVE/LOAD/DEFAULTS/DIAG` 与启动自动加载），04 提供运动与状态，05 提供采样结果。默认 USB 保持连接完成标定、路线、采样与结果回读，脱线运行为可选验收。

## Goals / Non-Goals

**Goals:** 路线完整性、执行幂等、可查询状态、默认 USB 连接与可选脱线后持续运行、可读回结果，以及 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 请求缓存、响应字段与错误码透传。

**Non-Goals:** 路线、结果与会话采用 RAM 固定容量，标定快照持久化到 01 保留的双页 Flash；串口承载标定动作、配置与诊断回读；自主任务在 MCU 周期线程推进。

## Decisions

### 1. 分帧与字节收发

01 的 uart1_port 驱动持有 USART1 RX ISR、1024 字节环形缓冲和硬件 overrun 计数；03 工作线程读取该字节通道并解析 256 字节行帧。超长丢弃到换行，部分帧 500 ms 无后续字节时清理。ASCII 数字逐字段校验溢出，CRC 用公共约定 CCITT-FALSE。选择简单可读行帧便于串口日志定位，避免引入 MCU JSON 解析依赖。

03 持有固定 8 × 256 字节控制帧队列与低优先级遥测槽，发送线程通过 01 字节驱动推进并保持编码器中断。ACK 发送期限 500 ms；状态输出和格式化在普通线程。STOP 使用独立原子待处理标记，由运动线程在下个 10 ms 周期应用，减少命令队列拥塞的影响。

### 2. 暂存、提交和保留

`route_store` 两份固定数组，各 32 点。BEGIN 建立 staging_id、参数和点位 bitset；POINT 可乱序，相同内容重传可接受，冲突点返回错误。COMMIT 逐项校验数值范围、起点、段长、完整 bitset 和规范字节 CRC，成功后交换有效索引并清空旧结果。新 BEGIN 或失败 COMMIT 保留 active 索引。暂存 30 秒无有效更新自动释放；STATUS 可显示暂存进度。

### 3. 会话与幂等边界

OPEN 绑定客户端 token，STATUS 全零会话支持重连发现。route_id 和 run_id 为非零 uint32、会话内单调递增；溢出需要复位并重新绑定。最近 8 个有副作用请求保存完整输入和响应，使用字节比较；旧 request 低于高水位且超出缓存返回 STALE_REQUEST。STATUS/RESULT 与 `CALIBRATE GET/DIAG` 为查询，允许原请求重试并返回当前快照；`CALIBRATE SAVE/LOAD/DEFAULTS` 与 `SET_*`/`RESET` 作为有副作用请求缓存完整输入与响应，其中 `SAVE` 同请求重试返回原 `SAVE|generation|calibrated`，新请求在载荷未变化时返回同一 generation 且不擦写。`CALIBRATE SAVE/LOAD/DEFAULTS` 的参数数量与任务空闲/停车校验由协议/标定服务在命令上下文执行，失败返回 `BUSY`/`INCOMPLETE`/`FAULT`/`NO_SAVED`/`FLASH_IO`/`RANGE`/`BAD_ACTION` 并保持原状态（平台 `NOT_CALIBRATED`/`PERSIST_EMPTY`/`PERSIST_IO` 归一化为上述错误码）；`DEFAULTS` 响应沿用 `RESET` 形态 `DEFAULTS|0`。

每次 EXECUTE 在 RAM 保存受理 run_id、高水位和终态。同一当前 run_id 返回当前执行状态；更旧 run_id 返回 STALE_RUN；新 run_id 需上一任务终结、车辆重新摆放原点并由窗口确认后受理，故障任务需先解除锁存并 CHECK。EXECUTE 在完成请求内容一致性校验后从当前运行快照生成响应，以反映剩余倒计时与终态。BEGIN route_id 递增，旧 ID 返回 STALE_ROUTE。COMMIT 保存最近已提交 ID 与 CRC，响应重试读回相同结果。该设计覆盖 ACK 丢失与长时间后请求重放，内存使用保持固定。

### 4. 倒计时所有权

EXECUTE 校验标定与路线，运动线程原子进入 countdown_pending_ack，发送线程完成 ACK 时提交 `ack_sent_tick`，运动线程取 `deadline=ack_sent_tick+2000ms`。对外 STATUS 在 ACK 发送前报告 countdown、countdown_ms=2000，内部子状态保持停车；ACK 失败转 TX_TIMEOUT fault。STOP 在 pending_ack 阶段也有效，清除待启动。默认 USB 保持连接时工具持续查询状态与结果；传输断开（可选脱线验收或异常断连）恢复后工具查询同一 run_id，接受 ACK 丢失时车辆可能已开始任务的状态。

重复请求返回原 run_id，倒计时取当前剩余值。USB 拔出是可选的脱线验收路径，不产生额外启动事件；计时使用 MCU 单调时钟并处理 tick 回绕。复位后路线/结果/会话清空而标定由 02 启动自动加载 Flash 有效记录，窗口通过 STATUS 的 `calibrated` 与 `CALIBRATE DIAG` 判断无需重新上传标定。

### 5. 状态和结果快照

STATUS 响应字段依次为 `OK|STATUS|state|route_id|run_id|point_index|countdown_ms|fault|calibrated`，会话由帧头返回。空 route/run 为 0，空 point 为 -1，fault 为 NONE 或固定错误码。`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 响应字段与 Flash 记录 schema 按 `docs/contracts.md` 扩展节逐项编码，`DIAG` 可随时查询两页有效标志、schema/len/generation/slot/CRC 与 RAM 状态；其他响应与分页定义使用公共约定；数据从同一 run_id 快照读取，RESULT 请求期间结果版本变化时返回 RESULT_CHANGED，工具重新查询。

采样、轨迹每记录一帧；末帧标记 END 和 next_offset/total。所有字段有上界，最多 8 条一页。请求拆页可避免单帧超长；实现阶段补齐共享 C/Python 固定测试向量和每个响应字段，放 `project/tests/protocol/fixtures/`。

## Risks / Trade-offs

- [串口打开导致复位] → 窗口设置 DTR/RTS 两阶段打开，01 量测线路和电源，重连通过空会话识别复位；复位后标定由 Flash 自动加载，窗口显示 `calibrated` 与 `DIAG` 并只重新上传路线。
- [高串口流量影响编码器] → 缩短临界区，固定 TX 容量、遥测最多 5 Hz，记录控制间隔与 ISR 溢出；`SAVE` 仅在待机停车执行并持标定锁，擦写期间保持四轮停车。
- [ACK 发出后 PC 读取失败] → 窗口保留 run_id 并查询，按当前任务状态显示和提供 STOP；默认 USB 连接下持续查询，断线后同会话重连查询。
- [RAM 结果被新任务替换] → 新提交前窗口提示导出，RESULT_CHANGED 保护跨页一致性。
- [历史 USB 行为回归不足] → 用模拟 DTR/RTS 电平、端口打开/关闭、USB 插拔与复位的主机回归及实板复测覆盖空/同/异 token、`calibrated` 自动加载与结果关联；默认 USB 连接流程为主路径，脱线为可选分支。

## Migration Plan

在 `project/firmware/src/serial/` 增加协议模块，按 01 的构建脚本在隔离树覆盖 UART 实现，接入固定生命周期线程，并转发 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 到 02 标定服务。先接模拟 motion/sampling 回读服务跑主机测试，再接 04/05。各阶段记录输入 hash 与构建证据，全部软件验证并经 DSH 复查后在 07 集中烧录最终综合镜像；回退时使用上一版综合产物与匹配标定 JSON。
