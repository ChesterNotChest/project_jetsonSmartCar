# route_car 任务与结果模块（change 03/04）

`firmware/src/mission/` 保存路线事务数据、任务状态机、结果槽与轨迹抽取；`serial/route_service.*` 处理 v1 串口行帧、会话、幂等缓存、倒计时确认与结果分页。公共集成边界见 `project/docs/service-integration.md`。

## 1. 状态机与运行顺序

顶层状态：`idle → ready → countdown → running → completed / cancelled / fault`。

- `idle`：上电或复位后无已提交路线；`route_id=0`、`run_id=0`、`point_index=-1`。
- `ready`：`COMMIT` 全量校验与路线 CRC 通过并原子替换活动路线；清空旧结果，保留 `route_id` 高水位；故障锁存时保持 `fault`。
- `countdown`：`EXECUTE` 受理后先进入 `countdown_pending_ack` 并保持四轮停车，`STATUS` 报告 `countdown_ms=2000`。TX 线程发送 `OK|EXECUTE` 最终字节完成后调用 `mission_notify_ack_sent(run_id, now_ms)`，以 `now_ms+2000` 为截止；500 ms 未完成或发送失败调用 `mission_notify_ack_failed` 进入 `fault=TX_TIMEOUT`。
- `running` 子阶段：`ARRIVE_STOP → DWELL → SAMPLE → TURN → TURN_SETTLE → DRIVE → 下一路点 ARRIVE_STOP`。起点同样执行 `ARRIVE_STOP → DWELL → SAMPLE`；终点完成 `ARRIVE_STOP + DWELL + SAMPLE` 后进入 `completed`。
- `cancelled`：`STOP` 在 `countdown_pending_ack`、`countdown`、`running` 生效，运动线程清除待启动并保持停车；重复 STOP 与终态 STOP 保持原终态。
- `fault`：故障锁存并保持停车；`CLEAR_FAULT` 清除锁存，`CHECK` 返回 `calibrated=1` 后恢复执行许可；`COMMIT` 保留锁存。

`mission_step(now_ms)` 每个 10 ms 运动周期执行：同步路线提交事件 → 应用 STOP 原子标记 → 处理 `serial_cmd_q` 命令（路线提交、EXECUTE、标定持久化）→ 处理外部故障（ACK 超时）→ 检查运动故障与控制间隔 → 推进倒计时/子阶段并写轨迹/结果。

## 2. 几何、阈值与子阶段

- 路线 2–32 点，起点固定 `(0,0)`，相邻点距离 ≥50 mm，速度 50–200 mm/s，转向速率 5000–30000 mdeg/s，`dwell_ms` 0–10000，策略 `CONTINUE`/`STOP`。
- 每段使用 `sqrtf/atan2f` 计算距离（最近毫米）、目标朝向（归一化 `[0,360000)`）、最短转角（`[-180000,180000]`）、理论时长 `ceil(|turn|*1000/turn_rate)+ceil(dist*1000/speed)` 与超时 `max(3000, 3*theory)`。
- `TURN`：按角度误差递减目标与限加速度（约 50 ms 达最大速率）命令 `motion_cmd_turn()`；误差 ≤3000 mdeg 时命令停车并进入 `TURN_SETTLE`。
- `TURN_SETTLE`/`ARRIVE_STOP`：轮速绝对值连续 200 ms 低于标定停稳阈值视为停稳，等待上限 2000 ms；超时 `SETTLE_TIMEOUT`。
- `DRIVE`：命令 `motion_cmd_straight(speed, target_heading)`；以段起点/终点单位向量计算沿程与横向误差。终点距离 ≤20 mm，或沿程 ≥段长且横向误差 ≤20 mm 时到点停车；沿程 ≥段长且横向误差 >20 mm 时立即停车并进入 `ENDPOINT_MISS`。
- 到点后按 `dwell_ms` 停留，`sample=1` 且采样缓冲未满时投递 `sampling_job_t`（48 B），1000 ms 预算内接收匹配 `run_id/point_index/job_seq` 的结果；迟到、旧任务或不匹配结果丢弃。预算到期生成 TIMEOUT 记录；记录满 128 条时设 `records_truncated=true` 并报告 `SAMPLE_CAPACITY`。
- `CONTINUE` 仅作用于采样故障；`SEGMENT_TIMEOUT`、`ENDPOINT_MISS`、`SETTLE_TIMEOUT`、`WHEEL_NO_COUNT`、`CONTROL_OVERRUN` 始终停车并进入 `fault`。同周期优先保留轮/控制故障，其次运动超时/端点，再采样故障。

## 3. 故障与摘要

故障码：`NONE`、`TX_TIMEOUT`、`WHEEL_NO_COUNT`、`CONTROL_OVERRUN`、`SEGMENT_TIMEOUT`、`SETTLE_TIMEOUT`、`ENDPOINT_MISS`、`SAMPLE_TIMEOUT`、`SAMPLE_INVALID`、`SAMPLE_CAPACITY`。

`result_store` 保存一条摘要、最多 128 条 36 字节采样记录与最多 256 条 16 字节轨迹记录：

