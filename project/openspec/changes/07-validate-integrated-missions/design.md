# Design

## Context

见 `proposal.md`。本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md`、`README.md`、`ROADMAP.md` 和 01–06 的 proposal/spec/design/tasks 为输入，负责把各 change 的源码与验证证据汇入单一 `route_car` 交付。项目内路径相对 `project/`，课程来源路径相对仓库根。

- 构建环境：WSL Ubuntu、Miniconda `jetson`（Python 3.10.20）、ARM GCC 10.3-2021.10、OpenHarmony 4.1 工作树与课程附件 `exp_2/task2/附件`；构建使用 01 的 `firmware/scripts/prepare_workspace.sh`、`build_route_car.sh`、`verify_foundation.py` 在隔离工作树执行，补丁按 `firmware/patches/` 编号顺序应用：`0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch`、`0003-calibration-flash-reservation.patch` 及 03–06 追加补丁。课程历史构建脚本与修复记录（`exp_3/task6/scripts/01_prepare_workspace.sh`、`exp_3/task8/course_build/scripts/01_prepare_tree.sh`、`exp_2/task4/runfix/motor_oen_fix.patch`）作为来源证据保留。
- 课程与历史证据：`exp_2/task4/runfix/RUN_FIX_REPORT.md`、`exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md`、`exp_3/task6/REPORT.md`、`exp_3/task6/HARDWARE_REQUIREMENTS.md`、`exp_3/task8/README.md`、`exp_3/task8/firmware/README.md` 与 `openspec/WORK_STATUS.md` 保留原样；综合产物使用 `route_car` 前缀，与 `course_*`/`task8_*` 历史固件分开。
- 交付路径：构建脚本 `firmware/scripts/`；产品定义 `firmware/product/route_car/`；源码 `firmware/src/`（含 `platform/flash_store*` 与 `motion/calibration*`）；补丁 `firmware/patches/`；综合产物 `dist/firmware/route_car.{bin,elf,hex,map}`、`dist/firmware/manifest.json` 与 `SHA256SUMS`；窗口 `tools/route_editor/`；测试 `tests/`；示例 `examples/`；证据 `evidence/host/`、`evidence/build/`、`evidence/hardware/`。
- Flash 与启动约束：AT32F403A 256 KiB Flash，程序镜像限制 252 KiB（`0x08000000..0x0803F000`），末两个 2 KiB 页 `0x0803F000`/`0x0803F800` 保留给标定双页记录；记录含 magic/schema/length/generation/CRC/最后 commit，只有显式 `CALIBRATE SAVE` 写入，仅待机停车可写，写失败保留旧页；启动自动加载最新有效页，窗口通过 `STATUS` 与 `CALIBRATE DIAG` 显示保存状态。
- 已知历史状态：MQ-2 与 PM2.5 已由用户实板确认采集，光照满量程与 BME280 连续采集问题保留为历史记录；task8 `OsMemFree check error` 在回收路径未定位，01–06 固定资源生命周期在连续任务中复核；历史 01 构建允许 1000 KiB Flash 上限，综合交付收紧为 252 KiB 与保留区检查。

## Goals / Non-Goals

**Goals:**

- 交付可复现的单一 `route_car` 综合固件、manifest 与 SHA-256 清单，记录输入 hash、补丁、工具版本、构建退出码、内存/Flash 252 KiB 上限/保留页与资源表。
- 统一主机测试入口并覆盖协议（含 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG`）、双页 Flash 持久化/失败保留旧页/启动自动加载、路线、运动、任务、采样、窗口首次向导/启动/诊断/历史 USB 回归及模拟串口端到端闭环；示例路线、标定与采样结果通过契约校验。
- 软件实现、主机测试、ARM 交叉构建与 DSH 复查完成后集中烧录最终综合镜像一次；按 `docs/acceptance.md` 完成实板首次向导（轮/距离/角）、显式 `SAVE` 与复位自动加载、1 米直线与 90° 转角各五次测量、直线/L 形/方形路线、路点采样与故障注入、默认 USB 连接全流程、连续 10 次任务验收及可选脱线验收。
- 将所有主机、构建与实板证据按目录归集并建立 run_id/路线/标定/固件 hash/Flash generation/主机版本/日志 session 关联；合同差异形成具体修改建议；实板待验收任务保持未勾选。
- 保持 `exp_2/`、`exp_3/` 课程源码与历史固件不变。

**Non-Goals:**

- 功能由 01–06 实现，07 负责综合构建、集成验证、单次集中烧录与证据归集。
- 采样结果标注课程公式和未现场标定状态，课程历史证据保持原样。
- 供电、复位线路和机械参数按验收文档量测与记录。
- 软件在本轮实现并通过主机测试/ARM 构建/DSH 复查后集中烧录；实板测量任务保持待验收，验收证据按实测数据填写。

