> 原始审查快照；后续修正和交付复核见 [resolution.md](resolution.md)，最终构建与测试状态见 [证据索引](../index.json)。

# 综合集成独立审查记录（C 真实核心 ↔ Python 客户端）

- 审查日期：2026-12-22
- 审查范围：`project/firmware/src/{serial,mission,motion,sampling,platform,app}`、`project/tools/route_editor/{protocol,serial_client,controller,calibration,mock_mcu,route_model,run_state,app}`、`project/docs/contracts.md`、`project/docs/persistence-integration.md` 与现有各模块测试。
- 约束：本轮未操作 COM/SSH/硬件，未烧录/复位/测量，未读取 `SUDO_PASSCODE`，未提交；只新增 `project/evidence/review/integration-review.md` 和 `project/tests/integration/**`。没有修改任何实现文件。
- 重要说明：审查期间其他代理/父代理在并发更新实现（例如本报告最终快照前，Python `controller.py` 的 COMMIT `route_crc` 十进制编码、`mock_mcu.py` 的持久化响应形态、C 端 `SAVE/LOAD/DEFAULTS` 的零参数校验和运动线程队列分发已经发生变化）。下文结论以**最终重新编译/重新运行时的当前文件快照**为准，并区分“已修复通过”和“仍存在”。

## 1. 结论摘要

1. **C 真实协议与 Python `SerialClient` 的常规流程兼容**：握手（使用唯一递增请求号）、真实编码帧、标定上传/读回/CHECK、SAVE/DIAG/DEFAULTS/LOAD、重启自动加载、路线上传、EXECUTE、倒计时、结果 SUMMARY/SAMPLES/TRACE 分页、STOP、短写重试均通过真实 C 进程管道测试（9/9 通过）。
2. **仍存在 4 个确定的跨组件/合同不兼容**（`test_contract_defects.py` 4 项失败）：
   - **高**：`EditorController.connect_transport()` 在空/未绑定 MCU 上握手失败 `[OPEN] REQUEST_CONFLICT`（Python 请求号重置为 1，而 C 已经用同一请求号处理了零 session STATUS）。
   - **高**：两页 Flash 均为“非空但损坏”时，`CALIBRATE LOAD` 返回 `NO_SAVED`，合同要求 `FLASH_IO`（`flash_store_load` 无法区分从未写入与内容损坏）。
   - **高**：其他 session 发送高请求号 `OPEN` 被拒 `SESSION_BUSY` 前已推进全局 `s_high_water`，导致当前活动 session 后续较小请求被 `STALE_REQUEST` 拒绝；且该错误响应的 session 字段是活动 token 而非请求 token，Python `SerialClient` 会按 session 不匹配丢弃/超时。
   - **中**：`CALIBRATE DIAG` 带多余参数仍返回 OK；合同规定 `DIAG` 无参数（`SAVE/LOAD/DEFAULTS` 目前在 C 端已正确返回 `BAD_FRAME`）。
3. **并发/竞态发现（代码检查 + 探针）**：
   - `SAVE/LOAD/DEFAULTS` 虽已改为由运动线程执行（`mission_post_persist` → `mission_step`），但 `route_service` 只阻塞第二个持久化命令，没有阻塞 `EXECUTE/BEGIN/POINT/COMMIT` 或其他 `CALIBRATE` 修改命令；实测同时发送 `CALIBRATE SAVE` 与 `EXECUTE` 时两者均返回 OK 并进入 countdown，违反 SAVE/LOAD/DEFAULTS “整个操作期间停车/待机” 的前置条件。
   - 资源表中的 `calibration_mutex`（`route_car_resources.c:50/.h:148`）在整个固件中从未被获取；`calibration.c` 用短 `LOS_IntLock` 保护单次状态访问，但持久化 SAVE 的“校验→导出→擦写”、LOAD 的“读取→校验→导入”与 RX 线程上的 `SET_*`/`CHECK`/`RESET` 可交错。
   - `protocol_port.c:162-180` 仍保留对 `SAVE/LOAD/DEFAULTS/DIAG` 的直接 `calibration_persist_command` 分发路径（`route_service` 目前对前三个走运动线程，但该入口可被其他调用者误用；`DIAG` 仍由 RX 线程直接调用，只读但无锁）。
