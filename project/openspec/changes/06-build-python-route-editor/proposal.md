# Proposal

## Why

最终交付要求烧录后 USB 接电脑打开 Windows 窗口完成首次标定、路线、采样与结果；路线执行需要 Windows 端工具完成首次标定向导（测轮/距离/角）、启动自动加载与诊断显示、米制网格折线绘制、采样点勾选、本地 JSON 保存、串口上传执行和重连结果查看；03/04/05 的协议、状态、采样与结果接口及 02/01 的 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG`/Flash 持久化接口已经定义，窗口可用模拟下位机并行开发并在集中烧录后的实板联调。默认 USB 保持连接完成全流程，脱线运行为可选验收。

## What Changes

- 在 `tools/route_editor/` 建立 Tkinter + pyserial 窗口程序及使用说明：米制网格画布、点击添加折线点、固定起点 `(0,0)`、采样点勾选与 `dwell_ms`、速度/转向速率/失败策略/名称编辑。
- 实现路线 JSON 校验与原子保存：“保存路线”写入本地文件；“保存并执行”依次完成校验、本地原子保存、上传 BEGIN/POINT/COMMIT、EXECUTE 受理确认，保存失败时停在错误提示并阻止上传流程；JSON 策略字段使用小写 `continue`/`stop`，协议帧与路线 CRC 编码为大写 `CONTINUE`/`STOP` 与 0/1。
- 实现 v1 ASCII 行帧协议客户端：随机 64-bit 会话、单调请求号、CRC-16/CCITT-FALSE、同帧重试至多 3 次与默认 1 秒超时、STATUS 查询、大写 `SUMMARY/SAMPLES/TRACE` 分页与 `RESULT_CHANGED` 重查；pyserial 以 `Serial(port=None)` 创建、先置 DTR/RTS 为 False 再绑定端口打开，禁用 DTR/RTS 自动翻转并释放端口占用。
- 处理 ACK 丢失与 MCU 2000 ms 倒计时：发送 EXECUTE 前原子持久化请求水位、`route_id`、`run_id` 与最后请求，持久化失败时停止发送，ACK 后补写响应；倒计时以 MCU 状态与 `countdown_ms` 显示；空 token 识别 MCU 复位，路线因 RAM 清空需重传，标定由 Flash 自动加载并在窗口显示 `calibrated` 与 `DIAG`；非零异 token 显示 `SESSION_BUSY` 其他客户端占用，支持默认 USB 连接与可选脱线后同会话重连查询同一次执行结果。
- 实现重连结果视图：回读摘要、采样和轨迹，在米制网格叠绘计划路线与编码器估计轨迹并分别标注，展示采样原始值、课程换算值、质量与标定状态。
- 实现首次启动向导与标定持久化面板：连接后读取 `CALIBRATE GET STATUS` 与 `DIAG`，显示启动自动加载的版本、`calibrated`、`verified_mask`、故障、保存页 schema/len/generation/slot/CRC 与两页有效标志；无有效保存或未校准时引导巡检四轮映射/方向/起动 PWM、用 `RAW/WHEEL/STRAIGHT_DISTANCE/TURN_ANGLE` 测轮/距离/角并输入尺量结果迭代参数，`CHECK` 后显式 `CALIBRATE SAVE`（响应 `SAVE|generation|calibrated`）；提供 `LOAD`（`LOAD|generation|calibrated`）、`DEFAULTS`（仅 RAM，响应 `DEFAULTS|0`）与 `DIAG` 刷新；仅显式 `SAVE` 写 Flash，仅待机停车可保存，写失败显示 `FLASH_IO` 且旧页保持有效；标定 JSON 保留为记录、备份与可选导入恢复路径。
- 提供可推进时钟的模拟下位机与主机测试，覆盖首次向导（测轮/距离/角）、启动自动加载/诊断、`SAVE/LOAD/DEFAULTS/DIAG`、写失败保留旧页、绘制、校验、原子保存、上传、ACK 丢失重试、默认 USB 连接与可选脱线倒计时、断线重连、历史 USB 回归、结果分页和轨迹叠图，测试证据写入 `evidence/host/editor/`。

## Capabilities

### New Capabilities

- `route-editor`: 首次标定向导（轮/距离/角）、启动自动加载与诊断、米制网格路线绘制与采样点编辑、JSON 校验与原子保存、保存与保存并执行分离、串口协议客户端与重试、MCU 倒计时与重连结果、估计轨迹叠图、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 持久化控制、可选 JSON 导入恢复及模拟下位机/历史 USB 回归测试。

### Modified Capabilities

无。

## Impact

- 依赖 03 `serial-route-service` 的帧、会话、路线事务、执行与结果分页接口（含 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 透传），04 `polyline-missions` 的状态与摘要/轨迹字段，05 `waypoint-sampling` 的采样记录字段，02 `wheel-motion` 的标定 JSON、首次向导动作与持久化响应定义，01 `controller-foundation` 的 Flash 保留页/程序上限与历史 USB/DTR-RTS 测量；开发阶段以模拟下位机并行。
- 产物遵循 README：`tools/route_editor/` 窗口与说明、`tests/editor/` 测试、`examples/routes/` 路线示例、`evidence/host/editor/` 主机证据、`evidence/hardware/editor/` 实板联调记录。课程源码和历史固件保持原样。
