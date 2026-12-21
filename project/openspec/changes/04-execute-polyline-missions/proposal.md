# Proposal

## Why

03 已定义路线事务、EXECUTE 受理和 2 秒倒计时接口，02 已定义四轮控制、编码器里程计与 Flash 自动加载标定；下位机还需要把已提交折线逐段执行为停车、原地转向、直行、到点停稳，并在 RAM 内记录轨迹与结果摘要，才能在默认 USB 连接或可选脱线电池运行下完成路线并回读执行结果。

## What Changes

- 在 `route_car` 产品中新增折线任务执行器，由运动线程以 10 ms 周期推进 `idle → ready → countdown → running → completed / cancelled / fault` 状态机。
- 接收 03 的已提交路线与 EXECUTE 受理结果：受理 ACK 最终字节发出后按 MCU 单调时钟等待 2000 ms 再进入自主执行；重复 EXECUTE 保持首次 run_id 与截止时间；默认 USB 保持连接完成执行与回读，倒计时/运行期间拔出 USB 作为可选脱线验收。
- 按“停车 → 原地转向 → 转向后停稳 → 直行 → 到点停车”逐段执行 2–32 点路线，起点固定 `(0,0)`，初始朝向 `90000 mdeg`；相邻点距离至少 50 mm，直线速度 50–200 mm/s，转向速率 5000–30000 mdeg/s，转向角度容差 3000 mdeg；直行按沿程进度与横向误差判断，到点条件为终点距离 ≤20 mm 或已到/越过目标线且横向误差 ≤20 mm，越线横向误差 >20 mm 停车进入 `ENDPOINT_MISS`；停稳等待上限 2000 ms，超时进入 `SETTLE_TIMEOUT`。
- 计算每段单位方向、目标朝向、最短转角、沿程/横向误差、距离与理论耗时；实现段超时 `max(3000 ms, 理论段时长×3)` → `SEGMENT_TIMEOUT`、有轮速请求连续 500 ms 无对应计数 → `WHEEL_NO_COUNT`、控制周期超限连续 3 周期 → `CONTROL_OVERRUN` 停车，以及 STOP 转 `cancelled`；`CONTINUE` 仅适用于采样故障，轮速、控制与到点故障始终停车。
- 复位后任务回到 `idle`、路线/结果/会话清空，但标定由 02 启动自动加载 Flash 有效保存记录恢复，窗口无需重传标定即可重新上传路线并执行；任务进入 `fault` 后锁存并保持停车，成功 COMMIT 保持锁存，需 `CALIBRATE CLEAR_FAULT` 清除故障且 `CHECK` 返回 `calibrated=1` 或复位后才受理新 EXECUTE；`completed`/`cancelled` 终态下同路线更大 `run_id` 经窗口确认重新摆原点朝 +Y 后受理，新 run 清空上次结果并重置估计位姿；协议错误码与 fault 标识分开。
- 在 RAM 中保存最多 256 个轨迹点，采用递增间隔抽取并保留起点和最新点，结果附抽取间隔；按合同生成 `SUMMARY`（含状态、fault、到点数、记录数、截断、抽取间隔、UART/队列溢出、`max_control_interval_us`、标定版本）与 `TRACE`，向 03 提供大写 `kind` 的终态稳定分页数据源，运行中返回 BUSY，新任务替换返回 RESULT_CHANGED。
- 为 05 的采样协调保留到点停稳、`dwell_ms` 和采样完成/失败返回边界；无采样路点完成停留后直接进入下一段。
- 新增主机测试覆盖折线几何、状态机、倒计时、异常停车、故障锁存、轨迹压缩和结果数据源；实板验收覆盖直线、L 形和方形路线自主运行并停车。

## Capabilities

### New Capabilities

- `polyline-missions`: 折线任务状态机、停车转向直行执行、到点与超时判据、异常停车、轨迹记录和任务结果摘要。

### Modified Capabilities

- 无。

## Impact

- 依赖 02 `wheel-motion` 的四轮控制、编码器里程计、标定参数与标定故障状态，依赖 03 `serial-route-service` 的已提交路线、EXECUTE 倒计时与受理、STOP、状态和 RESULT 分页接口。
- 为 05 `waypoint-sampling` 提供到点停稳与 `dwell_ms` 协调点，为 06 `route-editor` 和 07 `integrated-mission-delivery` 提供状态、摘要与轨迹数据。
- 源码位于 `firmware/` 的 `route_car` 产品，测试位于 `tests/`，验证证据位于 `evidence/`；课程既有源码和固件产物保持不变。