4. **已验证正常的关键点**：
   - 短写（每次 `uart1_write` 最多接受 7 字节）下所有控制帧/多帧 RESULT 均完整，Python 解码 `bad_crc=0, bad_frame=0, overflow=0, timeouts=0`；TX 不截断帧。
   - EXECUTE 响应按完整字节发送完成后才启动 2000 ms 倒计时；ACK 后立即 STATUS 仍为 countdown 而非 running；重复同请求 EXECUTE 返回同一 run_id 与剩余倒计时。
   - STOP 在 TX 拥塞（20 个连续 GET + 短写）时仍在下一次运动步进生效，STATUS/SUMMARY 进入 `cancelled`；但 STOP 响应仍与控制响应共用同一 FIFO/deferred 队列，极端拥塞时响应可能被延后/丢弃后依赖缓存重试。
   - 运行时未见 `printf`/日志插入协议字节流；模块只在格式化缓冲内组装帧；启动横幅在调度器前走独立控制台路径，协议发送期间没有并发日志写者。
   - 单运动线程写电机（代码检查）：`route_car_motion_hooks.c` 的 `route_car_motion_step()` 调用 `motion_control_step()` 再调用 `mission_step()`；mission 的所有 `mission_hal_motion_*`/`motor_driver_*` 调用均在这条线程；标定动作通过 `calibration.c` → `motion_control.c` 的 pending 请求在运动线程执行；未发现 RX/采样线程直接写电机。但持久化与标准标定命令的线程归属仍需按上条收口。

## 2. 集成测试与宿主 harness

### 2.1 文件

- `project/tests/integration/pipe_mcu.c`：C stdio 进程 harness，链接**真实**：
  - `serial/protocol_codec.c`
  - `serial/protocol_port.c`
  - `serial/route_service.c`
  - `mission/mission_types.c`、`route_store.c`、`result_store.c`、`polyline_mission.c`
  - `motion/calibration.c`
  - `platform/flash_store.c`、`platform/calibration_persist.c`
  - 仅在 HAL/硬件边界提供虚拟实现：虚拟时钟、虚拟四轮运动（到达/转向/停稳）、虚拟采样（48 字节 job/result 队列）、虚拟 UART 字节通道（115200 字节/ms 预算、可注入每次最大接受字节数模拟短写）、文件后端 4096 字节 Flash 双页（可注入擦写失败与外部损坏）、`mission_hal_persist_execute`/命令队列等。
- `project/tests/integration/stubs/cmsis_os2.h`：harness 所需的 CMSIS OS 声明（含消息队列 put/get）。
- `project/tests/integration/pipe_transport.py`：`BaseTransport` 子类，把子进程 stdin/stdout 接到真实 `tools/route_editor/serial_client.py` 的后台 reader 线程。
- `project/tests/integration/interop_helpers.py`：真实 `SerialClient`、`protocol.encode_frame`、`calibration.build_upload_actions`、`route_model.Route`、`controller` 数据结构与结果分页解析辅助。
- `project/tests/integration/test_interop.py`：支持路径互操作测试（应通过）。
- `project/tests/integration/test_contract_defects.py`：合同缺陷探针（当前 4 项失败，定位实现不兼容）。
- `project/tests/integration/run_tests.sh`：编译 harness 并运行测试。

### 2.2 执行命令与结果

在 WSL Ubuntu，gcc 13.3.0：

```bash
cd /mnt/e/project_jetsonSmartCar/project/tests/integration
bash run_tests.sh interop
# Ran 9 tests ... OK

bash run_tests.sh --defects
# Ran 6 tests ... FAILED (failures=4)
```

- `interop` 9/9 通过：`handshake/status/open/idempotency`、`calibration save/diag/defaults/restart load`、`corrupt newest slot fallback`、`flash write failure FLASH_IO + old slot`、`wheel busy guards`、`readback compare helpers`、`route/execute/result pagination/STOP`、`short-write fragmentation + ACK timing`、`reset clears session/route/result but auto-loads calibration`。
- `defects` 通过 2 项、失败 4 项：
  - 通过：`test_controller_commit_uses_decimal_route_crc`（父代理并发修复后已使用十进制）、`test_mock_mcu_persistence_shapes_match_real_contract`（模拟器已更新为合同字段）。
  - 失败：`test_controller_handshake_uses_monotonic_request_after_zero_status`、`test_corrupt_both_flash_pages_load_reports_flash_io`、`test_foreign_open_cannot_poison_active_session_request_highwater`、`test_persistence_actions_reject_extra_arguments`（仅 `DIAG` 多余参数仍被接受）。
