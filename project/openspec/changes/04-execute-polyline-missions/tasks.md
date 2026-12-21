# Tasks

## 1. 任务核心与几何软件

- [x] 1.1 在 `firmware/src/mission/polyline_mission.{c,h}` 建立状态机骨架与 02 轮运动、03 串口、05 采样的适配接口；用 `tests/missions/test_mission.c` 验证 `idle/ready/countdown/running/completed/cancelled/fault` 合法与非法转换、复位清空、COMMIT 成功清空旧结果及失败保留旧路线。
- [x] 1.2 实现段几何与预计算：使用标准 `sqrt`/`atan2` 计算距离、目标朝向、最短转角、单位方向、沿程与横向误差，朝向归一化 `[0,360000)`、转角归一化 `[-180000,180000]`、理论段时长与超时上限；用主机测试对照双精度参考覆盖四象限、坐标轴、负坐标、45°、`350000→10000`、`90000→0` 与 31 段上限，验证误差 ≤1 mm 与 ≤1 mdeg。
- [x] 1.3 实现 `firmware/src/mission/result_store.{c,h}` 的 `SUMMARY`/`TRACE` 字段、256 点轨迹、递增间隔压缩、结果版本与分页快照接口；用主机测试注入 600 个虚拟位姿验证点数 ≤256、首点 `(0,0,90000)` 且 timestamp_ms=0、原最新点与当前最新点保留、间隔 100→200→400 ms、终态末点及版本递增，并验证大写 `kind`、limit 1–8 分页、运行中 `BUSY` 与终态替换返回 `RESULT_CHANGED`。
- [x] 1.4 实现 03 受理交接、倒计时与终态重启：`countdown_pending_ack` 保持停车、ACK 完成提交 `ack_sent_tick` 并计算 `deadline=ack_sent_tick+2000 ms`、ACK 失败转 `TX_TIMEOUT`、STOP 在 pending_ack/countdown/running 生效；`completed`/`cancelled` 终态接受同路线更大 run_id 并清空结果、重置估计位姿为 `(0,0,90000 mdeg)`；用虚拟时钟测试 1999/2000 ms 边界、tick 回绕、重复 EXECUTE 保持首次 deadline、pending_ack 停车与 STOP 清除待启动。
- [x] 1.5 实现 `running` 子阶段 `ARRIVE_STOP → DWELL → SAMPLE → TURN → TURN_SETTLE → DRIVE`、沿程/目标线/20 mm 横向到点判据、3000 mdeg 转向判据、`ENDPOINT_MISS`、2000 ms 停稳上限 `SETTLE_TIMEOUT`、起点/终点处理、200 ms 低轮速、`dwell_ms` 与到点数递增；用主机测试运行 2 点直线、L 形与方形路线，验证转向后先停稳再直行、越线横向超差与停稳超时故障、停留采样次序与 `completed` 时刻。
- [x] 1.6 实现任务级故障处理：段超时 `max(3000 ms, 理论段时长×3)` → `SEGMENT_TIMEOUT`、到点越线超差 → `ENDPOINT_MISS`、停稳超时 → `SETTLE_TIMEOUT`、采样 STOP 策略故障 `SAMPLE_TIMEOUT/SAMPLE_INVALID/SAMPLE_CAPACITY`，并接入 02 `motion_get_wheel_state`/`motion_get_dt_stats` 报告的 `WHEEL_NO_COUNT`、`CONTROL_OVERRUN` 与 `max_control_interval_us`；用虚拟时钟、02 故障注入与迟到采样注入测试验证立即停车、fault 锁存、`CONTINUE` 仅作用于采样故障、已处理点数保留、最大控制间隔写入摘要与迟到结果丢弃。
- [x] 1.7 向 `tests/protocol/fixtures/` 提供 `SUMMARY`/`TRACE` 字段定义及固定测试向量，覆盖合同字段顺序、NONE 空 fault、`max_control_interval_us`、符号/单位、截断标志与 8 条分页；用 C 编码与 Python 解析测试验证两端字段一致，并将结果保存到 `evidence/host/missions/`。
- [x] 1.8 在任务状态机复位与重启路径接入 02 的启动自动加载标定状态：复位清空路线/结果/会话并保持停车，状态仍为 idle；有效保存标定时 `calibrated=1` 允许上传路线后 EXECUTE，无有效记录时拒绝 EXECUTE；用主机测试覆盖复位前后任务状态、`calibrated` 变化、重新上传路线执行与故障锁存解除，保存结果到 `evidence/host/missions/`。

