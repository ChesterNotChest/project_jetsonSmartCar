# Tasks

## 1. 构建、打包与示例软件

- [x] 1.1 核对 01–06 模块与补丁均已接入 `firmware/product/route_car/` 与 `firmware/src/`，在隔离 WSL 工作树执行 `firmware/scripts/prepare_workspace.sh` 与 `firmware/scripts/build_route_car.sh` 生成 `dist/firmware/route_car.{bin,elf,hex,map}`、`dist/firmware/manifest.json` 与 `dist/firmware/SHA256SUMS`；验证构建退出码 0、产物非空、哈希与清单一致且发布 ELF 仅含发布符号（`ROUTE_CAR_TEST_HOOKS` 关闭）。
- [x] 1.2 运行 `firmware/scripts/verify_foundation.py` 与综合静态检查：核对 `LOSCFG_SYS_HEAP_SIZE` 由 `__heap_start/__heap_end` 相减、无固定 200 KiB 常量、USART1 PA9/PA10 115200 8N1 且 RX 开启、四个编码器 EXINT 强向量、单一入口、`route_car` 任务/运动/协议/采样/标定/Flash 存储符号、线程/队列/锁/定时器资源表、96 KiB RAM/堆边界、Flash 252 KiB 程序上限与 `0x0803F000`/`0x0803F800` 保留页无重叠；检查报告 `foundation_check.json`、`resource_table.json` 与 MAP 摘要保存到 `evidence/build/`。
- [x] 1.6 增加 Flash 持久化与启动自动加载构建/链接检查：模拟镜像越界超过 252 KiB、段进入 `0x0803F000..0x08040000`、保留区符号缺失时链接或检查非零失败；核对 manifest 记录 `flash_limit_bytes=258048`、保留区地址/页大小/槽数、`flash_store` 与启动自动加载调用符号，以及发布构建仅含发布符号；结果保存到 `evidence/build/`。
- [x] 1.3 核对 06 在 `examples/routes/` 提供的直线、L 形、方形及含起点采样/停留/STOP 策略版本化路线 JSON、`examples/results/` 示例采样与轨迹结果以及 02 的 `examples/calibration/calibration.example.json`，运行 `tests/editor/test_route_examples.py` 与 `tests/editor/test_calibration_editor.py` 等主机解析/校验测试，验证路线 `format_version=1`、整数单位、坐标范围、2–32 点、相邻 ≥50 mm、dwell、速度、转向速率、sample 布尔、按上传 route_id 计算的 route_crc 及标定 JSON 字段范围/上传序列全部通过，测试记录保存到 `evidence/host/editor/` 与 `evidence/host/motion/`。
- [x] 1.4 在干净隔离树重复构建并比较 manifest 的输入 hash、补丁、工具版本与产物哈希，核对 `dist/firmware/SHA256SUMS` 校验通过，同时校验 `exp_2/`、`exp_3/` 课程源码与历史固件哈希未变；复现记录保存到 `evidence/build/`。
- [x] 1.5 建立 `evidence/contract-review.md` 合同核对矩阵，将 `docs/contracts.md` 各条款映射到实现 change/spec、测试与证据，逐项核对字段、单位、2 秒倒计时、状态机、RAM、stop-turn-drive、MQ2/PM2.5、故障码与分页；差异记录条款、现状、影响 change 与修改建议并归集到本仓库合同核对表，验证每条差异均有记录与建议。

## 2. 主机与模拟端到端验证