## Decisions

### 1. 单一 product 与可复现构建

- 01 建立 `route_car` 单入口、单套板初始化、一份中断向量与链接堆边界；02–05 模块接入同一产品；06 窗口作为 `tools/route_editor/` 独立 Python 交付；07 在隔离 WSL 树以固定工具链和补丁序列构建。
- 构建脚本输出：`dist/firmware/route_car.bin`、`route_car.elf`、`route_car.hex`、`route_car.map`、`dist/firmware/manifest.json` 与 `SHA256SUMS`。manifest 字段与 01 定义一致：产品名、源码版本与输入树 hash、补丁列表与顺序、工具版本、构建命令与退出码、产物文件名/大小/SHA-256、RAM/Flash 占用、252 KiB 程序上限与标定保留区、堆范围、线程栈/队列资源表、测试与实板记录索引。
- 发布构建关闭 `ROUTE_CAR_TEST_HOOKS`；05 的容量/超时注入测试构建单独输出到独立目录并标注测试参数，发布 `dist/firmware/route_car.*` 与 `dist/firmware/manifest.json` 仅包含发布产物。构建检查核对发布 ELF 仅含发布符号，课程独立 demo 入口排除在综合镜像之外。
- 静态检查项：`LOSCFG_SYS_HEAP_SIZE` 等于 `__heap_end-__heap_start` 且无固定 200 KiB 常量；USART1 PA9/PA10 为 115200 8N1 且 RX 开启；四个编码器 EXINT 向量为强符号；`route_car` 任务/轮运动/协议/采样/标定/Flash 存储入口符号存在；堆/栈/RAM 关系满足 `__heap_end ≤ __stack_limit ≤ _estack`；程序镜像 `_flash_end ≤ 0x0803F000`、所有装载段不进入 `0x0803F000..0x08040000`、`__calibration_start/__calibration_end` 等于保留页边界；静态资源表覆盖 01 声明的全部线程、队列、锁、定时器；结果写入 `evidence/build/`（含 `foundation_check.json` 与 `resource_table.json`）。
- 软件全部实现与构建检查通过、主机测试通过并经 DSH 复查后，集中烧录最终综合镜像一次；不安排基础镜像与综合镜像分次烧录。

### 2. 主机测试与模拟串口端到端

- 主机测试按 `tests/protocol/`、`tests/routes/`、`tests/motion/`、`tests/missions/`、`tests/sampling/`、`tests/editor/` 分层，统一入口脚本汇总运行并输出 JSON/文本结果到 `evidence/host/<类别>/`；06 的 `tools/route_editor/mock_mcu.py` 与 `tests/editor/test_mock_e2e.py` 提供可推进时钟的模拟下位机与模拟串口端到端测试，证据写入 `evidence/host/editor/`，07 复跑并核对跨 change 字段与完整流程。
- 模拟下位机支持可推进虚拟时钟、双页 Flash 持久化与失败保留旧页、启动自动加载、断开/重连、ACK 丢失与重复请求；06 窗口通过可注入传输层接入模拟串口；端到端流程覆盖：连接与启动诊断 → 首次标定向导（轮/距离/角）→ `CHECK` 与显式 `SAVE` → 复位自动加载 `calibrated=1` → 绘制/加载路线 → 保存路线 JSON（原子保存）→ 保存并执行（先保存后上传）→ BEGIN/POINT/COMMIT → EXECUTE 受理 → 2000 ms 倒计时 → 默认 USB 连接执行完成与结果回读 → 叠图显示，以及可选脱线断开/重连分支读取同 run_id 摘要、采样与轨迹。
- 错误路径测试覆盖坏 CRC、超长帧、会话占用、请求冲突、ACK 丢失重试、重复 EXECUTE、STOP、保存失败停在上传前、串口断线重连与历史 USB 回归、模拟端口打开参数（禁用 DTR/RTS 翻转）、`SAVE` 非待机/未校准/故障返回 `BUSY`/`INCOMPLETE`/`FAULT`、`FLASH_IO` 旧页保留、`LOAD` 无记录 `NO_SAVED`、`DEFAULTS` 不写 Flash、`DIAG` 两页有效标志、采样超时/无效/记录满策略、轨迹抽稀与 `RESULT_CHANGED`。
- 示例：`examples/routes/` 提供直线、L 形、方形与含起点采样/停留/STOP 策略的版本化 JSON；`examples/results/` 提供对应示例采样与轨迹结果；`examples/calibration/calibration.example.json` 与 `tools/route_editor/calibration.py` 提供标定 JSON 示例与校验；统一解析器测试校验 `format_version=1`、整数单位、坐标 `[-2000,2000] mm`、2–32 点、相邻 ≥50 mm、dwell 0–10000、速度 50–200 mm/s、转向速率 5000–30000 mdeg/s、sample 布尔、route_crc、标定 JSON 字段范围与 `SAVE/LOAD/DEFAULTS/DIAG` 响应字段。

