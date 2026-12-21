> 原始审查快照；后续修正和交付复核见 [resolution.md](resolution.md)，最终构建与测试状态见 [证据索引](../index.json)。

# 软件交付完成矩阵与剩余缺口审计

审计对象：`project/openspec/changes/01..07/tasks.md`、`project/firmware/src/**`、`project/firmware/scripts/**`、`project/tests/**`、`project/tools/route_editor/**`、`project/evidence/**`、`project/docs/contracts.md`。
快照说明：父代理与各实现代理仍在并发修改；本文件按撰写时工作树逐项核对。未修改任何 `tasks.md` 勾选状态。

## 1. 优先补齐的剩余代码/验证缺口

| 优先级 | 缺口 | 证据 |
| --- | --- | --- |
| P0 | 最终 ARM 镜像落后于源码：`firmware/src/serial/{route_service,protocol_port}.c`、`platform/flash_store.c`、`motion/calibration.c`、`mission/{mission_hal,polyline_mission}.c` 修改时间 04:26–04:28，而 `dist/firmware/manifest.json`、`route_car.bin`、`evidence/build/integrated-build-current.log` 为 01:34（BUILD_OK `db598cb7...`） | 最终重建、重新运行 `verify_foundation.py`、更新 `dist/firmware/*` 与 `evidence/build/*` |
| P0 | 当前镜像 Flash 余量仅 4096 B：`route_car.bin=251388 B`，`_flash_end=0x0803E000`（253952 B），252 KiB 上限 258048 B；新增修复/符号需在最终链接后复核 | `dist/firmware/manifest.json` `memory.flash`、`evidence/build/foundation_check.json` |
| P0 | 07 统一一键验证已能跑通 WSL 8 门禁但尚未覆盖全部软件门禁与交付打包：`tests/run_all.py` 覆盖 foundation/motion/storage/sampling/protocol/missions/interop/build_tools，`evidence/host/integrated/result.json` 已生成且 `passed=true`（8/8 exit 0）；不含 `tests/editor`、最终 `prepare+build+verify` 和交付打包；输出只写 `evidence/host/integrated/`；`tests/routes/` 目录缺失；`evidence/host/{protocol,routes,motion,missions,sampling}/` 与 `evidence/hardware/**` 未建 | `tests/run_all.py`、`evidence/host/integrated/result.json`；缺 `tests/routes`、`evidence/host` 分类目录、`evidence/index.json`、`evidence/contract-review.md`、`evidence/acceptance-summary.md` |
| P0 | `ROUTE_CAR_TEST_HOOKS` 测试镜像构建链缺失：`sensor_adc.c` 有测试钩子，但 `firmware/scripts/route_car_build.py` 固定 `"test_hooks": []`，无传递 `-DROUTE_CAR_TEST_HOOKS` 的参数/独立产物/测试构建 manifest；`tests/sampling/run_tests.sh` 只在主机单测用宏 | 缺测试构建脚本/产物与发布版/测试版双镜像检查，阻塞 05 3.2、05 4.2、07 1.6 |
| P0 | 资源表未纳入 04/05 静态缓冲：`firmware/src/platform/route_car_resources.json` 的 `buffers` 只有 `rx_ring`，`static_budget_estimate.static_total_bytes=12416` 未包含路线/段表/结果轨迹/128 条采样等约 12.5 KiB；`route_car_resources.h` 资源枚举仍为 01 基线 13 项 | 04 2.1、05 2.1、07 1.2 的资源表/MAP 预算证据不完整；`evidence/build/resource_table.json` 同源 |
| P0 | `verify_foundation.py` 对反汇编/保留区的检查不完整：只检查 `_flash_end <= 0x0803F000` 和 `__calibration_start/end` 符号，未显式拒绝位于 `0x0803F000..0x08040000` 的独立段；未检查电机/编码器/标定/Flash/任务/采样运行符号、OEN 屏蔽字、`board_park_motors` 初始停车调用；`manifest.json` 只有 `memory.flash.limit_bytes`，无 `flash_limit_bytes`/`calibration_region` 字段 | `firmware/scripts/verify_foundation.py:36,203-208,816-840,1030-1055`；`route_car_build.py:615-633,719`；`tests/build/test_verify_and_manifest.py` 也无越界/重叠/缺保留区符号失败用例 |
| P1 | 任务点名的若干测试/源码路径不存在，按当前文件名无法逐字对应任务：`tests/motion/test_calibration_file.py`、`tests/motion/test_calibration_persist.c`（实际在 `tests/storage/`）、`tests/missions/test_mission_state.c`（实际为 `test_mission.c`）、`tests/sampling/test_result_samples.c`、`firmware/src/serial/calibrate_service.{c,h}`（功能分散在 `protocol_port.c`/`route_service.c`/`platform/calibration_persist.c`）、`firmware/patches/0003-motor-oen-cctrx.patch`（实际只有 `0003-calibration-flash-reservation.patch`） | 逐项矩阵中标注；需要补文件或把任务描述与真实路径对齐 |
| P1 | `calibration_diag.c` 只调用 `calibration_command()`，`SAVE`/`LOAD`/`DEFAULTS`/`DIAG` 返回 `BAD_ACTION`；`tests/motion/test_calibration_diag.py` 与 `tests/motion/calibration_diag.py` 无这四个动作的本地诊断入口/向量；`tests/protocol/fixtures/protocol_v1.json` 有 `CALIBRATE_*` 响应字段但无 CAL1 126 字节布局/C 侧固定向量断言 | 02 3.4/3.5/4.1；`calibration_diag_execute()` 与 `calibration.c` 动作表缺少持久化动作；`tests/protocol/test_protocol_fixtures.py` 只断言 SAVE/LOAD/DEFAULTS 字段 |
| P1 | 04 几何/轨迹测试与任务要求有缺口：`test_mission.c` 只覆盖直线/L/四点回路，缺任务要求的四象限/坐标轴/负坐标/45°、`350000→10000`、`90000→0`、31 段上限及 ≤1 mm/≤1 mdeg 精度直接断言；`test_result_store.c` 未断言 600 点压缩时原最新点保留；`protocol_v1.json` 有 `summary_fields`/`trace_fields`/`summary_example`，缺完整 TRACE/SAMPLES 记录固定向量和 C 侧读取 fixture 的测试 | 04 1.2/1.3/1.7；`polyline_mission.c:244-281` 使用 `sqrt/atan2`，无独立几何单测文件 |
| P1 | 05 采样记录结构与向量缺口：`sample_record_t` 36 字节布局、`flags`（bit0/1-2/3-4）、`SAMPLE_TIMEOUT/INVALID/CAPACITY` 与 `result_store_read_sample_page` 的契约断言分散，缺 `tests/sampling/test_result_samples.c`；`protocol_v1.json` 只有 `sample_fields`/公式表，无完整 36 字节样本记录向量；C 侧未消费 fixture | 05 1.5/1.6；`tests/missions/test_result_store.c:110-181` 未断言 `sizeof(sample_record_t)==36` 与 flags |
| P1 | 06 Windows 启动依赖未闭环：项目无 `requirements.txt`/`pyproject.toml`/依赖清单；`project/start_ui.ps1` 在非 Mock 模式只 `import serial` 后警告仍启动，且候选失败后回退系统 `python`/`py` 时未验证 Tkinter/pyserial；`start_ui.cmd` 直接启动 PowerShell；`.venv/` 被 `.gitignore:16` 忽略 | 新机器缺 pyserial 时窗口打开但连接抛 `NO_PYSERIAL`；建议 launcher 强制检查/给出安装并退出非零，或提供依赖清单/一键建 venv |
| P1 | 06 主窗口/实板证据不完整：`evidence/host/editor/result.json` 记录 113 项 `OK`（2026-12-21T20:27Z，`.venv\Scripts\python.exe`），当前 `tests/editor/test_*.py` 的 `def test_` 计数为 120（新增 `test_real_c_controller.py` 5 项）；`evidence/build/editor-tests-current.log` 仍是旧的 83 项含 2 失败日志；任务要求的手工 `--mock` 流程记录/截图未归档 | 最终重跑 120 项并归档 `evidence/host/editor/`；清理旧失败证据或标明版本；补手工流程记录 |
| P1 | 03 STOP 响应优先级：运动 STOP 已在下一周期生效（`test_route_service.c` 与集成测试通过），但 STOP 响应仍与普通控制响应共用 8 项控制队列与 deferred 队列；极端 TX 拥塞时响应仍可能被丢弃/延迟，仅依赖客户端重试 | `route_service.c` STOP 响应路径、`integration-review.md` F6；缺确定性 STOP 响应优先级测试 |
| P2 | 03 实际 `uart1_port` RX 环形缓冲与协议层联合测试缺口：`tests/protocol/test_route_service.c` 用 `host_sim` 虚拟字节通道，`tests/integration/pipe_mcu.c` 用虚拟 UART，真实 `uart1_port.c` 只由 `tests/foundation/test_uart_port.c` 单独编译 | 03 1.1 的“读取 01 环形缓冲/溢出并接入解析线程”缺一个直接链接 `uart1_port.c` + `route_service.c` 的主机测试 |
| P2 | 文档滞后：`firmware/README.md:13,26` 仍只列“堆边界、USART1 双向桥接”两个补丁；`firmware/scripts/README.md:20-21` 补丁表无 `0003-calibration-flash-reservation.patch`，未说明 252 KiB/保留页与测试镜像流程 | 需同步补丁表、Flash 保留页、最终集中烧录与测试构建说明 |
| P2 | 01 启动/故障注入验证：`test_startup.c` 覆盖 13 个创建失败点、3 个模块初始化失败与 LED/停车；`test_heap_link.c` 用坏链接符号运行期失败，未验证堆超限链接期阻断；`test_startup.c` 用测试桩覆盖 `route_car_motion_init/serial/sampling`，未断言 `route_car_calibration_restore`/`flash_store_at32_init` 调用顺序与 Flash 初始化失败路径 | 01 1.2/3.6/4.2；缺启动顺序/标定恢复集成断言 |

