# Spec Delta

## Purpose

定义 01–06 汇入单一 `route_car` 固件后的综合交付要求，覆盖可复现构建包、端到端主机验证、实板脱线任务、1 米直线与 90° 转角五次测量、采样与结果回读、证据归集和可追溯性，作为项目最终验收契约。

## ADDED Requirements

### Requirement: 单一 route_car 产品与构建产物
项目 SHALL 将 01–06 的源码汇入单一 `route_car` 产品，构建脚本位于 `firmware/scripts/`，输出 `dist/firmware/route_car.{bin,elf,hex,map}` 与 manifest；镜像 SHALL 使用单一入口、单套板初始化、一份中断向量和链接堆边界 `__heap_start..__heap_end`，课程既有源码与历史固件保持不变。

#### Scenario: 构建产物齐全
- **WHEN** 执行 `route_car` 构建脚本
- **THEN** 构建退出码为 0，`dist/firmware/` 生成 `route_car.bin`、`route_car.elf`、`route_car.hex`、`route_car.map` 与 manifest，产物非空且 SHA-256 与 manifest 一致

#### Scenario: 历史固件保留
- **WHEN** 综合构建与打包完成
- **THEN** `exp_2/`、`exp_3/` 下的课程源码、历史固件与校验清单保持原样，综合产物全部使用 `route_car` 名称前缀

#### Scenario: 单入口与统一初始化
- **WHEN** 检查 `route_car.elf` 符号与初始化入口
- **THEN** 任务、轮运动、串口、采样与控制入口汇入单一产品，包含一套板级初始化与一份中断向量，课程独立 demo 入口排除在综合镜像之外

### Requirement: 构建清单与静态资源检查
manifest SHALL 记录源码版本或输入 hash、补丁列表、工具版本、构建退出码、产物 SHA-256、RAM/Flash 占用、堆范围、线程栈与队列资源表；构建检查 SHALL 验证堆边界、USART1 PA9/PA10 115200 8N1、编码器 EXINT 强向量、运行符号与静态内存余量，结果写入 `evidence/build/`。

#### Scenario: manifest 字段完整可追溯
- **WHEN** 打包生成 `dist/firmware/` manifest
- **THEN** manifest 包含输入 hash、补丁、ARM GCC 10.3-2021.10/OpenHarmony 4.1 版本、退出码、每个产物 SHA-256、堆范围与资源表，且哈希校验命令通过

#### Scenario: 堆与串口静态检查通过
- **WHEN** 运行构建检查
- **THEN** 核对 `LOSCFG_SYS_HEAP_SIZE` 由 `__heap_start/__heap_end` 相减得到且无固定 200 KiB 常量，USART1 PA9/PA10 配置为 115200 8N1 且 RX 开启，四个编码器 EXINT 向量为强符号，结果保存到 `evidence/build/`

#### Scenario: 静态 RAM 余量满足上限
- **WHEN** 汇总 `route_car` 的静态 RAM、堆与栈资源表
- **THEN** 32 点路线、128 条采样、256 点轨迹与全部线程栈/队列/锁均在 96 KiB RAM 和链接堆边界内，运行期任务路径无动态分配与释放

### Requirement: 主机端到端与分类回归验证
项目 SHALL 提供可复现主机测试命令，覆盖协议、路线事务、运动算法、任务状态、采样、窗口和模拟串口端到端流程；端到端测试 SHALL 用模拟串口与可推进时钟执行“保存路线 → 本地原子保存 → 上传 → COMMIT → EXECUTE 受理 → 2000 ms 倒计时 → 断开 → 执行完成 → 重连回读同 run_id 结果、采样与轨迹”，输出写入 `evidence/host/`。

#### Scenario: 主机端到端闭环
- **WHEN** 执行模拟串口端到端测试
- **THEN** 路线保存、上传、提交、EXECUTE 受理、2000 ms 倒计时、断开期间执行完成、重连读取同 run_id 摘要/采样/轨迹全部通过

#### Scenario: 分类回归全部可运行
- **WHEN** 执行主机测试套件
- **THEN** 协议、路线、运动、任务、采样、窗口测试均产生运行命令与通过结果，分别保存到 `evidence/host/protocol/`、`routes/`、`motion/`、`missions/`、`sampling/`、`editor/`

#### Scenario: 错误路径覆盖
- **WHEN** 执行异常注入测试
- **THEN** 坏 CRC、超长帧、会话占用、ACK 丢失重试、重复 EXECUTE、STOP、采样超时、记录满与保存失败均产生预期错误码或状态，测试结果记录在对应证据目录

