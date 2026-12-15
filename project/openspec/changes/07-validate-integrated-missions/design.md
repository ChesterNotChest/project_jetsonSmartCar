# Design

## Context

见 `proposal.md`。本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md`、`README.md`、`ROADMAP.md` 和 01–06 的 proposal/spec/design/tasks 为输入，负责把各 change 的源码与验证证据汇入单一 `route_car` 交付。项目内路径相对 `project/`，课程来源路径相对仓库根。

- 构建环境：WSL Ubuntu、Miniconda `jetson`（Python 3.10.20）、ARM GCC 10.3-2021.10、OpenHarmony 4.1 工作树与课程附件 `exp_2/task2/附件`；构建使用 01 的 `firmware/scripts/prepare_workspace.sh`、`build_route_car.sh`、`verify_foundation.py` 在隔离工作树执行，补丁按 `firmware/patches/` 编号顺序应用：`0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch`、02 的 `0003-motor-oen-cctrx.patch` 及 03–06 追加补丁。课程历史构建脚本与修复记录（`exp_3/task6/scripts/01_prepare_workspace.sh`、`exp_3/task8/course_build/scripts/01_prepare_tree.sh`、`exp_2/task4/runfix/motor_oen_fix.patch`）作为来源证据保留。
- 课程与历史证据：`exp_2/task4/runfix/RUN_FIX_REPORT.md`、`exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md`、`exp_3/task6/REPORT.md`、`exp_3/task6/HARDWARE_REQUIREMENTS.md`、`exp_3/task8/README.md`、`exp_3/task8/firmware/README.md` 与 `openspec/WORK_STATUS.md` 保留原样；综合产物使用 `route_car` 前缀，与 `course_*`/`task8_*` 历史固件分开。
- 交付路径：构建脚本 `firmware/scripts/`；产品定义 `firmware/product/route_car/`；源码 `firmware/src/`；补丁 `firmware/patches/`；综合产物 `dist/firmware/route_car.{bin,elf,hex,map}`、`dist/firmware/manifest.json` 与 `SHA256SUMS`；窗口 `tools/route_editor/`；测试 `tests/`；示例 `examples/`；证据 `evidence/host/`、`evidence/build/`、`evidence/hardware/`。
- 已知历史状态：MQ-2 与 PM2.5 已由用户实板确认采集，光照满量程与 BME280 连续采集问题保留为历史记录；task8 `OsMemFree check error` 在回收路径未定位，01–06 固定资源生命周期在连续任务中复核。

## Goals / Non-Goals

**Goals:**

- 交付可复现的单一 `route_car` 固件、manifest 与 SHA-256 清单，记录输入 hash、补丁、工具版本、构建退出码、内存与资源表。
- 统一主机测试入口并覆盖协议、路线、运动、任务、采样、窗口及模拟串口端到端闭环；示例路线与采样结果通过契约校验。
- 按 `docs/acceptance.md` 完成实板标定、1 米直线与 90° 转角各五次测量、直线/L 形/方形路线、脱线倒计时任务、采样与故障注入、连续 10 次任务验收。
- 将所有主机、构建与实板证据按目录归集并建立 run_id/路线/标定/固件 hash/主机版本/日志 session 关联；合同差异形成具体修改建议。
- 保持 `exp_2/`、`exp_3/` 课程源码与历史固件不变。

**Non-Goals:**

- 功能由 01–06 实现，07 负责构建、集成、验证与归集。
- 采样结果标注课程公式和未现场标定状态，课程历史证据保持原样。
- 供电、复位线路和机械参数按验收文档量测与记录。
- 本轮交付为计划文件，软件实现与实板操作列入 tasks.md。

## Decisions

### 1. 单一 product 与可复现构建

- 01 建立 `route_car` 单入口、单套板初始化、一份中断向量与链接堆边界；02–05 模块接入同一产品；06 窗口作为 `tools/route_editor/` 独立 Python 交付；07 在隔离 WSL 树以固定工具链和补丁序列构建。
- 构建脚本输出：`dist/firmware/route_car.bin`、`route_car.elf`、`route_car.hex`、`route_car.map`、`dist/firmware/manifest.json` 与 `SHA256SUMS`。manifest 字段与 01 定义一致：产品名、源码版本与输入树 hash、补丁列表与顺序、工具版本、构建命令与退出码、产物文件名/大小/SHA-256、RAM/Flash 占用、堆范围、线程栈/队列资源表、测试与实板记录索引。
- 发布构建关闭 `ROUTE_CAR_TEST_HOOKS`；05 的容量/超时注入测试构建单独输出到独立目录并标注测试参数，发布 `dist/firmware/route_car.*` 与 `dist/firmware/manifest.json` 仅包含发布产物。构建检查核对发布 ELF 仅含发布符号，课程独立 demo 入口排除在综合镜像之外。
- 静态检查项：`LOSCFG_SYS_HEAP_SIZE` 等于 `__heap_end-__heap_start` 且无固定 200 KiB 常量；USART1 PA9/PA10 为 115200 8N1 且 RX 开启；四个编码器 EXINT 向量为强符号；`route_car` 任务/轮运动/协议/采样入口符号存在；堆/栈/RAM 关系满足 `__heap_end ≤ __stack_limit ≤ _estack`；静态资源表覆盖 01 声明的全部线程、队列、锁、定时器；结果写入 `evidence/build/`（含 `foundation_check.json` 与 `resource_table.json`）。

### 2. 主机测试与模拟串口端到端

- 主机测试按 `tests/protocol/`、`tests/routes/`、`tests/motion/`、`tests/missions/`、`tests/sampling/`、`tests/editor/` 分层，统一入口脚本汇总运行并输出 JSON/文本结果到 `evidence/host/<类别>/`；06 的 `tools/route_editor/mock_mcu.py` 与 `tests/editor/test_mock_e2e.py` 提供可推进时钟的模拟下位机与模拟串口端到端测试，证据写入 `evidence/host/editor/`，07 复跑并核对跨 change 字段与完整流程。
- 模拟下位机支持可推进虚拟时钟、断开/重连、ACK 丢失与重复请求；06 窗口通过可注入传输层接入模拟串口；端到端流程覆盖：绘制/加载路线 → 保存路线 JSON（原子保存）→ 保存并执行（先保存后上传）→ BEGIN/POINT/COMMIT → EXECUTE 受理 → 2000 ms 倒计时 → 断开 USB → 执行完成 → 重连 STATUS/RESULT 读取同 run_id 摘要、采样与轨迹 → 叠图显示。
- 错误路径测试覆盖坏 CRC、超长帧、会话占用、请求冲突、ACK 丢失重试、重复 EXECUTE、STOP、保存失败停在上传前、串口断线重连、模拟端口打开参数（禁用 DTR/RTS 翻转）、采样超时/无效/记录满策略、轨迹抽稀与 `RESULT_CHANGED`。
- 示例：`examples/routes/` 提供直线、L 形、方形与含起点采样/停留/STOP 策略的版本化 JSON；`examples/results/` 提供对应示例采样与轨迹结果；`examples/calibration/calibration.example.json` 与 `tools/route_editor/calibration.py` 提供标定 JSON 示例与校验；统一解析器测试校验 `format_version=1`、整数单位、坐标 `[-2000,2000] mm`、2–32 点、相邻 ≥50 mm、dwell 0–10000、速度 50–200 mm/s、转向速率 5000–30000 mdeg/s、sample 布尔、route_crc 与标定 JSON 字段范围。

### 3. 实板验收流程与判据

- 实板顺序严格按 `docs/acceptance.md` 第 2–4 节：记录 MCU 完整料号/板型/四轮安装/底盘尺寸/轮径/电池与固件/标定版本；确认 GND 档运行、VDD 档烧录后切回 GND 并复位、各状态停车。
- 架空阶段：逐一手转四轮核对编码器计数与方向，再逐轮低 PWM 核对 FL/FR/RL/RR 与 M1..M4 映射、`motor_sign`、`encoder_sign`、最小起动 PWM 与停止行为；四轮均通过后落地。
- 标定与基准：记录并上传标定 JSON，字段含 `calibration_version`、四轮位置/电机/编码器映射、`counts_per_m`、转向等效几何、PWM 阈值、日期、地面、负载与固件 hash；落地后同条件完成 1 米直线五次（每次 `abs(纵向-1000) ≤100 mm` 且 `abs(横向误差) ≤100 mm`）与原地 90° 转角五次（每次 `abs(实测角-90) ≤10°`），超标保留原数据并重新完成完整五次。
- 路线与脱线：约 2×2 米场地测试直线、L 形、方形，记录每段到点、终点实际偏差、朝向、耗时与停止，方形记录累计漂移；脱线任务在收到 EXECUTE ACK 后 2 秒倒计时内拔 USB，电池供电完成并停车，接回读取同 run_id；覆盖 ACK 丢失、重复 EXECUTE、倒计时 STOP 与运行 STOP。
- 采样与故障：正常路点核对停车、200 ms 停稳、`dwell_ms`、采样字段与位姿时间戳；用 `ROUTE_CAR_TEST_HOOKS` 测试构建或等效受控注入验证 ADC 超时、记录满（128）、采样故障 CONTINUE/STOP 策略、`records_truncated`、`max_control_interval_us`、故障锁存与 `CLEAR_FAULT`/`CHECK` 恢复；轮速、控制周期、越线横向超差与停稳超时故障始终停车并转 `fault`；连续 10 次任务记录线程/队列/堆余量与峰值。
- 供电、复位与串口：记录插拔 USB、重新打开端口、VDD/GND 切换与复位时供电/复位线路量测结果；串口参数为 USART1 PA9/PA10、115200、8N1、无流控；烧录软件、窗口与 VS Code 监视器切换前释放端口占用。

### 4. 证据组织与合同核对

- 目录结构：`evidence/host/{protocol,routes,motion,missions,sampling,editor}/` 保存主机测试命令、退出码、用例计数与日志，其中 `evidence/host/editor/` 包含模拟串口端到端结果；`evidence/build/` 保存构建日志、`manifest.json` 副本、`foundation_check.json`、`resource_table.json`、静态检查与 MAP/堆/资源表；`evidence/hardware/{foundation,calibration,motion,missions,sampling,serial,editor}/` 保存 01 的供电/DTR/RTS 量测、标定与实测表、原始图片/视频引用、串口 session 与关键行索引。
- 实测表按 `docs/acceptance.md` 第 3 节模板填写到 `evidence/hardware/calibration/`，标明固件 hash 与标定版本；每次运行在 `evidence/index.json` 登记 `run_id`、路线 JSON、标定 JSON、固件 hash、主机版本、日志 session 与证据路径。
- 轨迹与采样图标注：计划路线与编码器估计轨迹分开标注；采样值注明 ADC 原始值、课程换算值、公式标识与 `course_uncalibrated` 标定状态。
- 串口日志调查按仓库 Agent Log CLI 流程：先 `sessions`，再 `search` 正则 `panic|error|assert|watchdog|reset|fail|disconnect`，命中运行 `context`；日志 session、命中与上下文索引写入 `evidence/hardware/`，不直接占用 COM 口。
- 合同核对：以 `docs/contracts.md` 逐节建立“条款 → 实现 change/spec → 测试/证据”矩阵，写入 `evidence/contract-review.md`；发现差异记录条款、实现现状、影响 change 与修改建议并提交公共合同维护方，未记录差异不判为通过。

## Risks / Trade-offs

- [四轮映射/方向与标定误差影响实板指标] → 架空逐轮核对电机与编码器映射、方向、计数与最小 PWM，四轮通过后落地；标定 JSON 带版本与固件 hash，超标试次保留并重测完整五次。
- [USB 拔线与复位线路导致倒计时或结果丢失] → 03/06 保留 run_id 与断线重连查询，脱线测试量测供电和复位线路；ACK 丢失、重复 EXECUTE、倒计时 STOP 与运行 STOP 分别记录。
- [主机测试不能替代真实时序、电气与运动测量] → 主机/交叉编译/实板证据分开记录；实板量测控制周期、PC8 280 µs/23 µs/10 ms 波形、电机停止、供电与复位，尺量并记录地面与负载条件。
- [综合镜像 RAM/堆余量在多模块叠加后不足] → 04/05 结果与采样数据约 12.5 KiB、线程栈与 4 × 48 字节采样队列登记 01 资源表；07 检查 MAP、堆边界与运行余量，连续 10 次任务记录峰值。
- [测试注入构建与发布构建混淆] → `ROUTE_CAR_TEST_HOOKS` 仅用于单独测试构建并记录标识，发布 manifest `test_hooks` 为空、ELF 静态检查仅见发布符号，发布产物限定为发布构建。
- [证据缺项或保留占位数据] → 逐项对照 `docs/acceptance.md` 清单与目录结构检查，实测表填写真实数值；未验证项单独列出真实状态与原因，`evidence/index.json` 校验每项关联字段存在。
- [课程历史产物被覆盖或混用] → 构建在隔离 WSL 树执行，输出限定在 `dist/firmware/route_car.*`；交付前核对 `exp_2/`、`exp_3/` 路径与哈希未变。
- [串口/烧录端口争用与日志丢失] → 烧录软件、窗口、VS Code 监视器轮流持有端口并在切换前释放；窗口禁用 DTR/RTS 自动翻转；日志通过 Agent Log CLI 读取已有 session。

## Migration Plan

- 保留课程固件。按 01→02/03→04/05→06 的顺序汇入 `route_car` 与 `tools/route_editor/`；07 在 01–06 主机测试通过后执行综合构建、主机端到端、示例校验、实板验收与证据归集。
- 部署步骤：构建发布 `route_car` 并生成 manifest/SHA256SUMS 与静态检查 → 运行主机回归与模拟串口端到端 → 完成实板识别/架空标定/五次基准测量/路线与脱线任务/采样与故障/连续 10 次任务 → 填写实测表、关联索引与合同核对记录 → 冻结交付。
- 回退策略：保留上一版 `dist/firmware/route_car.*`、manifest 与匹配标定 JSON；综合验收失败时恢复上一版产物与标定并重新完成受影响的验收项；课程 `exp_2/`、`exp_3/` 历史固件与记录保持原样。