- 额外并发探针（未写成固定测试避免线程调度抖动，但已实测）：同时发起 `CALIBRATE SAVE` 与 `EXECUTE` 两个请求，两者都返回 `OK`（SAVE 写入 Flash、EXECUTE 进入 countdown），证明 `s_pending_persist` 未阻止新的运动/路线副作用命令。

## 3. 具体发现与定位

### F1 [高/阻塞 UI] `EditorController` 握手请求号与 C 高水位冲突

**位置**：
- `project/tools/route_editor/controller.py:641-682`（`_handshake`；第 662 行 `run_state.reset_for_new_mcu(keep_paths=True)`，第 670 行 `open_rid = self._allocate_request()`）
- `project/tools/route_editor/run_state.py:166-168`（`reset_for_new_mcu` 把 `request_counter = 1`）
- `project/firmware/src/serial/route_service.c:1132-1134`（零 session `STATUS` 已把 `s_high_water` 推进到该请求号）
- `project/firmware/src/serial/route_service.c:1173-1185`（`OPEN` 对 `request < s_high_water` 返回 `STALE_REQUEST`，对 `request == s_high_water` 返回 `REQUEST_CONFLICT`）

**根因**：窗口先发零 session `STATUS`（请求号 1 或持久化高值），C 端按合同把该请求计入本上电周期高水位；随后窗口发现 token=0，调用 `reset_for_new_mcu` 把 `request_counter` 重置为 1，再用请求号 1 发 `OPEN`，必然被 C 拒绝（空状态持久化计数器=1 时为 `REQUEST_CONFLICT`；若持久化计数=100 则为 `STALE_REQUEST`）。真实 C 无法被当前窗口绑定。

**证据**：`test_controller_handshake_uses_monotonic_request_after_zero_status` 失败：
`ControllerError: [OPEN] REQUEST_CONFLICT: OPEN 返回 REQUEST_CONFLICT`。
而同一 C 进程用请求号 1 发零 `STATUS`、请求号 2 发 `OPEN` 时握手正常（`test_handshake_status_open_and_request_idempotency` 通过）。

**修复方向**：`OPEN` 必须使用严格大于零 session `STATUS` 请求号的请求号；`reset_for_new_mcu` 不应在已消费本周期请求后把计数器重置为 1（或零 session `STATUS` 显式固定不计入/由窗口保留计数器继续递增）。同时保留请求号持久化水位，避免复位前请求号回绕。

### F2 [高] 两页 Flash 均损坏时 `LOAD` 返回 `NO_SAVED` 而非 `FLASH_IO`

**位置**：
- `project/firmware/src/platform/flash_store.c:51-62`（`newest()` 只要两页 `valid_slot()` 都失败就返回 -1）
- `project/firmware/src/platform/flash_store.c:70-83`（`flash_store_load` 将 `slot < 0` 一律返回 `FLASH_STORE_EMPTY`）
- `project/firmware/src/platform/calibration_persist.c:103-105`（EMPTY → `PERSIST_EMPTY`，其他 → `PERSIST_IO`）
- `project/firmware/src/serial/route_service.c:674-686`（`PERSIST_EMPTY` → `NO_SAVED`，`PERSIST_IO` → `FLASH_IO`）
- 合同：`project/docs/contracts.md:99`（校验失败或读取失败返回 `FLASH_IO`，无有效记录才 `NO_SAVED`）

**证据**：保存有效记录后把两页头魔数各翻转 1 位，重启后 `DIAG` 显示 `slot0_valid=0, slot1_valid=0`（与擦除页的 0xFF 不同），但 `CALIBRATE LOAD` 返回 `('CALIBRATE','NO_SAVED')`，`test_corrupt_both_flash_pages_load_reports_flash_io` 失败。`tests/storage/test_flash_store.c:76` 也把“两页都损坏”断言为 `FLASH_STORE_EMPTY`，与合同语义不一致；启动自动加载仍保持未校准（安全），但协议错误码失真。

