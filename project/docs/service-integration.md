# 串口、任务与采样服务集成接口

本文记录 change 03/04 新增的公共 API、线程归属、队列交接和固件集成入口。字段、帧格式与错误码以 `docs/contracts.md` 和 `tests/protocol/fixtures/protocol_v1.json` 为准。

## 1. 源码与构建清单

串口协议与任务模块源码位于：

| 路径 | 内容 |
| --- | --- |
| `firmware/src/mission/mission_types.{c,h}` | 状态、故障、采样质量、策略枚举与名称 |
| `firmware/src/mission/mission_lock.h` | 短临界区封装；固件使用 `LOS_IntLock/Restore`，主机测试用 `ROUTE_CAR_HOST_TEST` 空锁 |
| `firmware/src/mission/route_store.{c,h}` | BEGIN/POINT 暂存、COMMIT 原子替换、30 s 暂存过期、规范 little-endian `route_crc` |
| `firmware/src/mission/result_store.{c,h}` | 摘要/128 采样/256 轨迹、轨迹递增间隔压缩、分页读取、`result_version` |
| `firmware/src/mission/polyline_mission.{c,h}` | 任务状态机、倒计时、子阶段、故障、轨迹、采样协调、持久化命令入口 |
| `firmware/src/mission/mission_hal.{c,h}` | 任务核心到 `motion_control`、`sampling`、`serial_cmd_q`、持久化的适配边界 |
| `firmware/src/mission/mission_hal.c` | 固件适配实现：`motion_cmd_*`、`motion_get_*`、`sampling_request/poll_result`、`calibration_persist_command` |
| `firmware/src/serial/protocol_codec.{c,h}` | v1 行帧编码、CRC-16/CCITT-FALSE、严格十进制/十六进制解析、错误码名称 |
| `firmware/src/serial/protocol_port.{c,h}` | 串口/队列/标定分发传输边界 |
| `firmware/src/serial/protocol_port.c` | 固件实现：`uart1_write/read`、`route_car_tx_control_queue`、`route_car_tx_telemetry_queue`、`calibration_command`/`calibration_persist_command` |
| `firmware/src/serial/route_service.{c,h}` | 强 hook `route_car_serial_init/rx_thread_body/tx_thread_body`、会话、幂等缓存、路线事务、EXECUTE/STOP、RESULT 分页、CALIBRATE 分发、遥测 |

`firmware/src/BUILD.gn` 由父代理维护，接入时把以上 `.c` 文件加入 `route_car_app` 的 `sources`（`route_car_resources`、`motion`、`sampling`、`platform/calibration_persist` 与 `flash_store` 由各自归属方加入）。

## 2. 线程与资源归属

- 唯一写电机与任务的线程是平台 `motion` 线程。`motion/route_car_motion_hooks.c` 在 `motion_control_step()` 返回当前毫秒时间后调用强符号 `mission_step(now_ms)`。
- `polyline_mission.c` 定义强符号 `void mission_step(uint32_t now_ms)`。`route_car_motion_step()` 直接调用它，任务状态机、轨迹写入、`result_store` 写入、采样结果接收、持久化执行均在该周期内完成。
- `route_service.c` 定义强符号 `int route_car_serial_init(void)`、`void route_car_serial_rx_thread_body(void)`、`void route_car_serial_tx_thread_body(void)`。RX 线程排空 `uart1_port` 的 1024 B RX 环、解析行帧并提交命令；TX 线程从 `route_car_tx_control_queue`（8 × 256 B）逐帧发送，遥测走 `route_car_tx_telemetry_queue`（1 × 256 B）。
- 串口到运动线程的命令经 `route_car_serial_cmd_queue`（16 × 32 B，`mission_cmd_t`）交接：`ROUTE_COMMITTED`、`EXECUTE`、`CAL_PERSIST`。队列满时路线 COMMIT/EXECUTE 返回 `BUSY`。
- `STOP` 使用独立原子待处理标记，不经过 `serial_cmd_q`；`mission_step` 在每个周期开始优先应用，随后 `route_service_poll` 将 `OK|STOP|<run_id>|<state>` 放入专用单槽优先级缓冲（不占 8 项 `tx_control_q` 与 deferred 槽）。TX 线程在当前帧结束后先于控制队列/deferred/遥测取该槽发送；缓存中的 STOP 重试同样走优先槽。优先级槽仍走正常 UART 完成计数与 500 ms 发送计时；槽占用时后续 STOP 响应留在 pending-stop 槽内按序重试，无阻塞、无长关中断、无动态分配。
- `CALIBRATE SAVE/LOAD/DEFAULTS` 通过 `serial_cmd_q` 的 `CAL_PERSIST` 命令在 `mission_step` 内执行 `calibration_persist_command()`，响应经 `route_service_poll` 回传；整个持久化期间（从命令投递到响应生成）`BEGIN/POINT/COMMIT/EXECUTE` 以及除 `GET/DIAG/STOP` 外的 `CALIBRATE` 动作返回 `BUSY`，`STATUS/OPEN/RESULT/STOP` 与 `CALIBRATE GET/DIAG/STOP` 保持可用。持久化在运动线程获取 `route_car_calibration_mutex()` 执行，`GET/DIAG` 与其它标准标定动作在 RX 线程经同一互斥锁调用 `calibration_command()`/`calibration_persist_command("DIAG")`；测试动作由 `calibration_command` 投递运动后端。Flash 读写期间不持有中断锁，也不在 ISR 中等待。
- 会话请求边界：`request` 在当前上电期间唯一，零 session `STATUS`（绑定前/重连 token 发现）与已绑定 `STATUS` 一样占用请求号并推进全局高水位；`STATUS` 为只读查询，同一请求号可重试返回当前快照，但若该号已属于其他副作用请求则返回 `REQUEST_CONFLICT`。`STATUS 1` 后 `OPEN 1` 返回 `REQUEST_CONFLICT`，`OPEN 2` 正常绑定。其他 token 的 `OPEN` 在修改高水位或缓存前返回 `SESSION_BUSY`；错误响应帧头回显请求帧的 session token，便于客户端关联 `SESSION_BUSY/BAD_SESSION`。
- 描述符：`route_service_poll(now_ms)`（RX 线程）、`route_service_tx_poll(now_ms)`（TX 线程）、`mission_step(now_ms)`（运动线程）、`mission_get_status/accept_execute/request_stop`（RX/TX 线程短临界区快照与受理）。

