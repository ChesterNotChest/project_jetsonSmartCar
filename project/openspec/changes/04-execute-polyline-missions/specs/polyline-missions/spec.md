# Spec Delta

## Purpose

定义下位机对已提交折线路线执行停车、原地转向、直行与到点停稳的行为，覆盖 2 秒倒计时、状态转换、到点判据、异常停车、轨迹记录与结果摘要，为脱线自主运行和结果回读提供可验证契约。

## ADDED Requirements

### Requirement: 任务状态机与复位基线
任务执行器 SHALL 维护 `idle`、`ready`、`countdown`、`running`、`completed`、`cancelled`、`fault` 七种状态并仅在合法事件下转换；无故障锁存时，完整 COMMIT 成功进入 `ready` 并替换已提交路线，失败提交保留旧路线；`fault` 状态由 `CLEAR_FAULT`/`CHECK` 或复位解除；复位 SHALL 回到 `idle` 并清空 RAM 中路线、结果与会话，标定按 02 从 Flash 自动加载，四轮输出进入停车。

#### Scenario: 复位回到待机
- **WHEN** 控制器复位完成
- **THEN** 任务状态为 `idle`，已提交路线为空，摘要、采样与轨迹结果为空，四轮输出停车，STATUS 报告 `idle`；若 Flash 存在有效标定保存记录则自动加载使 `calibrated=1`，否则保持未校准

#### Scenario: 复位后使用自动加载标定重新执行
- **WHEN** 已完成 `CALIBRATE SAVE` 的控制器复位后重新连接，窗口上传路线并发送 EXECUTE
- **THEN** 启动自动加载使标定可用，窗口无需重新上传标定即可提交路线，EXECUTE 受理并进入 `ready`/`countdown` 流程

#### Scenario: 完整提交流程进入就绪
- **WHEN** BEGIN、POINT 与 COMMIT 全部成功完成
- **THEN** 任务状态由暂存流程进入 `ready`，已提交路线为本次 COMMIT 内容，上次结果被清空

#### Scenario: 失败提交保留旧路线
- **WHEN** 已处于 `ready` 后收到缺少点或 route_crc 错误的 COMMIT
- **THEN** 任务状态与已提交路线保持 `ready` 和旧路线，不启动新任务

### Requirement: EXECUTE 受理后的 2 秒倒计时
任务执行器 SHALL 在 EXECUTE 校验通过后进入 `countdown_pending_ack` 并保持四轮停车，在 03 发送线程完成受理 ACK 最终字节时记录 `ack_sent_tick`，以 MCU 单调时钟按 `deadline=ack_sent_tick+2000 ms` 推进倒计时；倒计时不依赖 USB 连接，默认 USB 保持连接可继续查询状态与结果，到期后自主进入 `running`；ACK 发送在 500 ms 期限内失败 SHALL 使任务转为 `fault`、fault=`TX_TIMEOUT` 并保持停车。

#### Scenario: 默认 USB 连接完成倒计时与执行
- **WHEN** 受理 ACK 最终字节发出后保持 USB 连接，2000 ms 倒计时到期
- **THEN** 状态由 `countdown` 进入 `running`，窗口持续通过 STATUS/RESULT 查询状态，完成后读取同一 run_id 结果

#### Scenario: 可选脱线倒计时期间拔线继续执行
- **WHEN** 可选脱线验收中受理 ACK 最终字节发出后 USB 拔出，2000 ms 倒计时尚未结束
- **THEN** 状态保持 `countdown`，到期自动进入 `running`，独立于串口指令；重连后 STATUS 返回按原 deadline 计算的剩余 countdown_ms 或当前执行状态

#### Scenario: ACK 发送失败停车
- **WHEN** EXECUTE 受理 ACK 在 500 ms 发送期限内失败
- **THEN** 任务进入 `fault`，fault=`TX_TIMEOUT`，四轮输出停车且不进入 `running`

### Requirement: 重复 EXECUTE 与运行期独占
同一 `(route_id, run_id)` 的重复 EXECUTE SHALL 返回首次 run_id、当前状态与剩余倒计时并保持首次截止时间，不重置倒计时或结果；任务处于 `countdown_pending_ack`、`countdown` 或 `running` 时 SHALL 拒绝 BEGIN、POINT、COMMIT 和标定运动并保持当前路线与执行不受影响。

