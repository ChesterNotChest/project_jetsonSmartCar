> 原始审查快照；后续修正和交付复核见 [resolution.md](resolution.md)，最终构建与测试状态见 [证据索引](../index.json)。

# route_car + Windows Tk UI 最终独立代码审查

- 审查时间快照：2026-12-22 04:49（本地），源码在审查期间仍在被并行修改；结论以本快照为准，涉及文件最后修改时间：`route_car_resources.*` 04:47–04:48、`BUILD.gn` 04:48:47、`route_service.c` 04:46:19、`calibration_diag.*` 04:44、`controller.py` 04:27、`app.py` 01:53、`calibration.py` 01:46。
- 范围：`project/firmware/src/**`（serial/route_service、protocol_port、mission/polyline_mission、platform/calibration_persist/flash_store、motion、sampling、启动/资源/构建）与 `project/tools/route_editor/**`（controller/serial_client/app/calibration/run_state）。
- 约束：未访问 COM/SSH/硬件，未读取凭据，未烧录/复位，未修改任何实现文件或提交；只写本报告。除读取源码外，运行了自包含临时断言与 ARM 编译静态分析（临时文件已清理），没有重复父代理的全量主机测试。
- 基线：先读了 `project/evidence/review/integration-review.md` 与此前已修复项，报告不重复已经修复的 F1–F6（请求高水位/会话、双页损坏 `FLASH_IO`、`DIAG` 参数与直接持久化旁路、持久化与任务/标定互斥、STOP 优先级槽、单电机写者等）。

## 1. 结论摘要

存在以下**阻塞/高优先级**问题，烧录前应先处理：

1. **【Blocking / High】4 个 2048 B 线程栈按当前真实调用链会溢出**：motion 线程执行 `CALIBRATE LOAD/DEFAULTS` 的静态调用链已超过 2048 B（实测 2184–2240 B，尚未计 RTOS 异常/上下文保存和 libc）；RX 线程执行 `CALIBRATE DIAG/GET` 的链路也达到/超过 2048 B。UI 在未标定板卡连接时会自动发 `CALIBRATE LOAD`，因此首次连接就可能触发。
2. **【Blocking / High】首次标定向导的“按实测更新 counts_per_m / turn_scale”只改本地 JSON，不写入板卡 RAM/Flash**：`wizard_finish` 直接 CHECK+SAVE，板卡和 Flash 保存的仍是旧参数；临时探针复现本地 JSON=2500、板卡/Flash=5000，之后只发了 `CHECK/GET/SAVE`。
3. **【High】`suggest_turn_scale` 方向反了**：当前公式为 `current * measured / estimated`，而按固件转向指令/里程计公式应为 `current * estimated / measured`；实测/建议输入 `estimated=90000, measured=85000` 时得到 944，正确量级应为 1059。即使修好“写回板卡”，按当前建议修也会把转角误差推大。
4. **【High / Blocking for port reuse】握手失败不释放串口/客户端**：`connect_transport` 先 `connected=True`，`_handshake` 异常路径只记录/通知后抛出，不 `disconnect/close`；临时假传输探针复现 `transport_is_open=True, close_count=0, connected=True, client 非空`，失败后端口仍被占用，重烧/监视器/重连前必须处理。

中低优先级及缺口：

5. **【Medium】MCU 复位后同一控制器重连，UI 仍保留并显示旧 `last_result/last_execution`**：复位分支只清 `run_state`/诊断，不清控制器缓存；探针复现板卡 `status=(idle,run_id=0)` 时 `last_result.run_id=1`。
6. **【Low–Medium】真实 `mission_hal` 命令队列计数存在入队/预占竞态**：`osMessageQueuePut` 后、计数加一前若 motion 线程取走消息，计数会永久多 1（有效容量从 16 降为 15，不是永久堵死）；探针复现 16 次竞态后 `queue_count=0, outstanding_space=1`。
7. **【Medium/Low】mission 从未调用 `sampling_cancel`**：STOP/结束/超时后采样线程仍跑完旧 job，可能延迟下一 run 的采样并触发 1 s 采样预算超时；因 `run_id/job_seq` 校验，旧结果不会被错误归到新 run。
8. **【Low / 验证缺口】新增静态 buffer 预算校验函数 `verify_buffer_symbol_budgets` 未被任何脚本/测试调用**；且其符号表含 `route_store.c:s_staging_id`、`sensor_adc.c:s_locked_channel` 这类在 release `-Os` 下被优化掉的符号，若直接接线会误报缺失。当前资源表已补上 STOP priority/`calibration_diag` 并更新总预算 24596，手工编译核对总静态模块数据约 24547 B（有约 49 B 余量），但自动校验仍未闭环。