## 2. 逐项完成矩阵（软件项）

状态含义：`有证明`＝源码/测试/日志齐备且当前快照可见；`部分`＝实现存在但任务要求的测试、文件、证据或最终构建缺一项以上；`缺证据`＝实现/测试有，指定证据路径或最终日志缺；`待软件补齐`＝代码或测试本身缺。所有任务保持未勾选。

### 01-establish-controller-foundation

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 单一产品/入口/目录 | 有证明（最终重建待做） | `firmware/product/route_car/{BUILD.gn,config.json,ohos.build,hals/}`、`firmware/src/app/route_car_main.c:42-79`、`tests/build/test_product_sources.py`、`evidence/build/foundation_check.json` 的 `layout_*`/`single_route_car_app_feature_entry` | 最终 `build_route_car.sh` + `verify_foundation.py` 重跑；当前构建早于 04:28 源码 |
| 1.2 板级初始化/停车/LED/ELF 核对 | 部分 | `platform/board_init.c`、`tests/foundation/test_startup.c`（`board_and_heap_helpers`、`success_startup_periodic`）、`tests/foundation/run_tests.sh`、`evidence/build/foundation-current.log` | `verify_foundation.py` 无 `board_park_motors`/`Motor_Stop` 反汇编核对项；无启动失败时 Flash 恢复相关断言 |
| 1.3 补丁/隔离树准备 | 有证明 | `firmware/patches/0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch`、`0003-calibration-flash-reservation.patch`、`firmware/scripts/prepare_workspace.sh`、`route_car_prepare.py`、`tests/build/test_prepare_workspace.py`、`evidence/build/prepare-current.log`（PREPARE_OK） | 无（最终重建时复跑） |
| 1.4 构建/产物/manifest | 部分 | `firmware/scripts/build_route_car.sh`、`route_car_build.py`、`tests/build/test_verify_and_manifest.py`、`evidence/build/integrated-build-current.log`、`dist/firmware/*` | 最终重建与当前源码不一致；manifest 无显式 `flash_limit_bytes`/`calibration_region` |
| 1.5 firmware README | 部分 | `firmware/README.md`、`firmware/scripts/README.md` | 两份 README 未列 `0003-calibration-flash-reservation.patch`、252 KiB/保留页/Flash 持久化与最终集中烧录；需同步后按文档复跑 |
| 2.1 静态资源表 | 有证明 | `platform/route_car_resources.{c,h,json}`、`tests/foundation/test_resources.c`、`evidence/build/resource_table.json` | 04/05 新增缓冲/队列未回写资源表（见 P0） |
| 2.2 启动创建/运行期不回收 | 有证明 | `route_car_resources.c:300-346`、`tests/foundation/test_resources.c`（含 13 个失败注入点）、`verify_foundation.py` 无动态创建检查、`evidence/build/foundation-current.log` | 最终重建后的反汇编/符号检查 |
| 2.3 堆边界/MAP/预算 | 有证明 | `board_init.c:195-213`、`verify_foundation.py` `heap_and_stack_linker_boundaries`、`tests/foundation/test_heap_link.c`、`evidence/build/foundation_check.json` | `test_heap_link.c` 测试运行期坏链接符号失败，不是链接期阻断用例；最终构建重跑 |
| 2.4 platform README | 有证明 | `firmware/src/platform/README.md`、`tests/foundation/test_resources.c` 预算测试 | 资源表更新后需同步 README |
| 3.1 USART1 初始化/RX 环 | 有证明 | `serial/uart1_port.c`、`tests/foundation/test_uart_port.c`（7 用例）、`evidence/build/foundation-current.log` | 无 |
| 3.2 USART1 TX 有界/完成计数 | 有证明 | `uart1_port.c`、`tests/foundation/test_uart_port.c`（`tx_bounded_completion`/`tx_partial_accept`/`tx_completion_is_tdc_based`） | 无 |
| 3.3 资源冲突检查报告 | 部分 | `route_car_resources.py:578-642`、`verify_foundation.py` 的 `resource_table_exported_and_valid`/`resource_table_usart1_pins_and_vector`/`no_usart2_dma_console_strong_handler`/`exint_vectors_consistent_with_phase_01_reservation`、`evidence/build/{foundation_check,resource_table}.json` | 无独立“冲突检查报告”文件；无重复初始化/重复引脚冲突的负向测试；当前 `foundation_check` 生成于 01:34 旧镜像 |
| 3.4 serial README | 有证明 | `firmware/src/serial/README.md`、`tests/foundation/test_uart_port.c` | 无 |
| 3.5 Flash 保留页/双页后端 | 部分 | `0003-calibration-flash-reservation.patch:4-13`（252K + CALIBRATION 4K + ASSERT）、`platform/flash_store*.{c,h}`、`tests/storage/test_flash_store.c`（双槽/损坏/幂等/边界/9 中断）、`tests/storage/run_tests.sh`、`evidence/build/storage-tests-current.log` | 缺镜像越界/段落入保留区/缺 `__calibration_start/end` 的负向链接或校验失败测试；`flash_store_at32.c` 保留区越界拒绝无主机测试；缺 `evidence/build` 对应验证报告；当前 `verify_foundation.py` 不检查段地址落入保留区 |
| 3.6 启动 Flash 初始化/自动加载 | 部分 | `platform/calibration_persist.c:26-33`、`platform/route_car_hooks.c:11-29`、`tests/storage/test_calibration_persist.c`（boot restore/generation/DUMMY?）、`evidence/build/storage-tests-current.log` | `test_startup.c` 用强桩覆盖模块初始化，未验证 `route_car_calibration_restore`/`flash_store_at32_init` 顺序及 Flash 初始化失败保持默认；任务要求的启动符号检查未在 `verify_foundation.py` 出现 |
| 3.7 历史 USB 主机回归 | 缺证据 | `tests/editor/test_usb_regression.py`（5 用例，含 DTR/RTS 两阶段打开、默认连接、可选脱线重连、USB 插拔、复位保留 Flash）、`evidence/host/editor/unittest.log` | 任务要求日志写到 `evidence/host/protocol/` 与 `evidence/build/`；`evidence/host/protocol/` 不存在；`evidence/build/editor-tests-current.log` 为旧的 83 项失败日志 |
| 4.1 主机测试汇总 | 部分 | `tests/foundation/run_tests.sh`、`tests/build/run_tests.sh`、`evidence/build/foundation-current.log`、`host-build-tests-current.log` | 构建测试日志为 01:30 旧日志；需随最终统一门禁重跑并归档 |
| 4.2 故障注入/测试钩子 | 部分 | `tests/foundation/test_startup.c`（13 失败创建 + 3 模块失败）、`tests/foundation/test_heap_link.c`、`verify_foundation.py` `release_build_has_no_test_hooks`、`tests/build/test_verify_and_manifest.py:400-405` | 无链接期堆超限阻断测试；无 `ROUTE_CAR_TEST_HOOKS` 测试镜像（见 P0）；最终发布 ELF 需重新检查 |
| 4.3 最终交叉编译/静态检查 | 待软件补齐 | `firmware/scripts/build_route_car.sh`、`verify_foundation.py`、`evidence/build/integrated-build-current.log` | 必须重建当前源码；补 `verify_foundation` 符号/保留区检查与 manifest 字段；核对 `exp_2/exp_3` 哈希并保存最终报告 |
| 5.1–5.4 实板 | 待用户实板 | 无证据目录 | 见第 3 节 01 项 |