**修复方向**：区分“页全 0xFF 从未写入”与“非空但 magic/CRC/commit 无效”；后者返回 `FLASH_STORE_INVALID/FLASH_STORE_IO` 并映射为 `PERSIST_IO`/`FLASH_IO`；同步更新 storage 测试期望。`DIAG` 已能提供两页有效标志帮助定位。

### F3 [高] 外部 session 的 `OPEN` 污染活动 session 的高水位并导致请求误报 `STALE_REQUEST`

**位置**：
- `project/firmware/src/serial/route_service.c:1173-1189`（`OPEN`：先检查 stale/conflict，随后 **1185 行先写 `s_high_water = request`**，再在 1187 行检查 `active != 0 && active != session` 返回 `SESSION_BUSY`）
- `project/firmware/src/serial/route_service.c:1301-1311`（其他副作用请求对 `request < s_high_water` 返回 `STALE_REQUEST`）
- `project/firmware/src/serial/route_service.c:255-259`（`error_response_session()` 优先返回 active token）
- `project/tools/route_editor/serial_client.py:478-481`（响应 session 与 `expected_session` 不一致时计数 `bad_session` 并丢弃）

**证据**：活动 session=`1122334455667788` 已绑定；另一 session=`AAAABBBBCCCCDDDD` 发 `OPEN` 且 `request=1000`，C 返回 `ERR|OPEN|SESSION_BUSY`（但帧头 session 仍为活动 token），同时把全局 `s_high_water` 推进到 1000；活动 session 随后正常的 `CALIBRATE GET STATUS` 请求号 3 收到 `ERR|CALIBRATE|STALE_REQUEST`。`test_foreign_open_cannot_poison_active_session_request_highwater` 失败。

**修复方向**：先校验活动 session/会话占用，拒绝外部 `OPEN` 前不得修改 `s_high_water`/cache；错误响应应能按请求方 session 关联（或在 `SESSION_BUSY/BAD_SESSION` 时明确回显请求 session token），避免 Python 客户端因 session 不匹配而只看到超时。缓存键也应按 session 隔离或拒绝异 session 请求污染。

### F4 [中] `CALIBRATE DIAG` 未校验无参数；`protocol_port` 仍保留绕过运动线程的持久化直调入口

**位置**：
- `project/firmware/src/serial/route_service.c:741-778`：仅对 `SAVE/LOAD/DEFAULTS` 检查 `argc != 1U`；`DIAG` 不在该分支。
- `project/firmware/src/serial/route_service.c:780-784`：`DIAG` 落入通用 `route_port_calibration_dispatch()`。
- `project/firmware/src/serial/protocol_port.c:162-180`：`SAVE/LOAD/DEFAULTS/DIAG` 分支调用 `calibration_persist_command()`，完全忽略 `args/arg_count`。

**证据**：`test_persistence_actions_reject_extra_arguments` 显示 `SAVE/LOAD/DEFAULTS` 均已正确返回 `ERR|CALIBRATE|BAD_FRAME`，但 `DIAG|extra` 仍返回 `OK|CALIBRATE|DIAG|...`。合同 `docs/contracts.md:101` 与 02 design 均规定 `DIAG` 无参数、任意状态只读。

**修复方向**：在 `handle_calibrate` 或 `protocol_port.c` 对所有持久化动作统一要求 `arg_count == 0`；同时清理/收紧 `route_port_calibration_dispatch` 的直接持久化分支，避免未来其他调用者绕过运动线程。`DIAG` 可保留只读直查，但需保证无参数和并发读取安全。

### F5 [高/并发] 持久化命令排队后仍可与 EXECUTE/路线/标定修改命令交叉；`calibration_mutex` 未使用