**交付状态**：`project/dist/firmware/*` 与 `evidence/host/integrated/result.json` 仍停留在较早源码（dist 最后生成 01:34，最近源码修改到 04:48）；`BUILD.gn` 在 04:48 已补上 `cflags_c = ["-Os"]` 修复工具链全局 `-O0` 覆盖问题，但**最终发布 ARM 重建和对应主机测试重跑尚未完成**，现有 dist 不能作为最终烧录件。

| 编号 | 严重度 | 类别 | 是否阻塞最终烧录/首次验收 |
| --- | --- | --- | --- |
| 1 | Blocking | 线程栈静态溢出风险 | 是 |
| 2 | Blocking | 首次标定参数未写回板卡 | 是 |
| 3 | High | 转角建议方向反 | 是（会直接导致标定变差） |
| 4 | High | 握手失败串口未释放 | 是（影响端口复用/重烧） |
| 5 | Medium | 复位重连旧结果残留 | 否，但会误导操作 |
| 6 | Low–Medium | 命令队列计数竞态 | 否（容量余量-1） |
| 7 | Medium/Low | 采样取消失效 | 否（可能拖慢下一次采样） |
| 8 | Low | 静态预算校验未接线/符号表不一致 | 否（验证缺口） |

## 2. 阻塞与高优先级问题详情

### 2.1 【Blocking】线程栈 2048 B 不足，真实调用链静态超出

- 源码位置：
  - `project/firmware/src/platform/route_car_resources.h:24`：`#define ROUTE_CAR_THREAD_STACK_BYTES 2048U`
  - `project/firmware/src/platform/route_car_resources.c:17-28`：4 个线程（motion/serial_rx/serial_tx/sampling）均使用该 2048 B 静态栈；
  - motion 持久化链：`project/firmware/src/mission/polyline_mission.c:998-1023`（`worker_handle_commands` 内联到 `mission_step`，含 `mission_persist_result_t res`）→ `1206 mission_step`；`mission/mission_hal.c:291-334 mission_hal_persist_execute`；`platform/calibration_persist.c:9-33 restore`（局部 `blob[256]`）、`40-112 calibration_persist_command`（又有一个 `blob[256]`）；`motion/calibration.c:585 calibration_import_blob`、`358 calibration_import_state`、`913 calibration_command`；
  - RX 标定链：`serial/route_service.c:1639 route_service_poll` → `1110 process_frame`（内联 `handle_calibrate`）→ `serial/protocol_port.c:195 route_port_calibration_dispatch` → `motion/calibration.c:913 calibration_command` 或 `platform/calibration_persist.c:40 calibration_persist_command` → libc `snprintf/vsnprintf`。
