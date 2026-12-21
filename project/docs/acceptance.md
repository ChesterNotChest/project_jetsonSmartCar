# 测试与实板验收

## 1. 主机与交叉编译

每个 change 随实现补充实际可运行的命令和测试结果；测试文件使用 `project/tests/`，构建脚本使用 `project/firmware/scripts/`。沿用 WSL Ubuntu、Miniconda `jetson`、ARM GCC 10.3-2021.10 和课程匹配的适配。输出 `project/dist/firmware/route_car.{bin,elf,hex,map}` 及 manifest，记录源码版本、输入 hash、补丁、工具版本、构建退出码、产物 SHA-256、Flash 252 KiB 程序上限与保留页检查。软件全部实现、主机测试与 ARM 构建通过并经 DSH 复查后，再对最终综合镜像集中烧录一次。

| 类别 | 覆盖情形 | 结果入口 |
| --- | --- | --- |
| 协议 | 分包、粘包、截断、坏 CRC、超长、字段边界、重复请求、会话重连、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 响应字段 | `evidence/host/protocol/` |
| 路线事务 | 缺点/乱序点/重传、失败保留旧路线、COMMIT 重试、ACK 丢失 | `evidence/host/routes/` |
| 运动算法 | 四轮符号、实际 dt、角度回绕、目标距离、加减速、故障停车 | `evidence/host/motion/` |
| 标定持久化 | 双页 2 KiB 布局、schema/len/generation/CRC/最后 commit、仅显式 SAVE 写入、仅待机停车可写、写失败保留旧页、启动自动加载、`LOAD`/`DEFAULTS`/`DIAG`、CAL1 载荷校验 | `evidence/host/motion/` |
| 任务状态 | MCU 倒计时、重复 EXECUTE、STOP 优先、复位后标定自动加载、端点、缓冲容量 | `evidence/host/missions/` |
| 采样 | ADC 争用、转换超时释放、停稳后采样、继续/停止策略、结果关联 | `evidence/host/sampling/` |
| 窗口 | 首次标定向导（轮/距离/角）、启动自动加载与 `DIAG`、米/毫米转换、保存与执行分离、文件错误、断线重连、历史 USB 回归、结果叠图 | `evidence/host/editor/` |
| 构建 | 单入口、中断向量、链接堆/栈、Flash 252 KiB 上限与保留页重叠阻断、内存余量、运行符号 | `evidence/build/` |

协议端到端测试使用模拟串口和可推进时钟，覆盖完整“连接与启动诊断 → 首次标定 → 显式 SAVE → 复位自动加载 → 保存路线 → 上传 → 2 秒倒计时 → 默认 USB 保持连接执行/采样 → 重连或复位后回读”。脱线断开与重连作为同一测试的可选分支验证。控制周期、串口负载、Flash 擦写与 ADC 脉冲时序增加实板量测记录。

## 2. 实板顺序

实板测量任务保持待验收，以下各项在集中烧录最终综合固件后执行并填写真实记录。