**已验证的改进**：当前 `route_service.c:741-778` 已把 `SAVE/LOAD/DEFAULTS` 通过 `mission_post_persist()` 投递（`polyline_mission.h:101`、`polyline_mission.c:1589-1617`），运动线程在 `worker_handle_commands()`（`polyline_mission.c:1008-1016`）调用 `mission_hal_persist_execute()`（`mission_hal.c:291-318`）执行 `calibration_persist_command()`。`DIAG` 仍经 `protocol_port.c` 在 RX 线程直接只读执行。该路径已不再是在 RX 直接写 Flash。

**仍存在的问题**：
1. `s_pending_persist.used` 只阻止第二个 `SAVE/LOAD/DEFAULTS`（`route_service.c:749-751`）；`BEGIN/POINT/COMMIT/EXECUTE` 以及标准 `CALIBRATE SET_*/RESET/CHECK` 在 RX 线程没有检查 `s_pending_persist`。实测两个并发请求 `CALIBRATE SAVE` 与 `EXECUTE` 都返回 OK，任务进入 countdown，而 SAVE 仍在运动线程执行 Flash 擦写；合同 `docs/contracts.md:98-100`/`docs/persistence-integration.md:7` 要求整个持久化操作期间保持 idle/ready、四轮停车、无活动任务/标定。
2. `calibration_mutex`（`route_car_resources.c:50`、`route_car_resources.h:148`、JSON:106）只在启动创建，源码中无任何 `osMutexAcquire`/`route_car_calibration_mutex()` 使用；`calibration.c` 内部只用 `LOS_IntLock` 保护单个函数内的状态复制/修改，不能把 SAVE 的“状态校验→blob 导出”、LOAD 的“Flash 读取/导入”与 RX 线程上同时受理的 `SET_*/RESET/CHECK` 作为整体串行化。`calibration_persist_command` 在运动线程中未持有该互斥锁。
3. 持久化期间如果主机连续发送命令，`route_service_poll` 仍在 RX 线程推进；Flash 擦写阻塞运动线程时无法推进 `mission_step`（停车状态期间可接受，但 STOP/状态查询与其他命令的行为需明确，避免 F5.1 的任务交叉）。

**修复方向（建议）**：`s_pending_persist.used` 期间对除 `STATUS/GET/DIAG/STOP` 外的副作用/修改命令返回 `BUSY`（至少拒绝 `EXECUTE/BEGIN/POINT/COMMIT/CALIBRATE SET_*/RESET/CHECK`），或把所有标定/持久化命令统一串行到运动线程；在持久化与标定状态修改路径获取 `calibration_mutex`（或统一运动线程锁），确保 SAVE/LOAD 原子快照与 Flash 操作期间状态不被 RX 修改；清理 `protocol_port.c` 直调分支。

### F6 [中] STOP 应用优先已验证，但响应仍与控制 FIFO/deferred 队列共享

**位置**：
- `project/firmware/src/serial/route_service.c:1202-1217`（STOP 统一走 `mission_request_stop()` 原子路径，不走命令队列；pending stop 响应延迟到运动线程应用）
- `project/firmware/src/serial/route_service.c:1473-1486`（`process_pending_persist` 与 `process_pending_stops` 在 RX poll 中处理）
- `project/firmware/src/serial/route_service.c` 的控制队列/延迟队列（8 项队列 + 4 项 deferred，见 `route_service.c` `enqueue_control_line/deferred_push`）
- `project/docs/contracts.md:90`（STOP 高风险受理通道；拥塞时保留控制响应、允许遥测丢弃）

**验证**：在 `PIPE_MCU_MAX_WRITE=7` 的短写条件下突发写入 20 个 `CALIBRATE GET STATUS` 帧和 1 个 `STOP` 帧，随后用新的请求号查询 STATUS/SUMMARY，任务正常进入 `cancelled`，说明 STOP 的运动停止不依赖 TX 队列容量。另一方面 STOP 响应仍与普通控制响应同队列/同 deferred 缓冲；`deferred_push` 在 4 项满时丢弃最旧控制行，极端拥塞下有控制响应（含 STOP 响应）被丢弃/延后、依赖客户端重试缓存恢复的风险。现有实现没有按“STOP 响应优先”单独调度。

**建议**：若合同“STOP 拥塞仍优先”包含响应优先级，应为 STOP 响应预留独立槽/提前出队，或在 deferred 满时优先丢弃非 STOP 响应并记录统计；若仅要求运动停止优先，则应在文档明确“响应可能延迟/重试恢复”。