### 3. 实板验收流程与判据

- 实板顺序严格按 `docs/acceptance.md` 第 2–4 节：记录 MCU 完整料号/板型/四轮安装/底盘尺寸/轮径/电池与固件/标定版本；软件验证完成后按 VDD 档集中烧录最终综合镜像一次，切回 GND 并复位，确认各状态停车与 Flash 保留区诊断。
- 首次启动与标定：窗口保持默认 USB 连接，首次向导逐一手转四轮核对编码器计数与方向，逐轮 `RAW`/`WHEEL` 核对 FL/FR/RL/RR 与 M1..M4 映射、`motor_sign`、`encoder_sign`、最小起动 PWM 与停止行为；`CHECK` 后显式 `CALIBRATE SAVE`，复位核对启动自动加载 `calibrated=1`、`DIAG` 的 schema/len/generation/slot/CRC 与参数读回一致，补测 `LOAD`、`DEFAULTS` 不写 Flash 与写失败旧页保留。
- 标定与基准：记录标定 JSON 字段（`calibration_version`、四轮位置/电机/编码器映射、`counts_per_m`、转向等效几何、PWM 阈值、日期、地面、负载、固件 hash、Flash generation）；落地后同条件完成 1 米直线五次（每次 `abs(纵向-1000) ≤100 mm` 且 `abs(横向误差) ≤100 mm`）与原地 90° 转角五次（每次 `abs(实测角-90) ≤10°`），超标保留原数据并重新完成完整五次。
- 路线与默认连接/可选脱线：约 2×2 米场地默认保持 USB 连接测试直线、L 形、方形，记录每段到点、终点实际偏差、朝向、耗时与停止，方形记录累计漂移；结果通过窗口分页回读同一 run_id。可选脱线验收在收到 EXECUTE ACK 后 2 秒倒计时内拔 USB，电池供电完成并停车，接回读取同 run_id；覆盖 ACK 丢失、重复 EXECUTE、倒计时 STOP 与运行 STOP。
- 采样与故障：默认 USB 连接下核对路点停车、200 ms 停稳、`dwell_ms`、采样字段与位姿时间戳；用 `ROUTE_CAR_TEST_HOOKS` 测试构建或等效受控注入验证 ADC 超时、记录满（128）、采样故障 CONTINUE/STOP 策略、`records_truncated`、`max_control_interval_us`、故障锁存与 `CLEAR_FAULT`/`CHECK` 恢复；轮速、控制周期、越线横向超差与停稳超时故障始终停车并转 `fault`；连续 10 次任务记录线程/队列/堆余量、Flash generation 与峰值。
- 供电、复位与串口：记录插拔 USB、重新打开端口、VDD/GND 切换与复位时供电/复位线路量测结果；重复执行历史 USB 回归以核对 DTR/RTS、空/同/异 token、路线清空与 Flash 自动加载标定；串口参数为 USART1 PA9/PA10、115200、8N1、无流控；烧录软件、窗口与 VS Code 监视器切换前释放端口占用。实板测量任务保持待验收，验收记录填写真实数值。

### 4. 证据组织与合同核对

- 目录结构：`evidence/host/{protocol,routes,motion,missions,sampling,editor}/` 保存主机测试命令、退出码、用例计数与日志，其中 `evidence/host/editor/` 包含首次向导/启动/诊断、历史 USB 回归与模拟串口端到端结果；`evidence/build/` 保存构建日志、`manifest.json` 副本、`foundation_check.json`、`resource_table.json`、静态检查与 MAP/堆/Flash 252 KiB 上限/保留页；`evidence/hardware/{foundation,calibration,motion,missions,sampling,serial,editor}/` 保存集中烧录后的供电/DTR/RTS 量测、首次向导与 Flash 诊断、标定与实测表、原始图片/视频引用、串口 session 与关键行索引。
- 实测表按 `docs/acceptance.md` 第 3 节模板填写到 `evidence/hardware/calibration/`，标明固件 hash、标定版本、Flash schema/len/generation/slot/CRC 与复位自动加载验证；每次运行在 `evidence/index.json` 登记 `run_id`、路线 JSON、标定 JSON、固件 hash、Flash generation、主机版本、日志 session 与证据路径。
- 轨迹与采样图标注：计划路线与编码器估计轨迹分开标注；采样值注明 ADC 原始值、课程换算值、公式标识与 `course_uncalibrated` 标定状态。
- 串口日志调查按仓库 Agent Log CLI 流程：先 `sessions`，再 `search` 正则 `panic|error|assert|watchdog|reset|fail|disconnect`，命中运行 `context`；日志 session、命中与上下文索引写入 `evidence/hardware/`，不直接占用 COM 口。
- 合同核对：以 `docs/contracts.md` 逐节（含 CALIBRATE 持久化/DIAG 扩展节、CAL1 载荷与 Flash 记录布局）建立“条款 → 实现 change/spec → 测试/证据”矩阵，写入 `evidence/contract-review.md`；发现差异记录条款、实现现状、影响 change 与修改建议并提交公共合同维护方，全部差异记录并闭环后通过。