#### Scenario: 倒计时重试保持首次截止时间
- **WHEN** `countdown_pending_ack` 或 `countdown` 期间同一 `(route_id, run_id)` 的 EXECUTE 重试到达
- **THEN** 响应返回同一 run_id、当前 `countdown` 与按首次 deadline 计算的剩余 `countdown_ms`，倒计时不重新开始

#### Scenario: 活动任务拒绝路线事务
- **WHEN** 任务处于 `countdown_pending_ack`、`countdown` 或 `running` 时收到 BEGIN、POINT、COMMIT 或标定运动请求
- **THEN** 请求被拒绝并返回 `BUSY`，当前已提交路线、run_id 与任务状态保持不变

### Requirement: 起点与逐段停车转向直行序
执行器 SHALL 以固定起点 `(0,0)`、初始朝向 `90000 mdeg` 和路线点序执行，对每一段依次完成停车、原地转向、转向后停稳、直行和到点停车；起点、每个中间路点与终点都先停车，终点完成 `dwell_ms` 与可选采样后进入 `completed`。

#### Scenario: 两点直线路线
- **WHEN** 已提交 `(0,0) → (0,800)` 两点路线并在倒计时结束后执行
- **THEN** 起点停车后按 `90000 mdeg` 直行至目标点，到点停车并停留后状态为 `completed`，到点数为 2

#### Scenario: L 形路线原地转向并停稳
- **WHEN** 已提交 `(0,0) → (0,800) → (800,800)` 路线并执行
- **THEN** 第一段朝向 `90000 mdeg` 直行到 `(0,800)` 停车，第二段原地转向到 `0 mdeg` 且角度误差进入 3000 mdeg 后先停车停稳再直行到 `(800,800)` 停车，终点完成后状态为 `completed`

#### Scenario: 终点停车先于完成
- **WHEN** 车辆到达最后一个路点
- **THEN** 四轮输出先进入停车并完成停稳与停留，随后任务状态才变为 `completed`

### Requirement: 段几何与单位约定
路线坐标与朝向采用整数毫米与整数毫度；执行器 SHALL 计算每段起点到终点的单位方向、沿程进度、横向误差、目标朝向与最短有符号转角；朝向以 +X 为 0、逆时针为正并归一化到 `[0,360000) mdeg`，转角归一化到 `[-180000,180000] mdeg`；转向与直行分别使用已提交路线的 `turn_rate_mdeg_s` 和 `speed_mm_s`。

#### Scenario: 朝向回绕取最短转角
- **WHEN** 当前朝向为 `350000 mdeg`，目标朝向为 `10000 mdeg`
- **THEN** 计算转角为 `+20000 mdeg`（逆时针），转向完成后朝向为 `10000 mdeg`

#### Scenario: 顺时针直角转向
- **WHEN** 当前朝向为 `90000 mdeg`，目标朝向为 `0 mdeg`
- **THEN** 计算转角为 `-90000 mdeg`，按路线转向速率的幅值原地顺时针转向

### Requirement: 到点判据与停稳采样协调
转向采用角度误差递减目标与限加速度，朝向误差不超过 3000 mdeg 后先停车停稳再直行；直行 SHALL 按段起点到终点的单位方向计算沿程进度与横向误差，满足终点距离 ≤20 mm，或已到/越过目标线且横向误差 ≤20 mm 时到点停车；已到/越过目标线且横向误差 >20 mm 时停车进入 `ENDPOINT_MISS`；到点后等待速度连续 200 ms 低于标定停稳阈值，停稳等待上限 2000 ms，超时进入 `SETTLE_TIMEOUT`；停稳后完成 `dwell_ms`，`sample=true` 时调用 05 采样至多 1000 ms。

#### Scenario: 沿程与目标线到点
- **WHEN** 直行后估计位置距目标点 15 mm，或已越过目标线且横向误差 12 mm
- **THEN** 到点判据满足，执行器输出停车并开始 200 ms 停稳计时

#### Scenario: 越过目标线横向超差
- **WHEN** 车辆已到或越过目标线且横向误差为 35 mm
- **THEN** 执行器停车并进入 `fault`，fault=`ENDPOINT_MISS`，记录到点数与轨迹