- [x] 2.1 统一主机测试入口覆盖 `tests/protocol/`、`tests/routes/`、`tests/motion/`、`tests/missions/`、`tests/sampling/`、`tests/editor/`，运行全套回归并保存命令、退出码、用例计数与日志到 `evidence/host/{protocol,routes,motion,missions,sampling,editor}/`；验证所有类别通过且可重复执行，包含 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG`、双页 Flash 失败保留旧页、启动自动加载与首次向导/启动/诊断/历史 USB 回归测试。
- [x] 2.2 运行 06 的 `python -m unittest discover -s tests/editor -p "test_*.py" -v` 与模拟串口端到端测试：可推进时钟与 `tools/route_editor/mock_mcu.py` 接入窗口传输层，覆盖“连接启动诊断 → 首次向导测轮/距离/角 → CHECK 与显式 SAVE → 复位自动加载 → 保存路线 → 本地原子保存 → 上传 → COMMIT → EXECUTE 受理 → 2000 ms 倒计时 → 默认 USB 连接执行完成并读取同 run_id 摘要/采样/轨迹 → 叠图显示”，以及可选脱线断开/重连分支；验证保存失败停在上传前、ACK 丢失、重复 EXECUTE、STOP、坏 CRC、会话占用、端口禁用 DTR/RTS、`SAVE` 前置条件/`FLASH_IO`、`LOAD` 无记录 `NO_SAVED`、`DEFAULTS`/`DIAG` 与断线重连均符合合同，结果保存到 `evidence/host/editor/`。
- [x] 2.3 用 C/Python/窗口共用测试向量核对合同 `SUMMARY`/`SAMPLES`/`TRACE` 字段与 `RESULT_CHANGED` 版本行为、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 字段顺序与 CAL1/Flash 记录 schema/len/generation/CRC/commit 布局，验证大写 kind、运行中 BUSY、终态稳定分页、窗口计划路线与编码器估计轨迹分别标注、采样显示 ADC 原始值/课程换算值/标定状态且分页 limit 1–8 正确；核对报告保存到 `evidence/host/editor/`。
- [x] 2.4 执行历史 USB 与默认连接综合回归：在主机模拟 DTR/RTS 电平组合、端口打开/关闭、USB 插拔、默认 USB 保持连接全流程与可选脱线分支、空/同/异 token 重连、MCU 复位后路线清空但 Flash 标定自动加载保持 `calibrated=1`；验证窗口不重复上传标定、结果与 `DIAG` 关联正确，记录保存到 `evidence/host/protocol/` 与 `evidence/host/editor/`。

## 3. 实板标定与基准运动任务

- [ ] 3.1 在实板记录 MCU 完整料号、板型、四轮安装、底盘尺寸、轮径、电池与固件/标定版本；软件主机测试、ARM 构建与 DSH 复查完成后按 VDD 档集中烧录最终综合 `route_car` 一次并切回 GND 档复位，核对 01 的 `evidence/hardware/foundation/power_usb.md` 与 `dtr_rts_findings.json`，复测综合固件下插拔 USB、重新打开端口与 VDD/GND 切换的供电和复位线路行为，确认空闲、复位时四轮停车及 Flash 保留区诊断；补充记录保存到 `evidence/hardware/foundation/` 与 `evidence/hardware/calibration/`。
- [ ] 3.2 架空四轮经窗口首次向导完成逐轮手转编码器核对与 `RAW`/`WHEEL` 测试，确定 FL/FR/RL/RR 与 M1..M4 映射、`motor_sign`、`encoder_sign`、最小起动 PWM 与停止行为；保存含 `calibration_version`、`counts_per_m`、转向等效几何、PWM 阈值、日期、地面、负载与固件 hash 的标定 JSON，`CHECK` 通过后显式 `CALIBRATE SAVE`；复位核对启动自动加载 `calibrated=1`、`DIAG` 的 schema/len/generation/slot/CRC 与参数读回一致，补测 `LOAD`、`DEFAULTS` 不写 Flash 与写失败旧页保留；验证四轮均通过后再落地，记录保存到 `evidence/hardware/calibration/`。
- [ ] 3.3 在最终 `route_car` 综合固件、标定 JSON、Flash 保存配置、地面与负载条件下完成首次向导距离/角测量迭代，并核对或复测 02 的五次 1 米直线与五次原地 90° 转角记录，按验收模板记录每次纵向距离、横向误差、实测角、固件/标定版本与 Flash generation；验证每次直线 `abs(纵向-1000) ≤100 mm`、`abs(横向误差) ≤100 mm`，每次转角 `abs(实测角-90) ≤10°`，超标试次保留并完成新的连续五次；实测表保存到 `evidence/hardware/motion/`。
- [ ] 3.4 在约 2×2 米场地默认保持 USB 连接执行直线、L 形与方形路线，按停车→原地转向→直行→到点停车顺序核对每段输出与到点，记录每段到点、终点实际偏差、朝向、耗时、停止与方形路线累计漂移，并关联 run_id、路线 JSON、标定 JSON、固件 hash、Flash generation 与日志 session；记录保存到 `evidence/hardware/missions/`。

## 4. 实板脱线、采样与稳定性验收

- [ ] 4.1 默认保持 USB 连接执行完整任务：窗口保存并执行、收到 EXECUTE 受理 ACK 后完成 2 秒倒计时、路线执行、终点停车与同一 run_id 摘要/采样/轨迹回读；补测 ACK 丢失、重复 EXECUTE、倒计时 STOP、运行 STOP 与终态同路线更大 run_id 重新摆原点朝 +Y 确认执行；可选脱线验收单独在 2 秒倒计时内拔出 USB，车辆由独立电池完成并在终点停车，接回读取同一 run_id；验证状态、停车、清空上次结果/重置位姿与同 run_id 关联，全部记录到 `evidence/hardware/missions/`。
- [ ] 4.2 实板默认 USB 连接验证采样点停车、200 ms 停稳、`dwell_ms` 与 MQ-2/PM2.5 采集，量测 PC8 低脉宽 280 µs、恢复点 23 µs、9680 µs 恢复期与约 10 ms 周期，核对 gas_adc/gas_permille/gas_quality、pm_adc/pm_course_milli/pm_quality 与时间/位姿；使用 `ROUTE_CAR_TEST_HOOKS` 测试构建或受控注入验证 ADC 超时、记录满（128）的 CONTINUE/STOP 采样策略，以及编码器停滞、控制周期过载、`ENDPOINT_MISS`、`SETTLE_TIMEOUT` 始终停车并转 fault、`CLEAR_FAULT`/`CHECK` 恢复受理与 `records_truncated`、`max_control_interval_us` 记录；记录保存到 `evidence/hardware/sampling/`。
- [ ] 4.3 实板连续执行 10 次任务（含采样与结果回读，默认保持 USB 连接），每次后记录线程、队列、堆与栈余量及峰值、Flash generation 与 `DIAG`，核对停止后重新上传路线并可再次执行；验证无 panic、assert、watchdog、复位与堆错误，记录与关键日志行索引保存到 `evidence/hardware/missions/`。
- [ ] 4.4 实板对照运行任务回读大写 `kind=SUMMARY/SAMPLES/TRACE` 与图显示，核对合同字段顺序、`max_control_interval_us`、计划路线与估计轨迹分别标注、采样原始值/换算值/标定状态、运行中 RESULT 返回 BUSY、终态分页 END/next_offset/total、同 run_id 重连、新任务替换 RESULT_CHANGED、复位后自动加载标定与历史 USB 回归；记录请求响应、截图/视频引用与日志 session 到 `evidence/hardware/`。

## 5. 交付证据与验收归集

- [ ] 5.1 建立 `evidence/index.json` 关联每次运行与主机/构建条目：run_id、路线 JSON、标定 JSON、固件 hash、Flash generation/schema/len/CRC、主机版本、日志 session 与证据路径；按 `evidence/host/`、`evidence/build/`、`evidence/hardware/` 目录结构补齐全部测试与测量记录，实板测量完成后确认实测表无“待测/待填”占位，未验收项保持未勾选并列出真实状态与原因。
- [ ] 5.2 按 `docs/acceptance.md` 第 4 节与 Agent Log CLI 流程检查全部实板日志 session、panic/error/assert/watchdog/reset/fail/disconnect 检索与上下文索引，确认端口由烧录软件、窗口或监视器轮流持有且切换前释放；将最终验收摘要、证据清单、固件 hash/标定版本/Flash 诊断、单次集中烧录记录与合同差异建议写入 `evidence/acceptance-summary.md` 并核对与 `dist/firmware/manifest.json` 一致。