- `SUMMARY` 字段顺序：`state,fault,reached_count,sample_count,trace_count,records_truncated,trace_interval_ms,rx_overflow,tx_dropped,max_control_interval_us,calibration_version`。
- `SAMPLES` 字段顺序：`point_index,timestamp_ms,x_mm,y_mm,heading_mdeg,gas_adc,gas_permille,gas_quality,pm_adc,pm_course_milli,pm_quality`；无效值 -1，质量 `OK/TIMEOUT/INVALID`，`flags=0x0A` 表示课程公式与未现场标定。
- `TRACE` 字段顺序：`timestamp_ms,x_mm,y_mm,heading_mdeg`。
- 时间戳相对 `ack_sent_tick`（倒计时开始）；起点记录为 `timestamp_ms=0,(0,0,90000)`。运行期每 100 ms 记录；256 点满时保留首点、原最新点、偶数索引点并追加当前点，`trace_interval_ms` 翻倍（100→200→400→800 ms）。终态更新/追加末点等于终态估计位姿。
- `result_version` 在写入、抽稀、清空、终态更新时递增；协议层据此识别分页期间结果替换并返回 `RESULT_CHANGED`。

## 4. 路线事务与串口服务

- `route_store` 维护暂存与活动两份固定路线；`BEGIN` 创建暂存，`POINT` 支持乱序与相同内容重传，冲突点报错；`COMMIT` 校验点位完整、范围、起点、段长、CRC 后原子交换。暂存 30 s 无有效更新自动释放；失败 COMMIT 保留旧路线与旧结果。
- 会话：`OPEN` 绑定 token，`STATUS` 支持全零 session 查询当前 token；`STATUS/RESULT` 每次读取当前快照；最近 8 个有副作用请求保存输入/响应实现幂等与冲突检测。
- `EXECUTE` 校验活动路线、标定、故障与忙状态；`STOP` 通过原子标记在下一运动周期生效；`RESULT` 终态分页支持 `SUMMARY/SAMPLES/TRACE`，每页 1–8 条并校验 run_id 与版本。
- `CALIBRATE` 分发：`GET/DIAG/STOP` 任意状态受理；`SAVE/LOAD/DEFAULTS` 经 `serial_cmd_q` 在运动线程执行持久化并校验 idle/ready 与停车前置条件，执行期间通过状态/请求高水位与 `persist_busy` 阻止路线、任务启动和标定修改，`STATUS/OPEN/RESULT/STOP` 与 `GET/DIAG/STOP` 保持可用；`DIAG` 严格要求无参数。`STOP` 响应使用专用单槽优先缓冲，先于饱和的控制/deferred/遥测发送，相同请求重试返回缓存响应并保持优先，槽占用时后续 STOP 响应留在 pending-stop 槽内重试。运动线程持久化与 RX 线程标准标定动作共用 `route_car_calibration_mutex()` 串行化，Flash 等待不持有中断锁。其它 `SET_*`/`CHECK`/`CLEAR_FAULT`/测试动作按 busy/fault 规则转发 `calibration_command`。`CLEAR_FAULT` 与 `CHECK` 同步任务故障锁存恢复逻辑。
- 采样取消：`mission_hal_sample_cancel(run_id, job_seq)` 转发 `sampling_cancel()`；STOP/取消/故障终止、`worker_finish_run`、采样预算到期、路线提交与新 run 替换等路径在存在未完成采样 job 时调用，取消未完成 job 由采样线程恢复 PC8；结果仍以 `run_id/point_index/job_seq` 与 1000 ms 预算过滤迟到结果。
- 串口命令队列计数：`mission_hal_command_post` 在 `osMessageQueuePut` 前原子预占 `s_cmd_outstanding`，失败回滚；consumer 在 Put 期间预占无虚高，保持 16 项容量。
- 会话边界：`request` 在当前上电期间唯一，零 session `STATUS` 与已绑定 `STATUS` 一样占用请求号并推进全局高水位；`STATUS` 只读查询允许同号重试获取当前快照，但与已缓存其他副作用请求同号时返回 `REQUEST_CONFLICT`（`STATUS 1` 后 `OPEN 1` 冲突、`OPEN 2` 成功）；其他 token 的 `OPEN` 在修改高水位/缓存前返回 `SESSION_BUSY`，错误响应回显请求 session token。

## 5. 构建与测试

- 固件源文件已列于 `project/docs/service-integration.md` 第 1 节。
- 主机测试（真实核心 + 虚拟时钟/运动/采样/UART/队列）：

```bash
cd project/tests/protocol
bash run_tests.sh
cd ../missions
bash run_tests.sh
```

测试覆盖：CRC 与状态帧向量、分包/粘包/CRLF/坏 CRC/超长/半帧超时、会话重连与 token 查询、零 session STATUS 占用请求号并推进高水位（STATUS 1 后 OPEN 1 冲突/OPEN 2 通过）、同号只读 STATUS 重试、外部 token OPEN 不污染活动会话且回显请求 token、请求去重/冲突/淘汰、路线事务与 30 s 过期、EXECUTE 1999/2000 ms 边界与 tick 回绕、ACK 最终字节与 500 ms 失败、STOP pending/countdown/running/终态与优先级、RESULT 分页/版本/替换、标定持久化动作分发/参数校验/忙状态、持久化期间并发 SAVE+EXECUTE 与路线/标定修改阻断及只读查询/STOP 可用性、STOP 响应在 8 项控制队列与 4 项 deferred 饱和时的动作立即生效/响应优先/同请求缓存重试/完成计时、固件适配层命令队列预占/回滚与 Put 期间 consumer 交错、sampling_cancel 包装与 STOP/超时/故障/新 run 路径取消、下一 job 不被旧 job 占用、固件适配层校准互斥锁获取/释放、直线/L/四边形路线、停稳/停留/采样次序、采样超时/无效/容量与策略、段超时/端点偏差/停稳超时/轮速无计数/控制过载与故障锁存恢复、轨迹压缩与摘要。