### F7 [中] 单运动线程写电机检查（当前通过，需保持）

**代码检查结果**：
- `firmware/src/motion/route_car_motion_hooks.c:15-19`：`route_car_motion_step()` 是唯一运动周期入口，调用 `motion_control_step()` 后调用 `mission_step(now_ms)`。
- `firmware/src/motion/motion_control.c` 内 `motor_driver_set_pulse/stop` 只由 `motion_control_step()`/初始化路径调用；`motion_cmd_straight/turn/stop` 只写目标/命令状态，由运动线程消费。
- `firmware/src/mission/polyline_mission.c` 的 `mission_hal_motion_*` 调用都位于 `mission_step`/worker 路径；`mission_hal.c:38-52` 仅转发到 `motion_cmd_*`。
- `firmware/src/motion/calibration.c` 的 `RAW/WHEEL/STRAIGHT/TURN/STRAIGHT_DISTANCE/TURN_ANGLE` 动作通过 `s_backend.start()`（`motion_calibration_submit()`，`motion_control.c:880-899`）投递 pending，实际输出在运动线程；未发现 RX/采样线程直接调用 `motor_driver_*` 或 `motion_cmd_*`。
- 风险仍是 F5：标准 `CALIBRATE` 修改/RESET/CHECK 仍在 RX 线程直接调用 `calibration_command()`；虽只改标定状态不直接写电机，但与运动线程持久化/测试共享状态需加锁/串行化。`calibration_diag.c` 的 `printf` 仅在 `#ifdef CALIBRATION_DIAG_STANDALONE` 本地诊断入口，不属于发布产品运行路径。

### F8 [中] 协议/TX/ACK/日志检查结果

- **短写不截断**：`route_service_tx_poll()`（`route_service.c:1658+`）在 `s_tx.written < s_tx.len` 时持续推进剩余字节；harness 注入 `uart1_write()` 每次最多 7 字节，标定上传 + 路线执行 + 3 种 RESULT 分页全部解析成功，Python 统计 `bad_crc=0/bad_frame=0/overflow=0/timeouts=0`。
- **ACK 倒计时时刻**：`handle_tx_done()`（`route_service.c:1566`）只有在 `written >= len && completed >= len` 后调用 `mission_notify_ack_sent()`；harness 验证 ACK 后立即 `STATUS` 为 `countdown` 且剩余 ≤2000 ms（短写时约 1990 ms），不会提前进入 running；同请求重试 EXECUTE 返回同 run_id 与当前剩余倒计时。
- **日志不入协议流**：运行模块无 `printf` 写串口路径；`route_car_main.c:21-39` 启动横幅在调度器启动前走 `uart1_port_console_write`（调度器前短轮询），协议运行期只通过 `route_service` 的控制/遥测队列发送。`calibration_diag.c:78` 的 `printf` 仅 standalone 诊断。
- **遥测隔离**：`maybe_emit_telemetry()`（`route_service.c:1608`）使用单槽遥测队列，TX 线程仅在当前控制帧完整发完后取遥测；未发生控制帧/遥测帧交错；拥塞时遥测可丢弃并计 `telemetry_dropped`。
- **会话/幂等**：缓存最近 8 个副作用请求、同请求同输入返回原响应、同请求异输入 `REQUEST_CONFLICT`、旧请求 `STALE_REQUEST` 的基本路径在 `tests/protocol/test_route_service.c` 与 harness 中验证；但 F1/F3 的请求号全局高水位/外部 OPEN 污染需要修复。零 session STATUS 查询活动 token、重启清空 route/result/session 并自动加载 Flash 标定在 harness 中通过。

### F9 [中] 标定持久化 C 行为验证结果（已通过项）