1. **识别与独立供电**：记录 MCU 完整料号、板型、四轮安装、底盘尺寸、轮径和电池。GND 档复位后输出停车；插拔 USB、重新打开端口时量测供电和复位情况。核对 Flash 容量与末两页保留区，确认程序镜像不超过 252 KiB。
2. **集中烧录与首次启动**：软件主机测试、ARM 构建与 DSH 复查完成后，按 VDD 档烧录最终综合 `route_car` 一次，切回 GND 档复位；记录启动标识、固件 SHA-256、默认未标定状态与 `CALIBRATE DIAG`（无有效页）。
3. **架空首次标定向导**：窗口连接 USB，逐一手转轮子核对编码器，逐轮执行 `RAW`/`WHEEL` 测试，填 FL/FR/RL/RR 与 M1..M4 映射、`motor_sign`、`encoder_sign`、起动 PWM 与死区；完成 `SET_*`、`GET` 读回与 `CHECK` 后显式 `CALIBRATE SAVE`，核对 `DIAG` 的 schema/len/generation/slot/CRC 与页有效标志。
4. **速度和距离**：使用 `STRAIGHT_DISTANCE` / `TURN_ANGLE` 闭环诊断动作量测距离和角度，窗口向导引导输入尺量/角标结果并记录参数迭代；`CHECK` 通过后显式 `SAVE`。复位或重新上电，核对启动自动加载后 `STATUS` 的 `calibrated=1`、`DIAG` 最新 generation 与参数读回一致；补测 `LOAD`、`DEFAULTS`（不写 Flash）与保存失败保留旧页。
5. **1 米与直角**：同负载同地面各五次；尺量纵向与横向误差、角标量测转角。记录每次实测数据与编码器估计，以及标定版本、Flash generation 与固件 hash。
6. **路线运行**：约 2 × 2 米空场内测试直线、L 形、方形；默认保持 USB 连接完成上传、倒计时、执行、采样与结果回读，记录每段到点、终点实际偏差、朝向、耗时和停止。方形路线记录累计漂移。
7. **可选脱线任务**：若开展电池脱线验收，窗口获得执行 ACK 后在 2 秒倒计时期间拔线，确认独立供电完成并停车；接回读取同 `run_id`。补充 ACK 丢失、重复执行、倒计时 STOP 和运行 STOP；此项为可选验收，单独记录。
8. **定点采样与故障**：采样点停车、等待稳定、采集并关联位置；模拟 ADC 超时、编码器停滞、控制周期异常、记录满等条件，核对继续/停止策略、故障锁存与 `CLEAR_FAULT`/`CHECK` 恢复。
9. **连续运行与历史 USB 回归**：连续 10 次任务，记录线程/队列/堆余量与峰值、Flash generation/DIAG；复测插拔 USB、开关串口与 DTR/RTS 电平对复位、会话及自动加载标定的影响，确认停止后可重新上传路线并执行。

## 3. 标定与测量模板

标定文件至少记录 calibration_version、四轮位置/电机/编码器映射、counts_per_m、转向等效几何、PWM 阈值、日期、地面、负载、固件 hash，以及 Flash schema/len/generation/slot/CRC 与复位自动加载验证结果。以下为实测时填写的空表。

| 试次 | 纵向距离 mm | 横向误差 mm | 90° 实测角 ° | 固件 / 标定版本 / Flash generation |
| --- | --- | --- | --- | --- |
| 1 | 待测 | 待测 | 待测 | 待填 |
| 2 | 待测 | 待测 | 待测 | 待填 |
| 3 | 待测 | 待测 | 待测 | 待填 |
| 4 | 待测 | 待测 | 待测 | 待填 |
| 5 | 待测 | 待测 | 待测 | 待填 |

1 米目标每次 `abs(纵向距离-1000) ≤100 mm`、`abs(横向误差) ≤100 mm`；90° 目标每次 `abs(实测角-90) ≤10°`。超标时保留数据，调整参数后增加新的完整五次记录。以上表格在实板测量完成前保持“待测/待填”，不得以计划值勾选实板任务。

## 4. 证据关联

每次运行关联 run_id、路线 JSON、标定 JSON、固件 hash、Flash schema/len/generation/CRC、主机版本和日志 session。`evidence/hardware/` 保存测量表、原始单图和视频引用，串口日志保留 session/时间戳/关键行索引。采样值注明 ADC 原始值、课程换算与标定状态；图中将“计划路线”和“编码器估计轨迹”分别标注。主机测试与构建检查分别归档在 `evidence/host/` 与 `evidence/build/`，实板待验收项在证据索引中保持待测状态。

日志调查使用 VS Code 扩展 Agent Log CLI：先 sessions，再 search 正则定位 panic/error/assert/watchdog/reset/fail/disconnect，对命中运行 context 获取上下文。端口由烧录软件、窗口或监视器轮流持有，切换前释放占用。