### 02-calibrate-wheel-motion

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 电机 OEN/CCTRL 修复 | 部分 | `motion/motor_driver.{c,h}`、`motion/motor_driver.c` 校验 `0x1111/0x1100/0x0011`、`tests/motion/test_motor_driver.c`、`tests/motion/run_tests.py` 静态检查（无 `tmr_output_enable`/`brk_bit`）、`firmware/patches/0003-calibration-flash-reservation.patch`（非 OEN 补丁） | 缺任务要求的 `firmware/patches/0003-motor-oen-cctrx.patch`；`verify_foundation.py` 无 CCTRL 屏蔽字/OEN 反汇编与“初始化失败未创建驱动线程”交叉编译检查 |
| 1.2 原始脉冲/换向/停车/映射 | 部分 | `motor_driver.c`、`tests/motion/test_motor_driver.c`、`tests/motion/test_wheel_map.c`；`run_tests.py` | 缺交叉编译 ELF 对通道映射/饱和写入的显式检查；最终构建待做 |
| 1.3 编码器强向量/符号/读清 | 部分 | `motion/encoder.c`、`tests/motion/test_encoder.c`、`tests/motion/run_tests.py` 静态检查强向量；`evidence/build/foundation_check.json` 显示 EXINT `strong_handler_present` | 最终 ELF `.isr_vector` 需随重建复核；`resource_table` 的 EXINT 状态若已更新需与 README/检查名一致 |
| 1.4 motion README 电机/编码器章节 | 有证明 | `firmware/src/motion/README.md` 第 1/2 节与测试命令、`tests/motion/run_tests.py` | 需补 `0003-motor-oen-cctrx.patch` 缺失说明或实际补丁 |
| 2.1 轮位映射/符号应用 | 有证明 | `motion/wheel_map.{c,h}`、`tests/motion/test_wheel_map.c` | 无 |
| 2.2 实际 dt/回绕/过载 | 有证明 | `motion/motion_control.c`、`tests/motion/test_motion_dt.c`（8/15/25 ms、2000 Hz、tick 回绕、连续过载） | 无 |
| 2.3 速度环/航向修正/接口 | 有证明 | `motion_control.c`（Q12、余数、`motion_cmd_straight`/`turn`/`stop`）、`tests/motion/test_speed_loop.c`（阶跃/饱和/死区/航向限幅/变 dt） | 无 |
| 2.4 里程计/麦轮几何 | 有证明 | `motion_control.c:240-388`、`tests/motion/test_odometry.c`（1 m、90°/180°/回绕/负坐标/5000 周期参考） | 无 |
| 2.5 motion README 闭环/里程计 | 有证明 | `firmware/src/motion/README.md` 第 3/5 节、`motion_control.h` 接口 | 无 |
| 3.1 标定模型/字段/CHECK | 有证明 | `motion/calibration.{c,h}`、`tests/motion/test_calibration.c`、`tests/protocol/test_route_service.c` | 无 |
| 3.2 台架动作/闭环动作/异步/超时 | 有证明 | `motion_control.c` 标定测试状态机、`tests/motion/test_calib_motion.c`（RAW/WHEEL/STRAIGHT/TURN/STRAIGHT_DISTANCE/TURN_ANGLE、测试超时、verified_mask、STOP、过载） | `verified_mask` 对四轮/转向方向的部分细节需按任务再核对测试断言；缺 `tests/motion` 日志归档 |
| 3.3 500 ms 无计数/故障恢复 | 有证明 | `motion_control.c`、`tests/motion/test_no_count.c`、`tests/motion/test_calibration.c` | 无 |
| 3.4 CALIBRATE 分发/本地诊断/向量 | 待软件补齐 | `serial/protocol_port.c`、`serial/route_service.c`、`motion/calibration_diag.{c,h}`、`tests/motion/calibration_diag.py`、`tests/motion/test_calibration_diag.py`、`tests/protocol/fixtures/protocol_v1.json` | 缺 `firmware/src/serial/calibrate_service.{c,h}`；`calibration_diag` 不能执行 `SAVE/LOAD/DEFAULTS/DIAG`；`test_calibration_diag.py` 未覆盖这四个动作；fixture 缺 CAL1 126 B 布局/C 侧断言 |
| 3.5 motion README 标定协议/台架章节 | 部分 | `firmware/src/motion/README.md` 第 1.3/1.4/5/6 节、`tests/motion/run_tests.py`、`tests/motion/calibration_diag.py` | README 动作清单未列 `SAVE/LOAD/DEFAULTS/DIAG`；本地诊断无法跑持久化流程；缺 `evidence/host/motion/` 日志 |
| 3.6 CAL1 导出/Flash 动作 | 部分 | `motion/calibration.c:450-618`（126 B/114 B 载荷/CRC32）、`platform/calibration_persist.c`、`platform/flash_store.c`、`tests/storage/test_calibration_persist.c`、`tests/storage/test_flash_store.c`、`evidence/build/storage-tests-current.log` | 任务要求的 `tests/motion/test_calibration_persist.c` 不存在（实际在 `tests/storage/`）；测试缺 `LOAD` 空 Flash 返回 `PERSIST_EMPTY`/`NO_SAVED`、`DEFAULTS` 后 Flash 字节不变、`RUNNING` 测试归一化、`reserved0`/字段越界/故障保留规则；`DIAG` 多余参数只在 `route_service` 拦截，`calibration_persist_command` 平台入口不校验参数（`protocol_port.c` 直通路径） |
| 3.7 启动自动加载/CAL1 导入 | 部分 | `platform/calibration_persist.c:9-33`（`flash_store_at32_init`→`flash_store_load`→`calibration_import_blob`，清 test 为 IDLE）、`tests/storage/test_calibration_persist.c:29-58`、`tests/integration/test_interop.py` 重启自动加载 | 未见任务要求的测试路径 `tests/motion/test_calibration_persist.c`；缺 RUNNING/保留故障/载荷越界/两页均坏错误码的独立固件主机测试（部分由集成测试覆盖） |
| 4.1 calibration.py/JSON 校验 | 部分 | `tools/route_editor/calibration.py`（schema、`build_upload_actions`、`compare_get_readback`、`parse_diag_payload`）、`examples/calibration/calibration.example.json`、`tests/editor/test_calibration_editor.py`、`tests/editor/test_route_examples.py` | 任务要求的 `tests/motion/test_calibration_file.py` 不存在；C/Python 共用 CAL1/DIAG 固定向量未落 fixture |
| 4.2 motion 主机测试归档 | 缺证据 | `python tests/motion/run_tests.py`、`tests/storage/run_tests.sh` | `evidence/host/motion/` 不存在；`run_tests.py` 不含 persistence/storage 测试；需最终统一门禁日志与用例计数 |
| 4.3 交叉编译/ELF 检查 | 部分 | `firmware/src/BUILD.gn`、`evidence/build/foundation_check.json`（EXINT strong）、`integrated-build-current.log` | 构建早于 04:28；`verify_foundation.py` 未检查 OEN 屏蔽字、电机/标定/Flash 符号；需最终重建并归档 |
| 4.4 motion README JSON/证据章节 | 部分 | `firmware/src/motion/README.md` 第 1.3/6 节、`tests/motion/run_tests.py` | 缺 README 中首次向导 `SAVE/LOAD/DEFAULTS/DIAG` 完整流程与证据索引；缺 `tests/motion/test_calibration_file.py` |
| 4.5 持久化/USB 主机回归 | 部分 | `tests/integration/test_interop.py`（SAVE/DIAG/DEFAULTS/restart/损坏回退/写失败/轮忙）、`tests/integration/test_contract_defects.py`（6 项当前通过，`evidence/build/interop-current.log` 9+6 OK）、`tests/editor/test_usb_regression.py` | 日志只在 `evidence/build/interop-current.log`；缺 `evidence/host/motion/`；最终构建/统一门禁重跑 |
| 5.1–5.5 实板 | 待用户实板 | 无 | 见第 3 节 02 项 |