### Requirement: 实板运动标定与基准测量
实板验收 SHALL 先完成架空四轮映射/方向与编码器核对，保存含 `calibration_version`、counts_per_m、转向几何、PWM 阈值、地面与负载的标定 JSON 并每次上电上传；落地后 1 米直线纵向与横向误差各 ≤100 mm、原地 90° 转角误差 ≤10°，每项连续五次记录固件 hash、标定版本与实测值，超标时保留数据并重新完成完整五次。

#### Scenario: 1 米直线五次达标
- **WHEN** 同一固件、标定、地面与负载下连续执行五次 1 米直线
- **THEN** 每次纵向距离满足 `abs(纵向距离-1000) ≤100 mm` 且横向误差 `≤100 mm`，五次实测表写入 `evidence/hardware/` 并关联固件 hash 与标定版本

#### Scenario: 90° 转角五次达标
- **WHEN** 同一条件下连续执行五次原地 90° 转角
- **THEN** 每次实测角满足 `abs(实测角-90) ≤10°`，五次数据与角标测量记录写入 `evidence/hardware/`

#### Scenario: 超标重测规则
- **WHEN** 任一试次超出误差界限
- **THEN** 原始数据保留，调整参数并完成新的连续五次完整记录，验收表采用新一组达标的五次数据

### Requirement: 实板折线路线与脱线执行验收
实板验收 SHALL 在约 2×2 米场地执行直线、L 形、方形路线并记录每段到点、终点实际偏差、朝向、耗时与停止，方形记录累计漂移；验收覆盖沿程/目标线 20 mm 到点、越线横向超差 `ENDPOINT_MISS`、停稳超时 `SETTLE_TIMEOUT` 与转向后先停稳再直行；脱线任务 SHALL 在 EXECUTE ACK 后 2 秒倒计时内拔掉 USB，车辆由电池自主完成并终点停车，接回串口后读取同 run_id 状态、摘要、轨迹与采样，并覆盖 ACK 丢失、重复执行、同路线更大 run_id 重新摆原点确认执行、倒计时 STOP、运行 STOP、fault 锁存与 `CLEAR_FAULT`/`CHECK` 恢复受理。

#### Scenario: 2 秒倒计时脱线完成
- **WHEN** 窗口收到 EXECUTE 受理 ACK，在 2000 ms 倒计时内拔出 USB
- **THEN** 车辆依靠电池和编码器完成路线并在终点停车，接回串口后读取的摘要属于同一 run_id 且终态为 `completed`

#### Scenario: 直线 L 形方形路线记录
- **WHEN** 依次执行直线、L 形和方形路线
- **THEN** 每段到点与终点均停车，记录每段到点、终点实际偏差、朝向、耗时与停止，方形路线记录累计漂移，结果写入 `evidence/hardware/`

#### Scenario: 受理、终态重执行与取消边界
- **WHEN** 验收覆盖 ACK 丢失重试、重复 EXECUTE、倒计时 STOP、运行 STOP 及终态同路线更大 run_id 再次执行
- **THEN** ACK 丢失后查询同 run_id 结果，重复 EXECUTE 保持首次 run_id 与截止时间，STOP 立即停车并转 `cancelled`，终态新 run 经窗口确认重新摆原点朝 +Y 后受理并清空上次结果与重置位姿，全部记录到证据

### Requirement: 实板定点采样与故障策略验收
实板验收 SHALL 验证采样点停车、200 ms 停稳、`dwell_ms`、MQ-2 与 PM2.5 采集及时间/位姿关联；SHALL 注入 ADC 超时、编码器停滞、控制周期异常、记录满、越线横向超差与停稳超时，核对采样故障 CONTINUE/STOP 策略、轮速/控制/到点故障始终停车并发 fault、fault 锁存与 `CLEAR_FAULT`/`CHECK` 恢复受理、`records_truncated` 与 `max_control_interval_us`；SHALL 连续执行 10 次任务并记录线程、队列与堆余量。

#### Scenario: 路点采样字段回读
- **WHEN** 车辆在采样路点停稳并完成停留后采集 MQ-2 与 PM2.5
- **THEN** 接回串口回读的采样记录含匹配的 run_id、point_index、timestamp_ms、估计位姿、两路 raw_adc、课程换算值与 quality，原始值与换算值均非占位