## 3. 公共 API

### 3.1 任务核心（`mission/polyline_mission.h`）

```c
void mission_init(void);
void mission_step(uint32_t now_ms);
void mission_get_status(uint32_t now_ms, mission_status_t *out);
bool mission_task_active(void);
mission_state_t mission_get_state(void);
bool mission_on_route_committed(uint32_t route_id, uint32_t route_crc);
bool mission_command_space_available(void);
mission_execute_result_t mission_accept_execute(
    uint32_t route_id, uint32_t run_id, uint32_t now_ms,
    mission_execute_info_t *out);
void mission_notify_ack_sent(uint32_t run_id, uint32_t now_ms);
void mission_notify_ack_failed(uint32_t run_id, uint32_t now_ms);
mission_stop_result_t mission_request_stop(uint32_t run_id, uint32_t *token);
bool mission_stop_applied(uint32_t token, mission_state_t *state_out);
void mission_on_calibration_fault_cleared(void);
void mission_on_calibration_checked(bool calibrated);
bool mission_post_persist(uint8_t action, uint32_t *token);
bool mission_persist_result(uint32_t token, mission_persist_result_t *out);
```

`mission_accept_execute` 校验已提交路线、标定、故障锁存与活动状态；同一 `(route_id, run_id)` 返回当前状态和剩余倒计时。受理时写入 `countdown_pending_ack`（状态 `countdown`，`countdown_ms=2000`），ACK 最终字节由 TX 线程调用 `mission_notify_ack_sent` 后以单调时钟计算 2000 ms 截止；500 ms 未完成由 `mission_notify_ack_failed` 转 `TX_TIMEOUT`。

### 3.2 传输与标定边界（`mission/mission_hal.h`、`serial/protocol_port.h`）

- 固件 `mission/mission_hal.c` 调用 `motion_cmd_straight/turn/stop`、`motion_get_pose`、`motion_reset_pose`、`motion_get_wheel_state`、`motion_get_calibration_summary`、`motion_get_dt_stats`、`motion_reset_dt_stats`、`motion_calibration_test_active`、`sampling_request`、`sampling_poll_result`、`sampling_cancel`；`mission_hal_sample_cancel(run_id, job_seq)` 由任务核心在 STOP/取消/故障终止、finish、采样预算到期及 run 替换路径调用。<br>`mission_hal_command_post` 在 `osMessageQueuePut` 前原子预占 `s_cmd_outstanding`，Put 失败回滚，consumer 在 Put 期间取出消息不会造成计数虚高。
- `mission_hal_get_uart_counters` 读取 `uart1_rx_overflow()` 与 `uart1_tx_dropped()`，写入终态摘要。
- 固件 `serial/protocol_port.c` 用 `uart1_write/uart1_read/uart1_tx_completed` 驱动字节收发，整行经 `osMessageQueuePut(route_car_tx_control_queue(), ...)` / `route_car_tx_telemetry_queue()` 发送；宿主测试在同名函数上提供虚拟时钟、虚拟 UART 完成、虚拟运动/采样与 CALIBRATE mock。
- `route_port_calibration_dispatch` 对 `SAVE/LOAD/DEFAULTS/DIAG` 调 `calibration_persist_command`，其余动作调 `calibration_command`；`mission_hal_persist_execute` 在运动线程执行 `SAVE/LOAD/DEFAULTS`。串口层把 `NOT_CALIBRATED`/`PERSIST_EMPTY`/`PERSIST_IO` 归一化为 `INCOMPLETE` 或 `FAULT`/`NO_SAVED`/`FLASH_IO`。