### 03-add-serial-route-service

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 RX 环+协议解析线程 | 部分 | `serial/route_service.c`、`serial/protocol_port.c`（调用 `uart1_read`/`uart1_rx_overflow`）、`tests/foundation/test_uart_port.c`（真实 `uart1_port.c`）、`tests/protocol/test_route_service.c`、`tests/integration/pipe_mcu.c` | 缺真实 `uart1_port.c` 与 `route_service.c` 同进程联合主机测试；现有协议/集成测试走虚拟 UART；`evidence/host/protocol/` 未建 |
| 1.2 帧/CRC/字段/CRLF | 有证明 | `serial/protocol_codec.{c,h}`、`tests/protocol/test_protocol_codec.c`、`tests/protocol/test_protocol_fixtures.py`、`tests/editor/test_protocol.py` | 需最终统一门禁日志 |
| 1.3 TX 队列/ACK 超时/遥测/STOP | 部分 | `route_service.c`、`protocol_port.c`、`tests/protocol/test_route_service.c`、`tests/integration/test_interop.py`（短写/ACK 时序/遥测） | STOP 响应仍与普通控制响应共用队列/deferred，缺响应优先级固定测试（见 P1） |
| 1.4 响应/分页/错误码固定向量 | 有证明 | `tests/protocol/fixtures/protocol_v1.json`（含 `CALIBRATE_SAVE/LOAD/DEFAULTS/DIAG`）、`tests/protocol/test_protocol_fixtures.py`、`tests/protocol/test_route_service.c` | `test_protocol_fixtures.py` 未断言 `CALIBRATE_DIAG` 字段；无 C 侧直接读取 fixture 的持久化向量测试 |
| 1.5 SAVE/LOAD/DEFAULTS/DIAG 向量/持久化 | 部分 | fixture `response_fields`、`tests/protocol/test_route_service.c:915-1027,1273-1391`（含 DIAG 多余参数拒绝、SAVE/EXECUTE 并发 BUSY、DIAG 字段、重试幂等）、`tests/integration/test_contract_defects.py`（6/6 OK） | 缺 C/Python 共用 CAL1/Flash 记录固定向量；缺 `evidence/host/protocol/` 归档；`protocol_port.c:162-180` 的持久化直通入口依赖 `calibration_mutex`，需最终构建验证 |
| 2.1 staging/active/bitset/过期 | 有证明 | `mission/route_store.{c,h}`、`tests/protocol/test_route_service.c`（乱序/重传/缺点/冲突/30 s 过期/失败保留旧路线） | `tests/routes/` 目录不存在，07 2.1 分类证据无处归档 |
| 2.2 规范路线 CRC/原子 COMMIT | 有证明 | `route_store.c`、fixture `route_crc_example`、`tests/protocol/test_protocol_fixtures.py`、`tests/protocol/test_route_service.c` | 无 |
| 2.3 会话/请求缓存/高水位 | 有证明 | `route_service.c`、`tests/protocol/test_route_service.c`、`tests/integration/test_contract_defects.py`（外部 OPEN 不污染高水位、握手单调请求） | 最终统一门禁与 ARM 重建 |
| 2.4 route_id/run_id 高水位/幂等 | 有证明 | `route_service.c`、`tests/protocol/test_route_service.c`、`tests/integration/test_interop.py` | 无 |
| 2.5 串口 API 说明/模拟入口 | 有证明 | `firmware/src/serial/README.md`、`tools/route_editor/README.md`、`tests/editor/mock_mcu.py` | 无 |
| 3.1 倒计时/ACK/2000 ms/回绕 | 有证明 | `mission/polyline_mission.c`、`tests/missions/test_mission.c`（1999/2000、回绕、pending ACK、TX_TIMEOUT）、`tests/integration/test_interop.py` | 无 |
| 3.2 STOP 原子通道/满队列 | 有证明（响应优先级见 1.3） | `route_service.c`、`tests/protocol/test_route_service.c`（满 `serial_cmd_q` COMMIT BUSY、STOP 优先）、`tests/integration/test_interop.py`（20 GET+STOP） | 满 TX/deferred 下 STOP 响应独立保留无测试 |
| 3.3 STATUS/RESULT 分页/版本 | 有证明 | `route_service.c`、`mission/result_store.{c,h}`、`tests/protocol/test_route_service.c`、`tests/editor/test_result_pages.py`、`tests/integration/test_interop.py` | `evidence/host/protocol/` 未归档 |
| 3.4 CALIBRATE/任务/结果集成 | 部分 | `tests/integration/test_interop.py`（9/9 OK）、`tests/integration/test_contract_defects.py`（6/6 OK，`evidence/build/interop-current.log`）、`tests/protocol/test_route_service.c` | 集成日志未归档到 `evidence/host/protocol/`；缺 `calibrate_service.{c,h}` 命名；当前源码需最终 ARM 重建与集成复跑 |
| 3.5 历史 USB/默认连接回归 | 缺证据 | `tests/editor/test_usb_regression.py`（5 用例）、`tests/editor/test_session.py`、`tests/integration/test_interop.py` 复位自动加载 | 缺 `evidence/host/protocol/` 日志；`evidence/host/editor/result.json` 为 113 项旧结果，当前测试计数 120 |
| 4.1 交叉编译/ELF 证据 | 部分 | `firmware/src/BUILD.gn`、`verify_foundation.py`、`evidence/build/foundation_check.json` | 构建结果 01:34 落后于 04:28 源码；需最终构建并核对 USART1 ISR/RX 环/静态队列/MAP |
| 4.2–4.5 实板 | 待用户实板 | 无 | 见第 3 节 03 项 |