#### Scenario: 停稳超时
- **WHEN** 到点停车后 2000 ms 内轮速未连续 200 ms 低于停稳阈值
- **THEN** 任务进入 `fault`，fault=`SETTLE_TIMEOUT`

#### Scenario: 停稳与停留完成后采样
- **WHEN** 车辆在采样点停车，轮速低于停稳阈值持续 200 ms，随后 `dwell_ms` 为 1000 ms
- **THEN** 采样调用在 200 ms 停稳与 1000 ms 停留均结束后开始，采样期间保持停车

#### Scenario: 非采样点直接推进
- **WHEN** 路点 `sample=false` 且 `dwell_ms=0`
- **THEN** 满足停稳判据后路点索引推进，进入下一段的停车转向直行流程

### Requirement: 段超时与轮速故障
单段执行时间 SHALL 不超过 `max(3000 ms, 理论段时长×3)`，超时进入 `SEGMENT_TIMEOUT`；存在轮速请求且连续 500 ms 无对应编码器计数 SHALL 进入 `WHEEL_NO_COUNT`；两类故障均 SHALL 立即停车并进入 `fault`，摘要保留 fault、到点数与轨迹；`CONTINUE` 策略仅适用于采样故障。

#### Scenario: 段超时停车
- **WHEN** 某段执行时间超过 `max(3000 ms, 理论段时长×3)`
- **THEN** 四轮输出停车，状态进入 `fault`，fault=`SEGMENT_TIMEOUT`，摘要记录已到点数与轨迹

#### Scenario: 轮速请求无计数
- **WHEN** 某轮存在非零轮速请求且连续 500 ms 编码器增量为 0 且策略为 `CONTINUE`
- **THEN** 四轮输出停车，状态进入 `fault`，fault=`WHEEL_NO_COUNT`

### Requirement: 控制周期与过载保护
运动线程 SHALL 以 10 ms 初值周期并按实际单调时间 `dt` 推进控制与任务状态；控制周期超过 20 ms 连续 3 个周期 SHALL 进入 `CONTROL_OVERRUN` 并停车；任务摘要 SHALL 记录本次运行的最大控制间隔 `max_control_interval_us`；`CONTINUE` 策略仅适用于采样故障，控制过载始终停车并发 fault。

#### Scenario: 正常 dt 推进
- **WHEN** 运动线程以约 10 ms 周期运行并读取单调时钟
- **THEN** 控制计算使用实际 `elapsed dt`，最大控制间隔写入摘要且正常运行时不超过 20 ms

#### Scenario: 连续过载触发故障
- **WHEN** 运动线程连续 3 个控制周期均超过 20 ms 且策略为 `CONTINUE`
- **THEN** 状态进入 `fault`，fault=`CONTROL_OVERRUN`，四轮输出停车且最大控制间隔保留在摘要

### Requirement: 故障分类与锁存
协议错误码与任务 fault 标识 SHALL 使用独立字段与取值：错误码用于 `ERR` 响应，fault 用于终态、摘要与状态；任务进入 `fault` 后 SHALL 锁存故障、保持四轮停车并拒绝新 EXECUTE，直到 `CALIBRATE CLEAR_FAULT` 清除故障且 `CHECK` 返回 `calibrated=1`，或控制器复位；成功 COMMIT 保持故障锁存。

#### Scenario: 故障锁存后清除
- **WHEN** 任务因 `WHEEL_NO_COUNT` 或 `SETTLE_TIMEOUT` 进入 `fault`，随后收到新 COMMIT
- **THEN** 状态保持 `fault` 且新 EXECUTE 被拒绝，直到执行 `CLEAR_FAULT` 并 `CHECK` 通过后再次受理 EXECUTE

#### Scenario: 错误码与 fault 分离
- **WHEN** 运行中收到 RESULT 请求或处于故障锁存时收到 EXECUTE
- **THEN** 协议返回独立 `ERR` 错误码（`BUSY` 或 `FAULT`），任务摘要 fault 保留故障标识且不被错误码覆盖