- 复现/证据（用 OpenHarmony 实际 ARM flags：Cortex-M4 hard-float、`-Os`、`-ffunction-sections -fdata-sections`、`-fstack-protector-all`，GCC 10.3-2021.10，对当前源码 `-fstack-usage`）：
  - motion 线程 `CALIBRATE LOAD`（即使 Flash 为空也会先跑 `restore→flash_store_load`）：
    `mission_step 608 + mission_hal_persist_execute 312 + calibration_persist_command 632 + restore 392 + flash_store_load 88 + newest 72 + valid_slot 80 = 2184 B`；
    若 Flash 有有效记录再进 `calibration_import_blob 160 + calibration_import_state 136`：`608+312+632+392+160+136 = 2240 B`。
  - motion 线程 `CALIBRATE DEFAULTS`：
    `mission_step 608 + mission_hal_persist_execute 312 + calibration_persist_command 632 + calibration_command 536 = 2088 B`（还未计 `result_ok/vsnprintf` 的 libc 栈）。
  - motion 线程 `SAVE`：`608+312+632+flash_store_save 152 = 1704 B`，之后 `snprintf` 约 276 B 已接近/超过 2048 B（再叠加中断/上下文保存）。
  - RX 线程 `CALIBRATE DIAG`：
    `route_service_poll 72 + feed_byte 8 + process_frame 752 + route_port_calibration_dispatch 312 + calibration_persist_command 632 = 1776 B`，再叠加 `snprintf`（libc_nano `_sniprintf_r` push/`sub sp,#112` 与 `_svfiprintf_r` 约 148 B）≈ `2052 B`，尚未计 RTOS 异常帧/上下文保存。
  - RX 线程 `CALIBRATE GET`：`72+8+752+312+536 = 1680 B`，叠加 `result_ok` 与 `vsnprintf`（约 276 B+）也接近/超过 2048 B。
  - 以上还**没有**计入 Cortex-M 异常入栈/上下文保存（约 64 B 量级）和各函数调用开销；OpenHarmony `osThreadNew` 把 `attr.stack_mem/stack_size` 原样交给 `LOS_TaskCreate`（`kernel/liteos_m/kal/cmsis/cmsis_liteos2.c:270-272`），并没有额外垫高。
- 复现入口：在 `tests/build/` 临时用上述 flags 对 `route_service.c/protocol_port.c/calibration.c/polyline_mission.c/mission_hal.c/calibration_persist.c/flash_store.c` 编译并读取 GCC 生成的 `.su` 文件（本次临时文件已清理）。
- 影响：首次连接未标定板卡时 UI 自动发 `CALIBRATE LOAD` 即走 motion 栈溢出路径；`wizard_apply_parameters` 后的 GET/DIAG、故障恢复的 DEFAULTS/LOAD 也会触发。栈溢出会覆盖相邻 `.bss`/另一线程栈，表现为 HardFault、状态变量损坏或偶发复位，且主机测试（普通 PC 栈）无法发现。
- 建议：
  1. 最直接：把相关线程栈提高到 `3072` 或 `4096`（需同步更新 `route_car_resources.h/.c/.json`、`test_resources.c` 预算），例如 4096 时四条栈增加 8 KiB，当前静态约 37 KiB、96 KiB RAM 仍可容纳，但必须重新核算 heap/stack linker 边界；或
  2. 消除大局部变量嵌套：`calibration_persist_command` 与 `restore` 各有一个 `blob[256]`、`route_port_calibration_result_t`/`calibration_result_t` 在调用两侧同时占栈；可把 blob/大结果移到受互斥保护的静态缓冲或拆分栈帧，并避免 `worker_handle_commands` 内联持有约 280 B 的 `mission_persist_result_t`；同时把 `result_ok`/payload 格式化的栈开销纳入预算；
  3. 增加 `-fstack-usage` 主机/构建门禁对调用链求和与 2048 栈上限比较；实板烧录后用 `osThreadGetStackSpace`/栈填充水位确认最坏 `LOAD/DIAG/GET/DEFAULTS` 路径。

### 2.2 【Blocking】首次标定向导的实测更新未写回板卡，Flash 保存旧参数

- 源码位置：
  - `project/tools/route_editor/app.py:2407-2430 wizard_apply_distance_measurement`、`2432-2455 wizard_apply_turn_measurement`：只调用 `CalibrationWizard.apply_*_suggestion` 更新本地 `wizard` 数据与界面变量，没有任何串口发送；
  - `project/tools/route_editor/app.py:2457-2531 wizard_finish`：`save_calibration_file(path, cal)` 写本地 JSON 后，后台任务只做 `controller.calibration_check()` 和 `controller.calibration_save()`；没有重新发送 `RESET/SET_WHEEL/SET_TURN/GET` 把实测后的参数写入 RAM；
  - `project/tools/route_editor/app.py:1049-1134` 向导提示的步骤实际是“应用参数 → 测试 → 输入尺量/角标更新建议值 → 完成向导保存 JSON、CHECK、写 Flash”；
  - 现有测试 `project/tests/editor/test_calibration_editor.py:584-613` 在更新建议值后又显式把向导变量重置回板卡默认值再 `wizard_finish`，刻意绕开了该缺口。