### 04-execute-polyline-missions

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 状态机/接口/复位清结果 | 部分 | `mission/polyline_mission.{c,h}`、`mission/mission_hal.{c,h}`、`tests/missions/test_mission.c`、`tests/missions/run_tests.sh` | 任务点名 `tests/missions/test_mission_state.c` 不存在；缺 `evidence/host/missions/`；状态机/COMMIT 失败保留旧路线由 `test_mission.c`/`test_route_service.c` 覆盖 |
| 1.2 段几何/精度/31 段 | 待软件补齐 | `polyline_mission.c:244-281`（`sqrt`/`atan2`/理论时长/超时）、`tests/missions/test_mission.c` 的直线/L/四点回路 | 缺四象限/轴/45°/`350000→10000`/`90000→0`/31 段与 ≤1 mm/≤1 mdeg 直接断言；需补独立几何单测 |
| 1.3 result_store 摘要/轨迹/压缩/分页 | 有证明（测试补充） | `mission/result_store.{c,h}`、`tests/missions/test_result_store.c`（0..599 点压缩、100→200→400→800 ms、分页 1–8、版本）、`tests/protocol/test_route_service.c`（RESULT_CHANGED/运行中 BUSY） | `test_result_store.c` 未断言压缩保留“原最新点”（仅首/末/计数）；任务要求的 `tests/missions/test_mission_state.c` 路径映射缺失；无 `evidence/host/missions/` |
| 1.4 倒计时/终态重启/STOP | 部分 | `polyline_mission.c`、`tests/missions/test_mission.c`（1999/2000、回绕、pending ACK、TX_TIMEOUT、STOP）、`tests/protocol/test_route_service.c:605-620`（cancelled 后新 run_id=2） | 缺终态新 run 清空结果并重置估计位姿 `(0,0,90000)` 的直接断言；无 `evidence/host/missions/` |
| 1.5 运行子阶段/到点/停稳/采样协调 | 有证明（细节补充） | `polyline_mission.c`、`tests/missions/test_mission.c`（直线/L/四点回路、到点 20 mm、`ENDPOINT_MISS`、`SETTLE_TIMEOUT`、200 ms 停稳+dwell+500 ms 采样） | 缺显式断言“转向完成后先轮速为 0 再进入 DRIVE”；缺 `tests/missions/test_mission_state.c` 路径；无 `evidence/host/missions/` |
| 1.6 任务级故障/优先级/迟到结果 | 有证明 | `polyline_mission.c`、`tests/missions/test_mission.c`（段超时/端点偏差/停稳超时/轮无计数/控制过载/采样 STOP/CONTINUE/迟到结果/优先级） | 无 `evidence/host/missions/` |
| 1.7 SUMMARY/TRACE fixture | 部分 | `tests/protocol/fixtures/protocol_v1.json`（`summary_fields/trace_fields/summary_example`）、`tests/protocol/test_protocol_fixtures.py` | 缺完整 TRACE 记录固定向量；C 侧未读取/断言 fixture；缺 `evidence/host/missions/` 报告 |
| 1.8 复位自动加载标定/重启执行 | 部分 | `tests/integration/test_interop.py`（reset clears session/route/result but auto-loads calibration）、`platform/calibration_persist.c`、`tests/missions/test_mission.c`（标定状态影响 EXECUTE） | 缺任务要求的专用主机测试文件/日志到 `evidence/host/missions/`；`mission` 单测未直接覆盖 Flash 自动加载 |
| 2.1 构建接入/资源表/静态占用 | 部分 | `firmware/src/BUILD.gn` 含 `mission`/`sampling` 源、`evidence/build/manifest.json`、`foundation_check.json`、`resource_table.json` | 当前构建 01:34 落后源码 04:28；资源表未登记 route/result/sample 缓冲（P0）；`verify_foundation.py` 无任务/结果符号检查 |
| 2.2 主机模拟集成（USB/脱线/复位） | 部分 | `tests/integration/test_interop.py`（9/9 OK）、`tests/editor/test_usb_regression.py`、`tests/editor/test_mock_e2e.py`、`tests/missions/test_mission.c` | 缺 `evidence/host/missions/` 报告；集成日志仅在 `evidence/build/interop-current.log` |
| 2.3 mission README | 有证明 | `firmware/src/mission/README.md`（状态机/阈值/故障/摘要/接口/测试命令） | README 需补 04 2.2 集成命令与证据路径 |
| 3.1 主机测试归档 | 缺证据 | `bash tests/missions/run_tests.sh`、`tests/missions/test_mission.c`、`test_result_store.c`、`tests/missions/run_tests.sh` | `evidence/host/missions/` 不存在；统一门禁 `tests/run_all.py` 尚未产出 result.json |
| 3.2 ARM 构建/静态检查 | 部分 | `verify_foundation.py`、`evidence/build/foundation_check.json`、`dist/firmware/route_car.map` | 最终重建与旧日志清理；补充 mission/result 符号与 RAM 12.5 KiB 资源表预算 |
| 4.1–4.4 实板 | 待用户实板 | 无 | 见第 3 节 04 项 |