### 3.3 串口服务（`serial/route_service.h`）

```c
void route_service_init(void);
void route_service_poll(uint32_t now_ms);
void route_service_tx_poll(uint32_t now_ms);
void route_service_feed_byte(uint8_t byte, uint32_t now_ms);
void route_service_feed_bytes(const uint8_t *data, uint32_t len, uint32_t now_ms);
void route_service_get_stats(route_service_stats_t *out);
void route_service_set_telemetry_enabled(bool enabled);
bool route_service_telemetry_enabled(void);
```

状态与行为：

- 帧上限 256 字节（含 `@` 与 `\n`），兼容 CRLF；超长帧丢弃至下一换行，半帧 500 ms 超时清理。
- `session` 固定 16 位十六进制；`STATUS` 支持全零 session 发现当前 token；`OPEN` 绑定与重试；其它请求校验当前 token。
- 最近 8 个有副作用请求保存完整输入与响应；同 ID 同输入复发原响应，同 ID 异输入 `REQUEST_CONFLICT`，被淘汰旧请求 `STALE_REQUEST`。`STATUS/RESULT` 每次按当前快照生成；`EXECUTE` 同请求重试按当前状态与剩余倒计时重新生成响应。
- `route_store` 暂存与活动路线分离；规范 little-endian `route_crc` 与 `tests/protocol/fixtures/protocol_v1.json` 的 `F003/61443` 一致。
- `EXECUTE` 受理响应经控制队列发送，TX 线程以 `route_port_tx_completed()` 确认最终字节；500 ms 超时调用 `mission_notify_ack_failed`。
- `STOP` 响应在运动线程应用后生成；`RESULT` 仅在终态分页，运行中返回 `BUSY`，结果替换返回 `RESULT_CHANGED`；每页最多 8 条，ITEM 帧后跟 END 帧，`limit` 必须在 1–8。
- 异步遥测使用 `request=0`、`EVENT|STATE|<state>|<run_id>|<point_index>|<countdown_ms>|<fault>`，仅 `countdown/running` 期间最多 5 Hz（200 ms 间隔），单槽满时丢弃并计入 `telemetry_dropped`。

## 4. 与持久化、UI 的接口约定

- `CALIBRATE SAVE/LOAD/DEFAULTS` 响应字段沿用父代理 `docs/persistence-integration.md`：`SAVE|generation|calibrated`、`LOAD|generation|calibrated`、`DEFAULTS|0`；`DIAG` 返回完整快照字段。固件 `calibration_persist_command` 已提供这些字段，串口层直接组帧。
- 启动自动加载由平台在 `motion` 初始化后、启动门打开前调用 `route_car_calibration_restore()`；串口服务初始化调用 `route_store_init()` 与 `mission_init()`，清空路线、结果、会话与任务状态。
- `CALIBRATE CLEAR_FAULT` 成功后调用 `mission_on_calibration_fault_cleared()`，`CHECK` 成功后调用 `mission_on_calibration_checked(calibrated)`；故障锁存后 `COMMIT` 保持 `fault` 状态，需 `CLEAR_FAULT` 且 `CHECK` 返回 `calibrated=1` 后才受理新 `EXECUTE`。

## 5. 主机验证命令

```bash
cd project/tests/protocol
bash run_tests.sh
cd ../missions
bash run_tests.sh
```

协议脚本运行 `test_protocol_codec`、`test_route_service` 与 Python `test_protocol_fixtures.py`；任务脚本运行 `test_result_store` 与 `test_mission`。全部测试直接编译 `firmware/src/mission`、`firmware/src/serial/route_service.c`、`protocol_codec.c` 真实核心，并以 `tests/missions/host_sim.c` 提供虚拟时钟、虚拟运动、虚拟采样与队列。