- 复现（已完成，使用临时 Tk/MockMCU 探针，无硬件）：
  1. `wizard_apply_parameters()` 后板卡四轮 `counts_per_m=5000`；
  2. 模拟 `STRAIGHT_DISTANCE` 估计 500 mm，输入实测 1000 mm，`wizard_apply_distance_measurement()` 后 UI `wheels.fl.counts_per_m=2500`；
  3. `wizard_finish()` 后本地 JSON 保存 2500，但板卡 RAM 仍为 5000，Flash 记录也是 5000；保存期间新增串口动作只有 `['CHECK','GET','SAVE']`，没有 `SET_WHEEL/SET_TURN`。
- 影响：用户按向导实际尺量/角标修正后，本地验收 JSON 与板卡/Flash 参数不一致；上电自动加载后仍按旧 `counts_per_m/turn_scale` 执行路线。属于首次标定/Flash 保存流程的阻塞性缺陷。
- 建议：在 `wizard_finish` 前强制把最终 `cal` 通过 `RESET+SET_*+GET`（或至少 `SET_WHEEL×4 + SET_TURN + GET`）写入板卡并核对回读；注意 `SET_*` 会清 `calibrated/verified_mask`，因此流程应在“实测更新参数写回”之后重新执行最终台架/直行/转角测试（或由固件提供保留验证证据的参数更新路径），最后 CHECK+SAVE；同时修正向导文案与测试，增加“修改建议值后不手工点应用也能保证 Flash 与 JSON 一致”的回归断言。

### 2.3 【High】`suggest_turn_scale` 方向反，转角修正会变差

- 源码位置：`project/tools/route_editor/calibration.py:701-711 suggest_turn_scale`：
  `value = round(current_scale_permille * abs(measured_mdeg) / abs(estimated_mdeg))`；
  对比同文件 `692-698 suggest_counts_per_m` 使用的是 `current * estimated / measured`。
- 固件物理关系（`project/firmware/src/motion/motion_control.c:456-474` 指令轮速与 `298-370` 里程计）：
  - `fill_turn_targets` 的轮速差 ∝ `turn_effective_track_mm * turn_scale_permille`；
  - 里程计 `dheading` 的分母也含 `turn_effective_track_mm * turn_scale_permille`，因此闭环估计角≈请求角，而实际物理转角/估计角 ∝ `turn_scale_permille`；
  - 若实测物理角小于估计/目标（欠转），需要增大 `turn_scale`，即 `new = old * estimated / measured`；当前公式却在欠转时减小 scale。
- 复现/证据：调用 `suggest_turn_scale(1000, 90000, 85000)` 当前返回 `944`，按物理关系应为约 `1059`；现有测试 `test_calibration_editor.py:541-546` 反而固化了反方向结果（`1000*90000/85000=1059` 对应 estimated=85000, measured=90000，实际是过转场景，应减小却给了增大）。
- 影响：即使修复 2.2 的写回，按当前建议修改 `turn_scale` 会把转角误差向相反方向推大，导致 90° 转角验收更难达标。
- 建议：将公式改为 `current_scale_permille * estimated_mdeg / measured_mdeg`（保持同号校验与上下限），同步修正测试向量，并用真实闭环/台架转向验证欠转与过转两种方向的物理效果。

### 2.4 【High】握手失败不关闭串口/客户端，端口泄漏

- 源码位置：`project/tools/route_editor/controller.py:472-510 connect_transport`：
  - `client.open()` 成功后在 501 行把 `self.connected=True`；随后 505–510 行 `try: return self._handshake()`；
  - `except ControllerError` 只 `_log`/`_notify("error")` 后 `raise`，没有调用 `self.disconnect(silent=True)`/`client.close()`，也没有把 `self.connected` 复位为 False。
  - 对比 `connect_transport` 开头会先 `disconnect(silent=True)`，因此只有“首次打开成功但握手失败”这一路径泄漏。