### 05-sample-at-waypoints

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 ADC2 配置/共享互斥/超时 | 有证明 | `sampling/sensor_adc.{c,h}`、`tests/sampling/test_sensor_adc.c`（`ROUTE_CAR_TEST_HOOKS` 编译、校准超时、锁、通道、TMR3 时钟分频）、`tests/sampling/run_tests.sh` | `evidence/host/sampling/` 未建；最终统一门禁重跑 |
| 1.2 MQ-2 采样/公式/越界 | 有证明 | `sampling/sensor_mq2.{c,h}`、`tests/sampling/test_sensor_mq2.c`、`tests/sampling/sampling_reference.py` | 无 |
| 1.3 PM2.5 时序/公式/PC8 恢复 | 有证明 | `sampling/sensor_pm25.{c,h}`、`tests/sampling/test_sensor_pm25.c`、`tests/sampling/sampling_reference.py` | 无 |
| 1.4 采样线程/队列/预算/取消 | 有证明 | `sampling/sampling_service.{c,h}`、`tests/sampling/test_sampling_service.c`、`tests/missions/host_sim.c` 集成 | 无 |
| 1.5 result_store 采样记录/截断/分页 | 部分 | `mission/result_store.{c,h}`、`tests/missions/test_result_store.c`（128 满/截断/版本/分页）、`tests/protocol/test_route_service.c`（SAMPLES 分页/版本）、`tests/integration/test_interop.py`（样本字段回读） | 任务点名 `tests/sampling/test_result_samples.c` 不存在；缺 `sizeof(sample_record_t)==36`、flags 位域、`SAMPLE_TIMEOUT/INVALID/CAPACITY` 到记录/quality 的 C 断言；无 `evidence/host/sampling/` |
| 1.6 samples 固定向量 | 部分 | `tests/protocol/fixtures/protocol_v1.json`（`sample_fields`、`sample_formulas`、`sample_qualities`）、`tests/protocol/test_protocol_fixtures.py` | 缺完整 36 字节样本记录向量（正常/双质量/超时/无效/截断/-1）与 C 侧编码/解析校验；无 `evidence/host/sampling/` |
| 1.7 自动加载标定/默认连接采样集成 | 有证明（证据缺） | `tests/integration/test_interop.py`（含 sample_final 路点的 EXECUTE/SUMMARY/SAMPLES/重启自动加载）、`tests/editor/test_usb_regression.py`、`tests/editor/test_mock_e2e.py` | 缺 `evidence/host/sampling/` 日志 |
| 2.1 采样资源/构建接入 | 部分 | `route_car_resources.json`（`sample_job_q`/`sample_result_q`/`adc_mutex`/ADC2/TMR3/PC8）、`firmware/src/BUILD.gn` 含 sampling 源、`evidence/build/manifest.json`（stale） | 资源表未登记 128 条采样/结果缓冲；`route_car_resources.h` 仍为 01 基线预算；最终重建待做 |
| 2.2 采样集成测试 | 部分 | `tests/missions/test_mission.c`（停稳/dwell/采样策略）、`tests/sampling/test_sampling_service.c`、`tests/integration/test_interop.py` | 缺 `evidence/host/sampling/` 报告；最终统一门禁 |
| 2.3 sampling README | 有证明 | `firmware/src/sampling/README.md`（引脚/公式/ADC 锁/预算/测试钩子/测试命令/硬件待测） | 需同步最终资源表条目和测试构建命令 |
| 3.1 主机测试归档 | 缺证据 | `bash tests/sampling/run_tests.sh`、`tests/missions/run_tests.sh` | `evidence/host/sampling/` 不存在；`tests/run_all.py` 的 result.json 尚未生成 |
| 3.2 发布版+测试版双镜像检查 | 待软件补齐 | `tests/sampling/run_tests.sh`（主机测试宏）、`verify_foundation.py` `release_build_has_no_test_hooks` | 缺 `ROUTE_CAR_TEST_HOOKS` 测试镜像构建参数/脚本/独立目录/产物与符号检查；缺 `evidence/build/` 双镜像报告 |
| 4.1–4.4 实板 | 待用户实板 | 无 | 见第 3 节 05 项（依赖 05 3.2 测试镜像） |

### 06-build-python-route-editor

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 路线模型/校验/CRC | 有证明 | `tools/route_editor/route_model.py`、`tests/editor/test_route_model.py` | 无 |
| 1.2 JSON 原子保存/运行状态 | 有证明 | `file_store.py`、`run_state.py`、`tests/editor/test_file_store.py` | 无 |
| 1.3 路线示例 | 有证明 | `examples/routes/{line,l_route,square,sample_stop}.json`、`examples/calibration/calibration.example.json`、`examples/results/l_route_result.json`、`tests/editor/test_route_examples.py` | 07 还要求 `tests/motion/test_calibration_file.py`（缺）；示例结果仅 1 份 L 形 |
| 2.1 protocol 编解码/字段 | 有证明 | `protocol.py`、`tests/editor/test_protocol.py`、`tests/protocol/fixtures/protocol_v1.json` | 无 |
| 2.2 serial_client 打开/重试/释放 | 有证明 | `serial_client.py`、`tests/editor/test_protocol_retry.py`（两阶段打开、ACK 丢失、STATUS 兜底、端口释放、缺 pyserial 报错） | 无 |
| 2.3 会话/零 token/DIAG 查询 | 有证明 | `serial_client.py`、`controller.py:_handshake`、`run_state.py`、`tests/editor/test_session.py`、`tests/editor/test_startup_diag.py` | 无 |
| 2.4 历史 USB 回归 | 有证明（证据路径部分） | `tests/editor/test_usb_regression.py`（5 用例）、`evidence/host/editor/result.json` 113 项 OK、`native_window.json`（Tk 8.6 原生窗口初始化/关闭） | 当前测试方法 120 项，需最终重跑并刷新 result.json；无 `evidence/host/editor/` 手工流程记录 |
| 3.1 Tkinter 网格/点击/拒绝 | 有证明 | `app.py`、`route_editor.py`、`tests/editor/test_app_flow.py`（点击/取整/越界/短段/画布列表一致） | 无 |
| 3.2 路点参数/采样/dwell/策略 | 有证明 | `app.py`、`tests/editor/test_app_flow.py` | 无 |
| 3.3 保存/保存并执行/失败提示 | 有证明 | `app.py`、`controller.py:execute_route`、`tests/editor/test_app_flow.py`、`test_execute_flow.py` | 无 |
| 3.4 route_editor README 安装/运行 | 部分 | `tools/route_editor/README.md`、`project/start_ui.ps1`、`start_ui.cmd`、`.venv`（本地存在但被忽略） | 无依赖清单；`start_ui.ps1` 对 pyserial 仅警告不阻断，回退 python/py 未验证 Tkinter；缺 Windows 启动实测记录 |
| 3.5 首次启动/标定状态面板 | 有证明 | `app.py`、`controller.py:_after_connect_calibration/read_calibration_diag`、`generation.py`/`calibration.py`、`tests/editor/test_startup_diag.py`（4 用例） | 最终重跑归档 |
| 3.6 首次标定向导/Save/Load/Defaults/Diag | 有证明 | `app.py` 向导/标定面板、`calibration.py`、`tests/editor/test_first_run_wizard.py`（4 用例）、`test_calibration_editor.py`（含向导/确认 DEFAULTS/FLASH_IO） | 最终重跑归档；手工向导流程记录/截图未归档 |
| 4.1 保存并执行编排/持久化/ACK 重试 | 有证明 | `controller.py:execute_route`、`tests/editor/test_execute_flow.py`、`tests/integration/test_interop.py`、`test_contract_defects.py`（COMMIT 十进制校验修复通过） | 真实 C 集成只覆盖 C harness；Windows 实板联调待做 |
| 4.2 倒计时/默认连接/断线重连 | 有证明 | `controller.py`、`tests/editor/test_reconnect_result.py`、`test_usb_regression.py`（默认连接、可选拔线、复位） | 最终测试计数对齐/重跑 |
| 4.3 RESULT 分页/摘要/采样表 | 有证明 | `controller.py:fetch_results`、`tests/editor/test_result_pages.py`、`tests/editor/test_trace_overlay.py` | 无 |
| 4.4 计划/估计轨迹叠图 | 有证明 | `app.py` 叠图、`tests/editor/test_trace_overlay.py` | 无 |
| 4.5 README 执行/重连/结果章节 | 部分 | `tools/route_editor/README.md` 第 3/4 节 | 缺 `--mock` 手工完整流程记录/截图归档到 `evidence/host/editor/` |
| 5.1 标定集成/面板/可选导入 | 有证明 | `calibration.py`、`app.py`、`controller.py:upload_calibration`、`tests/editor/test_calibration_editor.py`（13 用例）、`tests/editor/test_route_examples.py` | 最终重跑归档；任务要求 `tests/motion/test_calibration_file.py` 未在 06 范围内 |
| 5.2 mock_mcu 全协议/持久化/故障注入 | 有证明 | `mock_mcu.py`、`tests/editor/test_mock_e2e.py`、`tests/integration/test_contract_defects.py::test_mock_mcu_persistence_shapes_match_real_contract`（通过） | 最终重跑归档 |
| 5.3 完整主机测试命令/证据 | 部分 | `python tests/editor/run_host_tests.py --evidence-dir evidence/host/editor`、`evidence/host/editor/{command.txt,result.json,unittest.log,native_window.json}`（113 OK） | 当前 `tests/editor` 120 个 test 方法，需重跑并更新结果；旧 `evidence/build/editor-tests-current.log` 为 83 项失败记录 |
| 5.4 README 手工 mock 流程 | 缺证据 | `tools/route_editor/README.md` 第 6/7 节 | 无 `--mock` 流程操作记录/截图文件 |
| 6.1–6.5 Windows 实板联调 | 待用户实板 | 无 `evidence/hardware/editor/` | 见第 3 节 06 项 |