### Requirement: STOP 取消与终态重启
STOP SHALL 在 `countdown` 或 `running` 期间立即停车并转为 `cancelled`，重复 STOP 返回同一取消结果；`completed`、`cancelled` 与 `fault` 终态 SHALL 保持四轮停车；`completed`/`cancelled` 终态下同路线更大 `run_id` 经窗口确认车辆已重新摆到原点并朝 +Y 后受理再次执行，新 run 受理时清空上次结果并重置估计位姿为 `(0,0,90000 mdeg)`；默认 USB 连接与可选脱线重连均通过同 run_id 关联结果。

#### Scenario: 倒计时期间 STOP
- **WHEN** 任务处于 `countdown` 且收到匹配当前 run_id 的 STOP
- **THEN** 四轮立即停车，状态转为 `cancelled`，原截止时间到达后不进入 `running`

#### Scenario: 终态同路线再次执行
- **WHEN** 任务处于 `completed` 或 `cancelled`，窗口确认车辆已重新摆到原点并朝 +Y，随后以同路线更大 run_id 发送 EXECUTE
- **THEN** 新 run 被受理，上次结果清空，估计位姿重置为 `(0,0,90000 mdeg)` 并启动 2000 ms 倒计时

### Requirement: 轨迹记录与递增间隔压缩
执行器 SHALL 在倒计时开始时记录起点估计位姿（timestamp_ms=0），进入 `running` 后以 100 ms 初始间隔记录估计位姿、朝向和相对倒计时开始的 `timestamp_ms`；轨迹容量为 256 点，满时保留起点、原最新点、按偶数索引抽稀其余点、将抽取间隔翻倍后追加当前最新点；终态 SHALL 追加最新位姿，结果携带当前 `trace_interval_ms`。

#### Scenario: 轨迹记录包含起点与最新点
- **WHEN** 任务从倒计时开始执行到终点并完成
- **THEN** 轨迹首点为起点 `(0,0,90000 mdeg)` 且 timestamp_ms=0，末点为终点最新估计位姿，轨迹点数不超过 256

#### Scenario: 轨迹满后抽稀翻倍
- **WHEN** 轨迹已满 256 点且到达下一次记录时刻
- **THEN** 保留原首点、原最新点与偶数索引点，抽取间隔由 100 ms 变为 200 ms，并追加当前最新位姿，总点数不超过 256

### Requirement: 结果摘要与分页数据源
任务结果 SHALL 按合同提供 `SUMMARY`（1 条）与 `TRACE`（0–256 条）；`SUMMARY` 字段依次为 `state`、`fault`、`reached_count`、`sample_count`、`trace_count`、`records_truncated`、`trace_interval_ms`、`rx_overflow`、`tx_dropped`、`max_control_interval_us`、`calibration_version`；`TRACE` 字段为 `timestamp_ms`、`x_mm`、`y_mm`、`heading_mdeg`；`kind` 使用大写 `SUMMARY`/`SAMPLES`/`TRACE`，limit 1–8；运行中 RESULT 由 03 返回 `BUSY`；终态结果稳定分页，新任务受理、成功 COMMIT 或复位替换结果时递增 `result_version` 供 03 返回 `RESULT_CHANGED`，每页限定同一 run_id。

#### Scenario: 完成结果摘要
- **WHEN** 路线执行到终点并进入 `completed`
- **THEN** `SUMMARY` 记录 1 条且字段顺序与合同一致，`state=completed`，`fault=NONE`，`reached_count` 等于计划点数，`calibration_version` 等于本次上传标定版本

#### Scenario: 轨迹分页稳定返回
- **WHEN** 终态下 RESULT 请求当前 run_id 的 `kind=TRACE`，offset=0 且 limit=8
- **THEN** 返回按时间递增的前 8 条轨迹记录，末帧携带 END、next_offset 与 total，重复读取同一页得到相同记录

#### Scenario: 运行中与替换后分页
- **WHEN** 运行中请求 RESULT，或终态分页期间新任务受理/新 COMMIT 替换结果
- **THEN** 运行中返回 `BUSY`；终态分页遇替换返回 `RESULT_CHANGED`，重新 STATUS 后按新 run 结果分页

#### Scenario: 成功提交清空旧结果
- **WHEN** 存在已完成任务的摘要与轨迹，随后新的 COMMIT 成功
- **THEN** 上一次结果的摘要、采样与轨迹被清空，`result_version` 递增，结果数据源返回无结果状态