- 复现（已完成，无硬件；自包含 `BaseTransport` 假传输读超时）：设置 `timeout=0.05, max_retries=0`，`connect_transport` 触发 `ControllerError(TIMEOUT)` 后检查：
  `transport_is_open=True, transport_close_count=0, controller_connected=True, controller_client_not_none=True`。
- 影响：连接一份无响应/错误波特率/会话异常的真实 CH340 端口时，UI 报连接失败但端口仍被 reader 线程和 `SerialClient` 持有；用户转去 HiBurn/VS Code 监视器/重烧时遇到端口占用，或误以为已连接；需要显式点“断开”/重连/退出才释放。
- 建议：把 `client.open()` 之后到 `_handshake` 完成放入统一 `try/except`，任何握手异常都执行 `client.close()`、`self.client=None`、`self.connected=False`、`self.bound=False`（保留本地 `last_result/run_state` 仅在成功同会话恢复时使用），并新增“握手失败后 transport 已关闭且可立即再次打开”的回归测试。

## 3. 中低优先级问题与验证缺口

### 3.1 【Medium】MCU 复位后同一控制器重连仍显示旧结果/旧执行

- 源码位置：`project/tools/route_editor/controller.py:641-680 _handshake` 在 `board_token == ZERO_SESSION` 分支（约 663-676 行）调用 `run_state.reset_for_new_mcu(keep_paths=True)`、清 `board_calibration/calibration_diag/session_token/occupied_token`，但未清实例字段 `self.last_result`（391 行）、`self.last_execution`（396 行）；
- `project/tools/route_editor/app.py:1901-1912 _after_connected` 只要 `controller.last_result is not None` 就调用 `display_result()`；`app.py:1712-1717 on_stop_clicked` 在 `status.run_id==0` 时会回退用 `last_execution.run_id`。
- 复现（临时探针）：执行路线完成并拉取结果后，模拟 `mcu.reset()`、断开并重新 `connect_transport`，板卡 status 返回 `{'state':'idle','run_id':0}`，但 `controller.last_result.run_id=1`、`controller.last_execution.run_id=1`。
- 影响：复位后旧轨迹/采样/摘要仍显示为当前结果，容易误以为板卡仍保有该次结果；点 STOP 可能发送旧 run_id。
- 建议：确认新上电 token 分支时清空 `last_result`、`last_execution`、`status`（或重置为初始 StatusInfo），并清空/提示界面结果区；仅同 token 重连保留并回读结果。补“同一 controller 复位重连后结果区为空”的测试。

### 3.2 【Low–Medium】真实 `mission_hal` 命令队列计数竞态（有效容量少 1）

- 源码位置：`project/firmware/src/mission/mission_hal.c:234-262 mission_hal_command_post`：先 lock 检查 `s_cmd_outstanding >= 16`，解锁后 `osMessageQueuePut`，最后重新 lock 做 `s_cmd_outstanding++`；`264-289 mission_hal_command_poll` 在取到消息后 lock 中 `if (s_cmd_outstanding > 0) s_cmd_outstanding--`。
- 竞态：若队列空（计数 0）时 producer 刚 `Put` 成功、尚未执行 `++`，motion 线程 preempt 并 `Get`+`--`，此时看到计数 0 不减；producer 恢复后 `++` 变 1，而队列实际已空、之后不再有 consume 事件把它归零。此后 tracked 永远比实际队列多 1（若再次在空队列竞态，consumer 会从 1 减到 0 再被 ++ 回 1），因此不会无限累积到 16，但命令空间永久少 1（有效容量 15）且计数不准确。`mission_hal_command_space()` 只读 tracked，可能提前返回 `BUSY`（安全但容量损失）。
- 复现（临时 C 夹具，链接真实 `mission_hal.c`，让 `osMessageQueuePut` 返回前模拟 consumer `mission_hal_command_poll` 取走消息）：连续 16 次后输出 `queue_count=0 outstanding_space=1`，而非预期的 0 空间（队列空时 space 应为 1，但内部计数应为 0；此处空队列后再次 post 仍可成功，说明计数虚高 1；若反复竞态不会累加，只会保持偏移 1）。
- 建议：不要在 Put 外单独维护 pending 计数；直接在锁内 `s_cmd_outstanding++` 后再 Put，Put 失败回滚；或使用 `osMessageQueueGetCount`/把计数更新与队列操作放在同一中断临界区；补充并发/交错测试。