## Risks / Trade-offs

- [四轮映射/方向与标定误差影响实板指标] → 架空逐轮核对电机与编码器映射、方向、计数与最小 PWM，四轮通过后落地；首次向导显式 `SAVE` 并复位验证自动加载，标定 JSON 带版本、固件 hash 与 Flash generation，超标试次保留并重测完整五次。
- [Flash 写失败、新页损坏或程序占用保留页] → 双页交替写、最后提交 commit、写失败保留旧页；链接脚本与构建检查限制 252 KiB 并阻断与 `0x0803F000..0x08040000` 重叠；启动自动加载最新有效页，`DIAG` 报告两页有效标志与 generation/CRC，`LOAD` 可恢复旧页。
- [USB 拔线与复位线路导致倒计时或结果丢失] → 默认保持 USB 连接完成全流程；可选脱线验收与异常断线由 03/06 保留 run_id 并重连查询，复位后路线清空由窗口重传、Flash 自动加载标定保持可用；ACK 丢失、重复 EXECUTE、倒计时 STOP 与运行 STOP 分别记录。
- [真实时序、电气与运动测量] → 主机测试与构建证据归档在 `evidence/host/`、`evidence/build/`，实板证据归档在 `evidence/hardware/`；实板量测控制周期、PC8 280 µs/23 µs/10 ms 波形、电机停止、供电与复位，尺量并记录地面与负载条件，未执行实板任务保持未勾选。
- [综合镜像 RAM/堆余量在多模块叠加后不足] → 04/05 结果与采样数据以资源表和 ELF/MAP 核对的静态预算、线程栈与 4 × 48 字节采样队列登记 01 资源表；07 检查 MAP、堆边界与运行余量，连续 10 次任务记录峰值。
- [测试注入构建与发布构建混淆] → `ROUTE_CAR_TEST_HOOKS` 仅用于单独测试构建并记录标识，发布 manifest `test_hooks` 为空、ELF 静态检查仅见发布符号，发布产物限定为发布构建。
- [证据缺项或保留占位数据] → 逐项对照 `docs/acceptance.md` 清单与目录结构检查，实测表在实板测量后填写真实数值；未验收任务单独列出真实状态与原因，`evidence/index.json` 校验每项关联字段存在。
- [课程历史产物被覆盖或混用] → 构建在隔离 WSL 树执行，输出限定在 `dist/firmware/route_car.*`；交付前核对 `exp_2/`、`exp_3/` 路径与哈希未变。
- [串口/烧录端口争用与日志丢失] → 烧录软件、窗口、VS Code 监视器轮流持有端口并在切换前释放；窗口禁用 DTR/RTS 自动翻转并执行历史 USB 回归；日志通过 Agent Log CLI 读取已有 session。

## Migration Plan

- 保留课程固件。按 01→02/03→04/05→06 的顺序完成源码、主机测试与 ARM 交叉构建；全部软件实现经 DSH 复查后由 07 生成最终综合镜像、执行主机端到端与静态检查，再集中烧录一次并开展实板验收与证据归集。
- 部署步骤：构建最终发布 `route_car` 并生成 manifest/SHA256SUMS 与静态检查（含 252 KiB/保留页）→ 运行主机回归、Flash 持久化与模拟串口端到端 → 集中烧录最终综合镜像一次 → 完成实板识别/首次向导与 `SAVE`/复位自动加载/五次基准测量/默认 USB 路线与采样/可选脱线/连续 10 次任务 → 填写实测表、关联索引与合同核对记录 → 冻结交付。
- 回退策略：保留上一版 `dist/firmware/route_car.*`、manifest 与匹配标定 JSON；综合验收失败时恢复上一版产物与标定并重新完成受影响的验收项；Flash 双页旧记录可通过 `LOAD` 恢复，课程 `exp_2/`、`exp_3/` 历史固件与记录保持原样。
