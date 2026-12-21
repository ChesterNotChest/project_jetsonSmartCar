# Design

## Context

见 `proposal.md`。本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md` 和 `03-add-serial-route-service/design.md` 为输入，实现依赖 02 的四轮控制、编码器里程计和标定参数，依赖 03 的路线事务、`countdown_pending_ack`/`ack_sent_tick`、STOP 通道和结果分页。项目内路径相对 `project/`，课程来源路径相对仓库根。

- 产品与产物：`route_car` 单一 OpenHarmony 4.1 / LiteOS-M 产品，由 01 的 `firmware/` 构建入口和 `firmware/scripts/` 脚本生成 `dist/firmware/route_car.{bin,elf,hex,map}` 与 manifest，构建检查进入 `evidence/build/`。
- 执行载体：01 建立固定线程/队列/锁资源，02 的运动线程以 10 ms 初值周期读取编码器增量、推进四轮速度环、更新编码器估计位姿、测量最大控制间隔与过载状态并持有全部电机输出，同时检测 `WHEEL_NO_COUNT`。本 change 的任务状态机在 02 运动线程内按周期推进。
- 串口边界：03 的 `firmware/src/serial/` 负责行帧、CRC、会话、请求去重与有界 TX 队列；`firmware/src/mission/route_store.*` 保存活动路线。EXECUTE 校验通过后运动线程进入 `countdown_pending_ack` 并保持停车，03 发送线程完成 ACK 最终字节时提交 `ack_sent_tick`，运动线程以 `deadline=ack_sent_tick+2000 ms` 推进倒计时；ACK 发送失败转 `TX_TIMEOUT`。STOP 使用 03 的原子待处理标记，在下一运动周期边界应用。
- 课程来源：`exp_2/task4/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.{c,h}` 的 TMR2/4/9 与 AM2857 停止语义，`exp_2/task4/runfix/RUN_FIX_REPORT.md` 与 `motor_oen_fix.patch` 的 CCTRL 通道校验，`exp_2/task4/src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/` 的 EXINT 编码器与 `int32_t` 计数，`exp_3/task8/src/` 的 CMSIS-RTOS2 固定队列/锁/线程模式；平台堆边界与 USART1 RX 由 01/02/03 落入 `route_car`。

## Goals / Non-Goals

**Goals:**

- 在运动线程内实现 `idle → ready → countdown → running → completed / cancelled / fault` 状态机，按实际单调时间 `dt` 推进控制，保存 `max_control_interval_us`。
- 以整数毫米/毫度完成停点、最短转向、直行到点、到点停稳、`dwell_ms` 与 05 采样协调；执行 2–32 点折线和 20 mm/3000 mdeg 内部阈值。
- 按合同实现段超时、轮速无计数、连续 3 周期控制过载、STOP 与采样 STOP 策略的停车/故障路径。
- 在固定 RAM 中实现 256 点轨迹递增间隔抽取、摘要字段和供 03 分页读取的 `result_version` 快照接口；运行期不动态分配内存。
- 主机侧以虚拟时钟、虚拟轮运动和虚拟采样服务覆盖全部状态转换与边界，实板完成直线、L 形和方形路线自主运行与停车。

**Non-Goals:**

- 03 负责串口分帧、CRC、会话、请求去重、TX 队列和 RESULT 帧编码。
- 01/02 负责电机 PWM、轮位与方向标定、速度环、编码器和标定命令。
- 05 负责 ADC2 驱动、传感器时序和采样线程，采样结果由运动线程写入统一结果槽。
- 06 负责窗口和本地文件，07 负责综合打包与实板验收。
- 路线、结果与会话驻 RAM，复位进入 idle 并停车；标定由 02 从 Flash 自动加载，课程源码与历史固件保持原样。

## Decisions

### 1. 模块边界与协作接口

- `firmware/src/mission/polyline_mission.{c,h}`：任务状态机、段几何预计算、子阶段调度、故障监控、轨迹记录与摘要生成；主机测试用虚拟时钟、虚拟轮运动与虚拟采样接口直接编译该核心。
- `firmware/src/mission/result_store.{c,h}`：统一 RAM 结果槽，保存 1 条摘要、128 条采样记录（结构由 05 定义并共用）、256 条轨迹记录与 `result_version`。运动线程为唯一写入者；05 采样结果经运动线程消息队列写入；03 通过快照接口分页读取。
- 03 与 04 的消息交接：使用 01 资源表的 `serial_cmd_q`（16 × 32 字节）与静态锁在串口/运动线程间传递事件；03 在 COMMIT 成功后投递路线已提交事件，运动线程清空旧结果、递增版本、从活动路线预计算段表，无故障锁存时进入 `ready`，故障锁存时保持 `fault` 并在 `CLEAR_FAULT`/`CHECK` 通过后恢复 `ready`；EXECUTE 投递受理请求，运动线程校验 `ready` 与标定可用后进入 `countdown_pending_ack` 并返回受理快照；03 发送线程在 ACK 最终字节发出时写入 `ack_sent_tick` 并通知运动线程，发送失败时通知 `TX_TIMEOUT`。重复 EXECUTE 由 03 去重并读取当前快照；STOP 由 03 置原子标志，运动线程在下一 10 ms 周期应用。
- 02 接口边界：`firmware/src/motion/motion_control.{c,h}` 在运动线程每周期先读取并清零四轮编码器增量、更新实际 `dt` 与估计位姿，再调用任务周期函数；任务调用 `motion_cmd_straight(speed_mm_s, target_heading_mdeg)`、`motion_cmd_turn(turn_rate_mdeg_s)`、`motion_cmd_stop()` 设置目标，读取 `motion_get_pose()`、`motion_get_wheel_state()`、`motion_get_calibration_summary()`（`calibrated`、`calibration_version`、停稳阈值、最大轮速、转向系数）与 `motion_get_dt_stats()`（最大控制间隔与连续过载状态），并读取标定故障 `WHEEL_NO_COUNT`/`CONTROL_OVERRUN`；新 run 受理时通过 02 位姿重置接口重置估计位姿。任务模块通过 02 接口设置目标，PWM 输出、编码器计数与控制周期监测由 02 负责。
- 05 接口边界：任务在采样点通过 `sample_job_q`（4 × 48 字节）投递 `{run_id, point_index, job_seq, timestamp_ms, x_mm, y_mm, heading_mdeg}` 任务消息；采样线程完成后经 `sample_result_q`（4 × 48 字节）返回 `{run_id, point_index, job_seq, gas_adc, gas_permille, gas_quality, pm_adc, pm_course_milli, pm_quality, fault_token}`；运动线程接受匹配当前 run_id、point_index、job_seq 且在 1000 ms 预算内的结果，取消或超时后的迟到结果丢弃。
- 结果读取：`result_store` 提供 `describe`、`read_summary`、`read_trace_page`、`read_sample_page` 与 `version` 接口；03 每页复制至多 8 条记录（≤320 字节）并校验读取前后版本，版本变化返回 `RESULT_CHANGED`。

### 2. 段几何与单位运算

- 路线在 COMMIT 成功时由运动线程从 03 的活动路线快照复制必要字段：`route_id`、`route_crc`、点数、`speed_mm_s`、`turn_rate_mdeg_s`、`policy`、32 点坐标与 `sample`/`dwell_ms`；运行期间活动路线不可修改。
- 最多 31 段，每段预计算 `distance_mm`、单位方向、`target_heading_mdeg`、`planned_turn_mdeg`、`theory_ms`。几何使用标准 math.h 的 `sqrt`/`atan2`，距离平方以 64 位中间量求得；距离取最近毫米，朝向取最近毫度并归一化到 `[0,360000)`，最短转角归一化到 `[-180000,180000]`。主机参考测试验证毫米和毫度精度。
- 理论段时长 `theory_ms = ceil(|planned_turn_mdeg|×1000/turn_rate_mdeg_s) + ceil(distance_mm×1000/speed_mm_s)`；段超时上限 `max(3000, 3×theory_ms)` 用 64 位计算并饱和到 `uint32`。停稳、`dwell_ms` 与采样耗时单独计时，不计入段超时。
- 第一段目标朝向按 `(0,0)→p1` 计算，后续段按 `p_i→p_{i+1}` 计算；转向起点取当前编码器估计朝向，转角按最短方向回绕。直行期间目标朝向为段目标朝向，02 速度环保持四轮速度与航向；直行按段起点到终点的单位方向计算沿程进度与横向误差，到点判据为终点距离 ≤20 mm，或已到/越过目标线且横向误差 ≤20 mm；越线且横向误差 >20 mm 进入 `ENDPOINT_MISS`。

### 3. 状态机与运行子阶段

- 顶层状态按合同：`idle`、`ready`、`countdown`（内部子状态 `countdown_pending_ack` 与 `countdown`）、`running`、`completed`、`cancelled`、`fault`。对外 STATUS 在 ACK 未发出时报告 `countdown` 与 `countdown_ms=2000`，运动输出保持停车；ACK 发出后按 `deadline=ack_sent_tick+2000 ms` 计算剩余时间，到截止时间进入 `running`。
- `running` 子阶段顺序：`ARRIVE_STOP` → `DWELL` → `SAMPLE` → `TURN` → `TURN_SETTLE` → `DRIVE` → 下一路点 `ARRIVE_STOP`。到终点路点完成 `ARRIVE_STOP`、`DWELL`、`SAMPLE` 后保持停车并进入 `completed`。
- `ARRIVE_STOP`：四轮目标速度置 0，等待 02 估计线速度连续 200 ms 低于标定停稳阈值；`DWELL` 从停稳满足时刻起等待 `dwell_ms`；`SAMPLE` 在 `sample=true` 时启动 05 采样并等待结果或 1000 ms；`sample=false` 跳过 `SAMPLE`。起点在 `countdown` 到期进入 `running` 后同样走 `ARRIVE_STOP → DWELL → SAMPLE`，随后进入第一段 `TURN`。
- `TURN`：进入时启动本段计时器，按角度误差递减目标与限加速度命令原地转向（线速度 0，转向速率幅值受路线 `turn_rate_mdeg_s` 约束）；当朝向误差幅值 ≤3000 mdeg 时命令转向速率 0 并进入 `TURN_SETTLE`，等待速度停稳后进入 `DRIVE`。
- `DRIVE`：命令前进速度与段目标朝向保持，使用限加速度斜坡，按剩余沿程距离和实测减速度提前降低目标速度；按段起点到终点的单位方向计算沿程进度与横向误差。满足终点距离 ≤20 mm，或已到/越过目标线且横向误差 ≤20 mm 时命令速度 0 进入下一路点 `ARRIVE_STOP`；已到/越过目标线且横向误差 >20 mm 时停车并转 `fault=ENDPOINT_MISS`。
- `ARRIVE_STOP` 与 `TURN_SETTLE` 均按四轮速度幅值确认连续 200 ms 停稳，上限 2000 ms；超时停车并转 `fault=SETTLE_TIMEOUT`。停稳后的目标偏差再次记录，保留滑行超调测量值。
- 到点数在路点完成 `ARRIVE_STOP + DWELL + SAMPLE` 处理后递增；`completed` 时等于计划点数，`fault`/`cancelled` 时保留已处理路点数。`point_index` 始终为当前路点序号，空任务为 -1。

### 4. 故障、过载与 STOP 处理

- `SEGMENT_TIMEOUT`：`TURN` 与 `DRIVE` 合计耗时超过 `max(3000, 3×theory_ms)`，立即停车并转 `fault`。
- `WHEEL_NO_COUNT`：02 的 `motion_control` 在任一轮收到非零速度请求且连续 500 ms 编码器增量为 0 时停车并报告 `WHEEL_NO_COUNT`；任务模块通过 `motion_get_wheel_state()` 与故障状态在周期边界读取，立即进入 `fault` 并保存已处理点数与轨迹。
- `CONTROL_OVERRUN`：02 的 `motion_control` 以单调时钟测量相邻周期实际 `dt`，连续 3 个周期超过 20 ms 时停车并报告 `CONTROL_OVERRUN`；任务模块读取故障状态转 `fault`，并把 `motion_get_dt_stats()` 的本次 run `max_control_interval_us` 写入摘要。
- `TX_TIMEOUT`：由 03 的 500 ms ACK 发送失败事件触发，任务从 `countdown_pending_ack` 转 `fault` 并保持停车。
- 采样策略故障：05 返回 `SAMPLE_TIMEOUT`、`SAMPLE_INVALID` 或 `SAMPLE_CAPACITY` 且策略为 `STOP` 时，运动线程停车并转 `fault`；策略为 `CONTINUE` 时记录质量或截断状态后继续；`CONTINUE` 仅适用于采样故障，`SEGMENT_TIMEOUT`、`ENDPOINT_MISS`、`SETTLE_TIMEOUT`、`WHEEL_NO_COUNT`、`CONTROL_OVERRUN` 始终停车并转 `fault`。
- 故障锁存：任务进入 `fault` 后锁存故障并保持停车，拒绝新 EXECUTE；成功 COMMIT 保持锁存，必须执行 `CALIBRATE CLEAR_FAULT` 清除故障且 `CHECK` 返回 `calibrated=1`，或复位后才重新受理 EXECUTE；协议错误码与 fault 标识分属 `ERR` 响应和状态/摘要字段。
- 终态与重启：`completed`/`cancelled` 终态下同路线更大 `run_id` 经窗口确认车辆重新摆到原点并朝 +Y 后受理，新 run 受理清空上次结果并将估计位姿重置为 `(0,0,90000 mdeg)`；`STOP` 在 `countdown_pending_ack` 清除待启动并在下一周期转 `cancelled`，在 `countdown`/`running` 停车并转 `cancelled`。默认 USB 保持连接完成倒计时、执行与结果回读；USB 在倒计时/运行期间拔出属于可选脱线验收，任务按原 deadline 继续，复位后任务清空而 02 自动加载 Flash 保存标定，重新上传路线即可执行。
- 停车输出：所有到点停车、完成、取消与故障路径统一通过 02 将四轮目标速度置 0，并输出 `Motor_Stop(0)` 滑行停止；运行路径统一使用 `Motor_Stop(0)`。

### 5. 轨迹、摘要与固定内存


- 轨迹记录结构为 `timestamp_ms(uint32)`、`x_mm(int32)`、`y_mm(int32)`、`heading_mdeg(int32)`，共 16 字节 × 256 = 4096 字节。时间基准为 `ack_sent_tick`（EXECUTE 倒计时开始），起点记录在 `countdown` 开始时刻写入 `(0,0,90000)` 且 `timestamp_ms=0`。
- 进入 `running` 后按 100 ms 初始间隔记录；到点停稳、停留、采样和转向/直行期间均按单调时间记录。终态进入时追加或更新最新位姿，保证末点等于终态估计位姿。
- 缓冲满 256 点且到达记录时刻时原位压缩：保存原最新点，保留索引 0，将索引 2、4、…、252 前移到 1..126，写入原最新点到 127，追加当前最新点到 128，计数变为 129，`trace_interval_ms` 翻倍；后续记录继续追加到 256 再重复。原位压缩使用 16 字节临时点完成。
- 摘要序列化字段按合同依次为 `state`、`fault`、`reached_count`、`sample_count`、`trace_count`、`records_truncated`、`trace_interval_ms`、`rx_overflow`、`tx_dropped`、`max_control_interval_us`、`calibration_version`，约 64 字节；内部槽保留 `run_id`/`route_id`/`route_crc` 用于关联与去重。`fault` 空值编码为 `NONE`。
- RAM 预算：路线数据对象 400 字节，31 项段表位于任务 worker 对象中；轨迹 256 × 16 字节，采样 128 × 36 字节，采样任务/结果队列各 4 × 48 字节。四条线程分别预留 4096 字节静态栈。资源表按顶层对象登记，嵌套段表与路线副本计入 worker 后统一核算；最终 ELF/MAP 对照 `route_car_resources.json` 检查 96 KiB RAM、静态数据、启动队列堆和链接堆边界。

### 6. 结果版本与分页快照

- `result_store` 在摘要更新、轨迹追加或抽稀、采样追加、`records_truncated` 变化、结果清空以及终态写入时递增 `result_version`；每次写入在短临界区内完成，格式化与串口发送在临界区外执行。
- 结果槽在成功 COMMIT、新 run 受理和复位时清空并递增版本；旧 run_id 的采样/轨迹不再返回。新 run 受理时任务通过 02 位姿重置接口将估计位姿重置为 `(0,0,90000 mdeg)`，窗口确认车辆重新摆到原点并朝 +Y。运行中 RESULT 由 03 返回 `BUSY`；终态下 `SUMMARY` 单条、`TRACE`/`SAMPLES` 按 offset/limit（1–8）稳定分页，`kind` 使用大写 `SUMMARY`/`SAMPLES`/`TRACE`；终态分页期间新任务受理或新 COMMIT 替换结果时 03 依据版本变化返回 `RESULT_CHANGED`，工具重新 STATUS。
- 跨模块结果字段表和固定测试向量由 03 的 `tests/protocol/fixtures/` 维护；04 提供 summary/trace 字段定义与样例向量，05 提供 samples 字段定义与样例向量。

## Risks / Trade-offs

- [估计位姿与实板实际位置偏差导致 20 mm 到点判据与尺量结果不同] → 02 完成 `counts_per_m`、转向几何与轮速闭环标定；04 保存每段到点估计误差和终点估计位姿，07 在相同标定与场地下记录尺量偏差。
- [10 ms 控制周期在轨迹抽稀、采样消息和串口高负载下超过 20 ms] → `result_store` 写入采用短临界区、分页复制每页 ≤8 条，03 TX 队列固定且遥测限 5 Hz，05 采样在独立线程并以消息交接；04 连续 3 周期超限进入 `CONTROL_OVERRUN` 停车并记录最大周期。
- [固定结果缓冲、线程栈与 96 KiB RAM 冲突] → 结果、路线和模块状态逐符号登记，采样线程栈预留 4096 字节；01 资源表登记线程/队列/锁，07 构建检查读取实际 ELF/MAP 与堆边界，并通过 ARM 栈调用链门禁核算最深路径。
- [轨迹抽稀保留原最新点造成边界间隔小于名义间隔] → 抽取保留首点、原最新点与当前最新点，`trace_interval_ms` 翻倍并在结果中给出名义间隔；主机测试断言点数 ≤256、时间戳递增、首末点正确。
- [滑行停车与车轮惯性导致到点超调] → 02 速度环按实际 `dt` 减速并在到达判据触发时将四轮目标置 0；实板记录终点与各段偏差，用同一标定复核 20 mm 内部阈值与外部尺量差异。
- [STOP 与采样结果并发到达] → 采样结果携带 run_id、point_index 与 job_seq，取消或超时后运动线程丢弃不匹配结果；STOP 原子标志在下一周期生效并优先于子阶段转换。
- [课程历史产物与综合结果混淆] → 综合产物统一使用 `route_car` 前缀，证据记录固件 hash、标定版本与 run_id；`exp_2/`、`exp_3/` 目录保持原样。

## Migration Plan

- 保留既有课程固件与既有 `course_*` 产物。按 01 的 `route_car` 构建入口新增 `firmware/src/mission/` 模块，先以虚拟时钟、虚拟轮运动和虚拟采样服务在主机运行状态机与结果测试，再接入 03 串口服务和 02 运动接口；全部软件完成主机测试、ARM 构建与 DSH 复查后由 07 集中烧录最终综合固件并执行实板验收。
- 部署顺序：01 产品/资源表/Flash 保留页 → 02 控制标定与持久化 → 03 串口与路线 → 04 任务执行（本 change）→ 05 采样 → 06 窗口 → 07 单次集中烧录与综合验收。
- 回退策略：保留上一版 `dist/firmware/route_car.*` 与 manifest；本 change 回归失败时恢复上一版综合产物与匹配标定 JSON，课程历史固件继续独立保留在 `exp_2/`、`exp_3/`。