### 3.3 【Medium/Low】mission 未调用 `sampling_cancel`，STOP/结束/超时仍跑完旧采样 job

- 源码位置：`project/firmware/src/sampling/sampling.h:178-184`、`sampling/sampling_service.c:389-397` 定义了 `sampling_cancel(run_id, job_seq)`；但 `mission/mission_hal.h` 没有对应 wrapper，`motion/`、`mission/polyline_mission.c` 全工程只在 sampling 自身文档/实现中出现 `sampling_cancel`，没有任何 mission/STOP/超时/结束/run 替换调用。
- 影响：路线 STOP/取消/告警终止发生在采样进行中时，sampling 线程仍会完成 MQ2/PM2.5（最长约 100-130 ms，包含 280/23/9680 us 脉冲等待）并发布过时结果；若新 run 紧接着派发采样，旧 job 可能占在采样线程/队列前面，压缩新 job 的 1 s 预算余量，极端时新 run 出现不必要的 `SAMPLE_TIMEOUT`。因为结果匹配含 `run_id/job_seq`，过时结果不会被错误写入新 run 的记录（这一点代码正确）。
- 建议：在 `mission_hal` 增加 `mission_hal_sample_cancel(run_id, job_seq)` 转发 `sampling_cancel`，在 STOP/取消/故障终止、`worker_finish_run` 以及采样预算超时/run 替换时调用当前未完成 job 的 cancel；补充“STOP 期间采样被取消/不延迟下一 job”的 host 测试。

### 3.4 【Low / 验证缺口】静态 buffer 符号预算校验未接线

- 源码位置：`project/firmware/scripts/route_car_resources.py:1117` 定义了 `verify_buffer_symbol_budgets(table, symbol_sizes)`，但在整个仓库中检索不到调用者；`verify_foundation.py` 当前只记录 `resource_table_map_size`/MAP 静态大小，不调用该函数验证各注册符号预算。
- 另有符号表一致性问题：`route_car_resources.py:196` 的 `mission/route_store.c:s_staging_id` 与 `:336` 的 `sampling/sensor_adc.c:s_locked_channel` 在 release `-Os` 编译对象 `nm` 中不存在（前者只写不读、后者只在测试 hook 分支读取，被优化消除）。如果直接调用该函数，会因 `missing_symbols` 判失败。
- 当前手工核对：最新静态表已补入 `s_priority_line/len/state`（`route_car_resources.c:176-178`）与 `calibration_diag.c:s_dispatcher`，JSON/宏总预算均为 24596 B；用当前 ARM flags 编译 27 源对象实测静态模块 data/bss（不含 4×2048 线程栈）约 24547 B，余量约 49 B，预算本身目前是够的。
- 建议：删除或条件化被 -Os 消除的符号条目，改从 ELF 符号表自动校验每个 buffer 的 listed symbols + compiler_local_bytes ≤ budget、未登记静态 data/bss 为 0，并在 `verify_foundation.py` 或 build_tests 中真正调用，避免静态预算再次漂移。

## 4. 已核对但本轮不作为缺陷重复报告的点