- `CALIBRATE|SAVE` 返回 `CALIBRATE|SAVE|1|1`，Flash 页 0 魔数 `46 43 43 52 01 00 00 00`；`DIAG` 字段顺序 `schema,length,generation,slot,crc32,slot0_valid,slot1_valid,cal_ver,complete,calibrated,verified_mask,fault` 与 `docs/contracts.md:101` 一致，`length=126`、CRC 8 位大写十六进制。
- 相同内容 `SAVE`（新请求号）不擦写，generation 保持 1 且 Flash 字节不变；修改标定后第二次 SAVE 写页 1、generation=2、两页均有效。
- `DEFAULTS` 返回 `CALIBRATE|DEFAULTS|0`，Flash 字节不变，RAM 恢复默认（version=0、counts=5000、calibrated=0），随后 `LOAD` 可从 Flash 恢复最新 generation=2/version=8。
- 新进程重启（同 Flash 文件）无需 `LOAD` 自动加载：零 session `STATUS` 的 calibrated=1，GET STATUS 与 WHEEL 读回保存值；破坏最新页载荷后重启自动回退旧页 generation=1/version=7 且 `DIAG` 显示 `slot0_valid=1,slot1_valid=0`。
- 注入擦除失败时 SAVE 返回 `ERR|CALIBRATE|FLASH_IO`，旧页保持有效，重启仍加载旧页；轮速/输出非零（harness 模拟 `wheel_busy`）时 SAVE/LOAD/DEFAULTS 均返回 `BUSY`，`DIAG` 仍可查询。
- `LOAD` 无有效记录（全 0xFF 空 Flash）返回 `ERR|CALIBRATE|NO_SAVED`，与合同一致；损坏双页的情况见 F2。

### F10 [低] Python 侧当前同步状态与剩余 UI 注意项

- 最终快照下 `controller.py` 已包含 `read_calibration_diag()`（`:1740`）、`parse_diag_payload()` 字段解析（`calibration.py:623-642`，与 C 字段顺序一致）、SAVE/LOAD 的 generation/calibrated 解析（`controller.py:1987+`）、COMMIT 十进制 `route_crc`（`controller.py:1018,1084-1085`）；`mock_mcu.py` 的持久化响应形状测试已通过；`protocol.py` 的 `ERROR_CODES` 已包含 `NO_SAVED/FLASH_IO`。
- 当前 UI 侧唯一阻断性失败仍是 F1 握手请求号；修复后建议重跑 `test_contract_defects.py` 及 `tests/editor` 整套，以确认控制器在真实 C 上完成连接、标定上传、路线执行/STOP/结果分页全流程（harness 已验证 `execute_route` 在绕过 F1 后 COMMIT 与执行可成功）。
- `tests/editor` 的历史模拟器测试对 `DEFAULTS` 清 Flash 的旧注释/场景需要与更新后的 mock 合同重新核对（本次未改其它测试）。

## 4. 实板/后续需要验证的边界

1. 本 harness 的输入来自虚拟 UART、电机、ADC 和文件 Flash：真实 USB DTR/RTS、CH340 开端口复位、PA10 浮空/中断、实际 115200 波特率误差、Flash 擦写耗时/掉电、AT32 定时器倍频/ADC 锁修复仍需实板测量。
2. 真实固件中 `mission_hal.c`/`sampling`/`motion_control.c` 的完整链接（27 源 ARM 构建）与 MAP/堆边界/EXINT 强向量仍需父代理构建检查；harness 用 HAL 桩替代了运动/采样/AT32 底层，可能漏掉真实初始化顺序/中断优先级问题。
3. `route_service` 的 `s_pending_persist` 并发阻塞建议增加真实 C 主机测试（可把本次线程探针固化为确定性测试，例如用原始管线同时写入 SAVE/EXECUTE 帧并断言不能同时 OK）。
4. Python `SerialClient` 的真实 pyserial/DTR-RTS 端口路径不在本 harness 中；UI 代理仍需在 Windows 实板验证。

## 5. 复现入口

```bash
# WSL Ubuntu，gcc 13.3.0
cd /mnt/e/project_jetsonSmartCar/project/tests/integration

# 编译真实 C 核心 harness + 运行通过的支持路径互操作测试（9/9）
bash run_tests.sh interop

# 运行合同缺陷探针（当前 4 项失败：F1/F2/F3/F4-DIAG）
bash run_tests.sh --defects

# 两者一起
bash run_tests.sh --all
```

证据归属：`project/tests/integration/*` 为本次新增测试代码；本报告位于 `project/evidence/review/integration-review.md`。本次未修改实现文件，未提交。