### 07-validate-integrated-missions

| 任务 | 状态 | 证明文件 / 命令 | 尚缺 |
| --- | --- | --- | --- |
| 1.1 最终综合构建/产物/哈希 | 待软件补齐 | `firmware/scripts/build_route_car.sh`、`route_car_build.py`、`evidence/build/integrated-build-current.log`（BUILD_OK 01:34，`BIN_SHA256=db598cb7...`）、`dist/firmware/SHA256SUMS` | 源文件 04:28 已更新，必须最终重建；复核 `SHA256SUMS`/manifest/test_hooks；当前 bin 251388 B 与 Flash 余量 4096 B 需重建确认 |
| 1.2 综合静态检查 | 部分 | `verify_foundation.py`、`evidence/build/foundation_check.json`（28 checks pass，EXINT strong）、`evidence/build/resource_table.json` | 检查基于 01:34 旧 ELF；缺 Motor_Stop/board_park_motors、OEN 屏蔽字、mission/sampling/calibration/flash 符号显式检查；资源表缺 04/05 缓冲 |
| 1.3 示例/解析校验 | 部分 | `examples/routes/*`（4）、`examples/results/l_route_result.json`、`examples/calibration/calibration.example.json`、`tests/editor/test_route_examples.py`（3 用例） | 任务点名 `tests/motion/test_calibration_file.py` 不存在；`examples/results` 只有 L 形 1 份且测试未覆盖结果文件解析；缺 `evidence/host/{editor,motion}` 记录 |
| 1.4 干净隔离树重复构建/哈希对比 | 缺证据 | `prepare_workspace.sh`、`build_route_car.sh`、`evidence/build/prepare-current.log`、`dist/firmware/versions/20261215T071213Z-3fb45581/` | 缺第二次干净构建与 manifest 输入 hash/补丁/工具版本/产物 hash 对比报告；当前只有一次 01:34 构建日志；课程源码 hash 核对需随最终构建落盘 |
| 1.5 `evidence/contract-review.md` | 待软件补齐 | `docs/contracts.md`、`evidence/review/integration-review.md`、`evidence/review/historical-hazards.md` | `evidence/contract-review.md` 不存在；需按 contracts 全节建立条款→实现/spec→测试/证据矩阵并记录差异 |
| 1.6 Flash 持久化/启动/链接检查与 manifest 字段 | 待软件补齐 | `0003-calibration-flash-reservation.patch`、`verify_foundation.py:36,816-840`、`route_car_build.py:615-633,719-738` | 缺镜像超 252 KiB/段落入保留区/缺保留区符号的非零失败测试；`manifest` 无 `flash_limit_bytes=258048`、`calibration_region` 地址/页/槽字段；无测试构建 `ROUTE_CAR_TEST_HOOKS` 镜像流程 |
| 2.1 统一主机测试入口 | 部分 | `tests/run_all.py`（8 门禁）、`evidence/host/integrated/result.json`（8/8 exit 0，`passed=true`）、各门禁日志 `evidence/host/integrated/*.log`、`tests/editor/run_host_tests.py` | `run_all.py` 不覆盖 editor、不运行最终 build+verify、只写 integrated 日志；缺 `tests/routes/`、`evidence/host/{protocol,routes,motion,missions,sampling}/`；需补齐 editor 与 build/verify 后归档到任务指定分类目录 |
| 2.2 模拟串口端到端 | 部分 | `tests/editor/test_mock_e2e.py`、`tests/editor/test_real_c_controller.py`、`tests/editor/run_host_tests.py`、`evidence/host/editor/result.json`（113 OK）、`tests/integration/test_interop.py`（9/9 OK） | 当前 120 个 test 方法需重跑刷新；旧 `evidence/build/editor-tests-current.log` 失败记录需替换；缺 `evidence/host/editor/` 内完整端到端报告 |
| 2.3 C/Python/窗口共用向量 | 部分 | `tests/protocol/fixtures/protocol_v1.json`、`tests/protocol/test_protocol_fixtures.py`、`tests/integration/test_contract_defects.py`（6/6 OK） | 缺 C 侧读取 fixture 的 SUMMARY/TRACE/SAMPLES/CAL1/DIAG 校验；fixture 缺完整 sample/trace/CAL1 固定记录；缺 `evidence/host/editor/` 核对报告 |
| 2.4 历史 USB/默认连接综合回归 | 部分 | `tests/editor/test_usb_regression.py`（5 用例，113 项日志中通过）、`tests/integration/test_interop.py`（reset auto-load） | 任务要求写 `evidence/host/protocol/` 与 `evidence/host/editor/`；protocol 目录不存在；最终重跑归档 |
| 3.1–4.4 实板 | 待用户实板 | 无 `evidence/hardware/**` | 见第 3 节 07 项 |
| 5.1 `evidence/index.json`/分类证据 | 待软件补齐 | `dist/firmware/manifest.json` `test_records.evidence_index="evidence/index.json"` | `evidence/index.json` 不存在；`evidence/host/{protocol,routes,motion,missions,sampling}` 与全部 `evidence/hardware/**` 不存在；实测表未填 |
| 5.2 验收摘要/日志检索 | 待软件补齐 | `README.md`、`docs/acceptance.md`、Agent Log CLI 流程 | `evidence/acceptance-summary.md` 不存在；无实板 session/日志索引、无集中烧录记录、无合同差异建议归档 |

## 3. 硬件项：首次集中烧录后用户必须实测

先完成第 1 节 P0/P1 软件门禁与最终一次 ARM 构建；烧录只针对最终综合 `route_car` 镜像。以下每项写入对应 `evidence/hardware/**` 并保持任务未勾选直至实测。