- **单电机写者**：正常运行时所有 `motor_driver_set_pulse/stop` 只经 `motion_control_step`→`wheel_map_apply_motor` 在 motion 线程执行；`board_park_motors()` 只在启动/失败安全循环与 `route_car_fail_safe` 调用；RX/TX/sampling 线程未发现直接写电机寄存器。
- **Flash 双页持久化/掉电逻辑**：`flash_store.c` 先擦目标页、写新头与载荷、回读校验、最后写 commit 字，旧页在 commit 前保持有效；同内容 SAVE 省略擦写；双页均非空损坏返回 IO；数据布局/CRC/generation 回绕比较一致；主机真实核心互操作测试覆盖了写入失败保留旧页与损坏回退。
- **协议短写/ACK/STOP**：`route_service_tx_poll` 以已完成的 UART 字节数判定 ACK 最终发送后才启动 2000 ms 倒计时；短写分段在当前代码下可续写不截断；STOP 响应已新增独立单槽优先级路径（`route_service.c:81-93,360-461,1574-1593,1773-...`），状态机用 `mission_lock` 保护拷贝互斥；未重复此前 F6 的“控制队列拥堵时 STOP 响应被延后”问题。**注意新 STOP 路径的最终主机回归需在父重跑时确认。**
- **采样定时器倍频**：`sensor_adc.c` 按 APB1 预分频是否为 1 决定是否乘 2；当前 `system_clock_config` 为 AHB=240 MHz、APB1=120 MHz，TMR3 输入 240 MHz，div=239 得 1 MHz，计算正确；TMR3 16 位回绕在 <65 ms 等待内处理正确；ADC 锁/超时/释放路径已检查。
- **中断向量/启动静态内存**：四个 EXINT 强处理函数和 `USART1_IRQHandler` 在源码与旧 ELF 检查中均为强向量；当前旧 ELF 仍是旧源码构建，最终 ARM 重建后必须重新运行 `verify_foundation.py` 确认向量、`_flash_end <= 0x0803F000`、RAM/heap/stack 边界。
- **发布构建优化**：`BUILD.gn` 在审查期间已加入 `cflags_c = ["-Os"]`（04:48）修复 OpenHarmony 工具链在目标 `cflags` 后追加全局 `-O0` 的覆盖问题；此前编译对比显示当前 27 源在 `-O0` 下 app text 116733 B，`-Os` 下 67714 B（差约 49 KB），若没有该修复最终 252 KiB 镜像门禁会失败；本轮快照已有该修复，不再列为当前缺陷，但需最终 ARM 重建验证实际镜像大小。

## 5. 剩余代码缺口与烧录后才能观测

### 5.1 仍需代码/构建收口的缺口

1. 上述 2.1 栈容量、2.2 向导写回、2.3 转角建议方向、2.4 握手失败释放端口是烧录前应先修复/验证的代码项。
2. 2.5–2.7（复位重连缓存、`mission_hal` 队列计数、`sampling_cancel`）建议一并修复，避免首次/重复实板操作踩到边界。
3. `project/dist/firmware`、`project/dist/diagnostic`、`project/evidence/build`、`project/evidence/host/integrated` 均早于本轮最新源码（例如 dist manifest 为 01:34 的旧 build）；必须在最终修复后重跑 `tests/run_all.py`、Windows 113 项 UI 测试、`build_route_car.sh`、`build_diagnostic.sh`，并检查 `verify_foundation` 全部通过、镜像仍在 252 KiB 内。
4. 静态 buffer 校验函数未接线、向导/重连缺少对应回归用例，建议随修复补齐测试。

### 5.2 只能烧录/实板观测、不能由主机测试替代的项目

- 真实 Windows CH340 驱动打开/关闭时的 DTR/RTS 电平与是否产生 NRST/BOOT 复位脉冲；`PyserialTransport` 两阶段代码顺序已符合要求（先 `dtr=False/rts=False` 再绑端口打开），但最终仍须示波器/实板确认复位行为。
- 真实固件在 2048 B（或修改后）线程栈上的水位、最深调用路径 `LOAD/DIAG/GET/DEFAULTS` 是否 HardFault/损坏 RAM（修复后建议用 `osThreadGetStackSpace` 或栈填充读数）。
- 真实 AT32 Flash 擦除/编程耗时、掉电中断恢复、旧页/新页保留、UART 错误标志/TDC 清中断可靠性、EXINT 编码器实际计数/方向/抖动、TMR3 与 ADC2 实际转换时序和 PM2.5 280/23/9680 μs 波形。
- 实际电机 PWM/OEN/轮序、标定后 1 m 直线误差 ≤100 mm 与 90° 转角误差 ≤10° 的五次测量、路线执行/采样/回读端到端实板结果；这些属于硬件验收证据，不应写成主机通过结论。