## 2. 集成与构建软件

- [x] 2.1 将 `polyline_mission` 与 `result_store` 接入 02 的 `firmware/src/motion/motion_control.{c,h}` 与 01 构建入口，更新 `firmware/src/platform/route_car_resources.h` 中任务/结果相关条目，使用 `motion_cmd_straight`、`motion_cmd_turn`、`motion_cmd_stop`、`motion_get_pose`、`motion_get_wheel_state`、`motion_get_calibration_summary` 与 `motion_get_dt_stats`；交叉编译 `route_car` 验证退出码 0、ELF 含任务入口符号、MAP 记录 04+05 静态占用并与资源表预算一致（含 4096 字节采样线程栈）且任务路径无动态堆分配。
- [x] 2.2 接入 03 的路线/STATUS/RESULT 接口与 05 采样消息，完成主机模拟集成测试：模拟串口、虚拟时钟、虚拟轮运动与虚拟采样覆盖默认 USB 保持连接下 COMMIT→EXECUTE→ACK→2000 ms 倒计时→执行→结果回读，以及可选脱线分支拔线→重连同 run_id 摘要/轨迹、复位后自动加载标定、ACK 丢失、重复执行、STOP 与历史 USB 重连回归；测试报告写入 `evidence/host/missions/`。
- [x] 2.3 编写 `firmware/src/mission/README.md`，列明任务状态机、故障码、摘要与轨迹字段、与 02/03/05 的接口调用和回退方式；按文档示例命令运行主机测试并验证字段表与 `tests/protocol/fixtures/` 一致。

## 3. 主机与交叉编译验证

- [x] 3.1 运行完整主机测试套件并将命令、退出码、用例计数与日志保存到 `evidence/host/missions/`；验证状态机、几何、倒计时、故障、轨迹压缩、分页与摘要测试全部通过且可重复执行。
- [x] 3.2 检查 `route_car` 综合构建产物的堆边界 `__heap_start..__heap_end`、USART1 RX、编码器 EXINT 强向量与任务结果缓冲占用；将退出码、MAP/堆边界和资源表保存到 `evidence/build/`，验证 32 点路线、256 点轨迹与 128 条采样在 96 KiB RAM 与链接堆边界内。

## 4. 实板任务

- [ ] 4.1 在集中烧录最终综合镜像且已完成 02 架空标定 `SAVE`、复位自动加载验证的实板上验证倒计时与执行启动：默认保持 USB 连接完成 2 秒倒计时、路线执行与结果回读；可选脱线验收中在 EXECUTE ACK 后 2 秒倒计时内拔掉 USB，车辆按原 deadline 启动并重连同 run_id；重复 EXECUTE 保持同一 run_id 与剩余倒计时，STOP 在倒计时和运行中均停车；用串口/窗口记录、时间戳与 Agent Log CLI session 索引验证，保存到 `evidence/hardware/missions/`。
- [ ] 4.2 在约 2×2 米场地实板执行直线、L 形与方形路线，按顺序核对每段停车→原地转向→直行→到点停车的轮速与电机输出，记录每段到点、终点停车、估计位姿、耗时与尺量偏差，并验证 RESULT 分页可读取同 run_id 摘要与轨迹；记录保存到 `evidence/hardware/missions/`。
- [ ] 4.3 实板注入段超时、到点越线横向超差、停稳超时、编码器无计数、控制周期过载与采样 STOP 策略故障（编码器无计数与控制过载按 02 的故障注入与恢复流程执行），验证四轮停车、fault 标识（`SEGMENT_TIMEOUT`/`ENDPOINT_MISS`/`SETTLE_TIMEOUT`/`WHEEL_NO_COUNT`/`CONTROL_OVERRUN`/`SAMPLE_*`）、故障锁存、`CLEAR_FAULT` 与 `CHECK` 通过后重新 EXECUTE、`CONTINUE` 仅继续采样故障；同时量测正常运行 `max_control_interval_us` 与段精度，将故障注入步骤、日志和测量数据保存到 `evidence/hardware/missions/`。
- [ ] 4.4 在实板执行复位与重复任务序列，验证复位后状态 `idle`、路线/结果清空、四轮停车、Flash 标定自动加载使窗口无需重传标定即可重新执行，以及 `completed`/`cancelled` 终态下同路线更大 run_id 经窗口确认重新摆原点朝 +Y 后再次执行成功并清空上次结果与重置估计位姿；记录结果缓冲、堆/线程/队列余量、历史 USB 回归与关键日志行索引到 `evidence/hardware/missions/`。