#### Scenario: 故障注入与策略核对
- **WHEN** 注入 ADC 超时或记录满且策略为 CONTINUE，以及分别注入采样超时/无效（STOP）、编码器停滞、控制周期异常、`ENDPOINT_MISS`、`SETTLE_TIMEOUT`
- **THEN** 采样故障在 CONTINUE 下记录后继续，在 STOP 下停车并转 `fault`；轮速、控制与到点故障始终停车并转 `fault`，记录满设置 `records_truncated=true`，fault 锁存后经 `CLEAR_FAULT` 与 `CHECK` 恢复受理，fault 标识与摘要、证据一致

#### Scenario: 连续 10 次任务稳定
- **WHEN** 连续执行 10 次任务并重新上传路线与标定
- **THEN** 无线程/队列创建失败或堆错误，线程、队列与堆余量记录在 `evidence/hardware/`，停止后可继续上传与执行

### Requirement: 示例文件与公共约定一致
项目 SHALL 在 `examples/` 提供版本化路线 JSON、示例采样结果与标定 JSON 示例；字段、整数单位、范围、格式版本、相邻点距离、dwell 与 route_crc SHALL 与 `docs/contracts.md` 一致，标定 JSON 示例 SHALL 通过 02 校验器；运行与烧录记录 SHALL 包含 GND 档运行、VDD 档烧录后切回 GND 并复位、USART1 PA9/PA10 115200 8N1 与供电/USB 复位量测。

#### Scenario: 示例路线通过解析与校验
- **WHEN** 用主机解析与校验测试读取 `examples/routes/` 下全部路线 JSON
- **THEN** 每个文件 `format_version=1`、起点 `(0,0)`、点数 2–32、相邻点距离 ≥50 mm、坐标在 `[-2000,2000] mm`、dwell 在 `0–10000 ms`、速度 50–200 mm/s、转向速率 5000–30000 mdeg/s，按上传分配 route_id 计算的 route_crc 与提交校验一致

#### Scenario: 标定示例通过校验
- **WHEN** 用 `tools/route_editor/calibration.py` 与主机测试读取 `examples/calibration/calibration.example.json`
- **THEN** 字段类型、范围、`wheel_map` 排列、符号、`pwm_max >= max(pwm_start)`、固件 hash 与日期格式校验通过，并生成完整 `CALIBRATE` 上传序列

#### Scenario: 供电与烧录流程记录
- **WHEN** 执行实板烧录与脱线验收
- **THEN** 记录 VDD 档烧录、切回 GND 并复位、运行状态停车、插拔 USB 与复位线路量测，串口参数按 USART1 PA9/PA10、115200、8N1、无流控记录

#### Scenario: 合同差异记录为修改建议
- **WHEN** 实现、spec 与 `docs/contracts.md` 核对发现差异
- **THEN** 差异、影响 change 与修改建议写入验收证据并向公共合同维护方提交，未记录前不判为通过

### Requirement: 证据归集与运行关联
综合验收 SHALL 将主机测试、交叉编译、实板测量表、原始单图/视频引用、串口 session 与关键行索引归集到 `evidence/`，目录按 `evidence/host/{protocol,routes,motion,missions,sampling,editor}/`、`evidence/build/`、`evidence/hardware/` 组织；每条运行 SHALL 关联 run_id、路线 JSON、标定 JSON、固件 hash、主机版本与日志 session。

#### Scenario: 证据目录与关联索引齐全
- **WHEN** 综合验收完成
- **THEN** 规定证据目录均含测试或测量记录，每条实板运行可通过 run_id 关联路线 JSON、标定 JSON、固件 hash、主机版本与日志 session

#### Scenario: 轨迹图和采样值标注
- **WHEN** 生成结果图与采样记录
- **THEN** 计划路线与编码器估计轨迹分别标注，采样值注明 ADC 原始值、课程换算值与标定状态，图文件引用保存在 `evidence/hardware/`

#### Scenario: 实测表无占位数据
- **WHEN** 核对最终验收证据
- **THEN** 标定表与五次测量表均为实测数值，无“待测/待填”占位，未验收项单独列出真实状态与原因

#### Scenario: 串口日志分析记录
- **WHEN** 对实板串口日志排查异常并形成记录
- **THEN** 使用 Agent Log CLI 先列 sessions，再正则检索 panic/error/assert/watchdog/reset/fail/disconnect 并取上下文，日志 session、命中与关键行索引写入 `evidence/hardware/`