**01 基础与供电/USB**
- 记录 MCU 完整料号、板型、供电档位、接线、固件 SHA-256；VDD 档烧录一次后切 GND 复位；记录启动横幅、PC1 1 Hz 待机、四轮初始低电平、`CALIBRATE DIAG` 无有效页。
- 电池独立供电、USB 插拔、开关串口、DTR/RTS 组合：测电压、是否复位、session token 变化、复位后四轮停车、Flash 标定自动加载；保存 `power_usb.md`、`dtr_rts_findings.json`。
- PA9/PA10 115200 8N1 双向、逐字节/连续/超长溢出恢复；串口压力下控制周期与编码器计数；连续 10 次复位/启动或空任务记录堆、线程/队列句柄、PC1、无 `OsMemFree`/watchdog/panic/异常复位。

**02 标定与基准运动**
- 架空逐轮手转核对编码器、RAW 200 脉冲起步逐轮测试，确认 FL/FR/RL/RR→M1..M4、`motor_sign`、`encoder_sign`、通道/接线、历史停轮修复；记录 PWM、计数、故障日志与照片。
- 逐轮测 `pwm_start`、`pwm_deadzone`、`speed_deadzone_mm_s`、`counts_per_m`、`pwm_max`；触发/模拟 500 ms 无计数，核对立即停车、`WHEEL_NO_COUNT`、`CLEAR_FAULT`、`CHECK` 恢复。
- 窗口首次向导完成四轮、`STRAIGHT_DISTANCE`/`TURN_ANGLE` 距离/角迭代；`CHECK` 后显式 `SAVE`；复位核对自动加载 `calibrated=1` 与 `DIAG` schema/len/generation/slot/CRC；实测 `LOAD`、`DEFAULTS` 不改 Flash、模拟写失败 `FLASH_IO` 保留旧页、JSON 导入恢复。
- 同固件/标定/地面/负载：连续 5 次直行 1 m 尺量纵向/横向误差（各 ≤100 mm）；连续 5 次原地 90° 角标测角（≤10°），超标保留原始数据并重做完整五次；最终基准用 04 完整路线复测；连续 10 次稳定性与堆/队列/PC1/串口日志。

**03 串口/路线服务与任务**
- GND 档双向串口 OPEN/STATUS、错帧、提交、重复 EXECUTE，日志关联请求号与 run_id；串口压力下测最大控制间隔、RX 溢出、STOP 响应。
- 默认 USB 连接完成 2 秒倒计时、执行与结果回读；可选脱线验收在倒计时内拔 USB，电池完成并停车，接回同 run_id 回读；验证复位待机。
- 实板验证 `SAVE`（`SAVE|generation|calibrated`）、`DIAG` 全字段、写失败模拟返回 `FLASH_IO` 保留旧页、空 Flash `LOAD` 返回 `NO_SAVED`、`LOAD`/`DEFAULTS` 语义、复位自动加载 `calibrated=1`；DTR/RTS、插拔、重开端口历史 USB 回归。

**04 折线任务与轨迹**
- 在已完成 02 标定 `SAVE`、复位自动加载的实板上：默认 USB 连接验证倒计时、执行与结果回读；重复 EXECUTE 保持同 run_id/剩余倒计时；STOP 在倒计时/运行中立即停车。
- 约 2×2 m 场地直线、L 形、方形路线：逐段核对停车→原地转向→直行→到点停车，记录每段到点、终点实际偏差、朝向、耗时、停止、方形累计漂移与尺量偏差；RESULT 分页回读同 run_id 摘要/轨迹。
- 实板注入段超时、越线横向超差、停稳超时、编码器无计数、控制周期过载、采样 STOP 策略；核对 fault 标识、锁存、`CLEAR_FAULT`+`CHECK` 后重新 EXECUTE、`CONTINUE` 仅继续采样故障；记录 `max_control_interval_us` 与段精度。
- 复位/重复任务：复位后 idle、路线/结果清空、四轮停车、Flash 自动加载；终态同路线更大 run_id 窗口确认重新摆原点朝 +Y 后执行并清空旧结果/重置位姿；记录结果缓冲、堆/线程/队列余量、历史 USB 回归与日志索引。

**05 路点采样与故障**
- 默认 USB 连接在采样路点核对停车、200 ms 停稳、`dwell_ms`、采样时序；核对 `gas_adc/gas_permille/gas_quality`、`pm_adc/pm_course_milli/pm_quality` 与串口回读；示波器量测 PC8 低脉宽 280 µs、恢复 23 µs、恢复期 9680 µs、周期约 10 ms；记录 3.3 V ADC 输入与 PA4–PA6 走线。
- 用 `ROUTE_CAR_TEST_HOOKS` 测试镜像（当前软件尚缺，见 P0）在实板注入 ADC 超时、预填 128 条记录、连续采样点，分别跑 CONTINUE/STOP，核对质量标记、`SAMPLE_TIMEOUT`/`SAMPLE_INVALID`/`SAMPLE_CAPACITY`、`records_truncated`、停车/继续与 fault 摘要。
- 正常多路点连续 10 次任务，记录 point_index/timestamp_ms 递增、位姿一致、PC8 任务/复位后高电平、线程/队列/堆无错误、复位清空采样；核对 `kind=SAMPLES` 分页（limit 1–8、END/next_offset/total、运行中 BUSY、重连同 run_id、替换 RESULT_CHANGED）与窗口截图/日志索引。

**06 Windows UI 实板联调**
- 在最终镜像的 Windows 实板打开 `route_editor.py`（COM 口）：核对 `Serial(port=None)` 先置 DTR/RTS=False 再绑定、115200 8N1 无流控、端口占用提示/释放；记录开关串口、插拔 USB 是否复位、空/异 token、复位后 `DIAG` 自动加载；对照 `dtr_rts_findings.json` 做历史 USB 回归。
- 窗口首次向导测轮/距离/角、`CHECK`、显式 `SAVE`；复位核对自动加载 `calibrated=1` 与 `DIAG`；默认 USB 连接完成绘制、采样点+dwell、保存路线、保存并执行、受理 run_id/countdown、终态大写分页结果、采样表、轨迹叠图（计划路线与编码器估计轨迹分标注）。
- 注入 EXECUTE ACK 丢失、重复执行、倒计时/运行 STOP、空 token 复位、非零异 token 占用、写失败保留旧页；核对重试、STATUS/DIAG、同 run_id 结果、复位仅重传路线、`SESSION_BUSY`、`FLASH_IO`。
- 可选脱线验收（倒计时内拔 USB，电池完成，接回读取同 run_id/采样/轨迹/自动加载标定）；可选 JSON 导入恢复、GET 读回、`CHECK`、`SAVE`、`LOAD`、确认式 `DEFAULTS`、`DIAG`、闭环 `STRAIGHT_DISTANCE`/`TURN_ANGLE`。

**07 综合验收与交付**
- 最终发布镜像一次集中烧录记录（SHA-256、补丁、工具、manifest）；实板识别、首次标定向导/SAVE/复位自动加载、五次 1 m/90° 实测表无“待测/待填”。
- 默认 USB 全流程与可选脱线任务；采样/故障注入/连续 10 次任务；实板日志 session 与 Agent Log CLI `context` 索引；`evidence/index.json` 关联 run_id、路线 JSON、标定 JSON、固件 hash、Flash generation、主机版本和日志 session；`evidence/acceptance-summary.md` 与 `dist/firmware/manifest.json` 一致。
