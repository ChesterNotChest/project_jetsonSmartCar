# Design

## Context

本设计以 `docs/contracts.md`、`docs/acceptance.md`、`README.md`、`ROADMAP.md`、`03-add-serial-route-service/design.md`、`04-execute-polyline-missions/design.md`、`05-sample-at-waypoints/proposal.md` 与 `02-calibrate-wheel-motion/design.md` 为输入。项目路径相对 `project/`。

- 协议与模型：03 定义 v1 ASCII 行帧、CRC-16/CCITT-FALSE、会话 token、请求去重、路线事务、MCU 2000 ms 倒计时、STOP、RESULT 分页与 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 透传；04 定义 `SUMMARY`/`TRACE` 字段与终态；05 定义 `SAMPLES` 字段、质量与换算公式/标定状态；02 定义标定 JSON、`CALIBRATE` 全部动作、CAL1 载荷与 Flash 记录 schema；01 定义 Flash 保留页/252 KiB 上限与历史 USB 测量。字段精确编码以 `tests/protocol/fixtures/` 与 `docs/contracts.md` 扩展节为准。
- 窗口运行环境：Windows Python 3（Miniconda `jetson` 或系统 Python）、Tkinter 标准库、pyserial；串口为 CH340 对应的 COM 口，USART1 PA9/PA10、115200 8N1、无流控。01 的实板测量给出 USB 插拔与 DTR/RTS 对复位的影响，窗口打开端口时禁用自动翻转并验证驱动行为；默认保持 USB 连接完成标定、路线、采样与结果回读，脱线运行为可选验收分支。
- 交付边界：`tools/route_editor/` 放窗口、模块与使用说明；`tests/editor/` 放主机测试；`examples/routes/` 放版本化路线示例；`evidence/host/editor/` 与 `evidence/hardware/editor/` 放测试与实板证据。窗口开发以模拟下位机并行，接口固定后与 03/04/05 实板联调。

## Goals / Non-Goals

**Goals:**

- 提供可用的 Tkinter + pyserial 窗口：首次启动/连接后显示自动加载标定状态与 Flash 诊断，首次标定向导引导测轮、距离与角并显式 `SAVE`；米制网格点击绘制折线、固定起点、采样点与 `dwell_ms`、速度/转向速率/策略/名称编辑、列表与画布同步。
- 路线 JSON 严格校验与原子保存；分离“保存路线”和“保存并执行”，后者完成校验、保存、上传、提交确认、EXECUTE 受理与本地运行状态持久化。
- 串口客户端实现 v1 帧、CRC、会话绑定、请求号重试、STATUS/RESULT 分页、RESULT_CHANGED 重查、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 字段解析、DTR/RTS 禁用与端口释放。
- 正确处理 ACK 丢失、MCU 2000 ms 倒计时、默认 USB 保持连接与可选脱线倒计时拔线、同会话重连读取同 run_id 结果以及 MCU 复位识别；复位后路线需重传，标定由 Flash 自动加载使 `calibrated=1`，窗口显示 `DIAG` 并避免无条件重传标定。
- 在米制网格叠绘计划路线与编码器估计轨迹并分别标注，展示摘要、采样表、质量、公式、标定状态与轨迹。
- 集成首次标定向导、自动基础标定与四轮自检、`SAVE/LOAD/DEFAULTS/DIAG` 持久化/诊断控制与标定 JSON 校验/可选导入恢复；仅显式 `SAVE` 写 Flash，仅待机停车可保存，写失败保留旧页；未校准时阻止执行。
- 以可推进时钟的模拟下位机覆盖主机端到端、持久化双页模型、首次向导/启动/诊断与历史 USB 回归测试，并完成集中烧录后的 Windows 实板联调记录。

**Non-Goals:**

- 固件承担定时、闭环、状态机和采样，窗口承担配置与观察；课程资料和串口日志流程保持原样。
- 轨迹显示采用编码器估计值，计划路线来自本地 JSON，外部尺量用于评价实际误差。
- 使用说明提示切换前释放 VS Code 监视器与烧录工具占用；窗口退出时关闭自身串口句柄。

## Decisions

### 1. 模块布局与产物路径

- `tools/route_editor/route_editor.py`：命令行入口与 `--mock` 演示模式，组装主窗口、控制器与默认配置。
- `tools/route_editor/app.py`：Tkinter 界面（画布、参数面板、按钮、状态日志、结果摘要、采样表、首次标定向导与启动/诊断/持久化面板）与事件队列调度。
- `tools/route_editor/route_model.py`：`Waypoint`/`Route` 数据模型、单位转换、范围校验、规范路线字节与 `route_crc` 计算、JSON 字典互转。
- `tools/route_editor/file_store.py`：UTF-8 JSON 读取、严格校验与同目录临时文件原子保存。
- `tools/route_editor/run_state.py`：本地运行状态持久化（会话 token、route_id、run_id、最后请求与响应、路线路径）。
- `tools/route_editor/protocol.py`：ASCII 行帧编码/解码、CRC、字段解析、长度上限与错误码定义。
- `tools/route_editor/serial_client.py`：pyserial 端口封装、reader/worker 线程、请求-响应关联、同帧重试、STATUS 兜底与端口释放；提供可注入 mock transport 的接口。
- `tools/route_editor/calibration.py`：02 定义的标定 JSON 校验、首次向导参数与动作序列生成、`SAVE/LOAD/DEFAULTS/DIAG` 动作与响应解析、GET 读回比对与持久化字段校验（由 02 交付，本窗口调用）。
- `tools/route_editor/mock_mcu.py`：模拟下位机与字节流注入接口。
- `tools/route_editor/README.md`：依赖、运行、mock 模式、状态文件位置、端口释放、测试命令、实板流程与故障排查说明。
- 测试位于 `tests/editor/`，示例位于 `examples/routes/`；运行记录写入 `evidence/host/editor/`，实板联调记录写入 `evidence/hardware/editor/`。

### 2. 米制网格、坐标与交互

- 世界坐标保持 +X 向右、+Y 向上、朝向角以 +X 为 0 且逆时针为正，初始朝向 `90000 mdeg`（+Y）；画布使用 `scale_px_per_m` 与原点 `(origin_x, origin_y)` 变换，`x_canvas = origin_x + x_mm * scale/1000`、`y_canvas = origin_y - y_mm * scale/1000`，点击反算后用整数四舍五入得到 `x_mm/y_mm`。
- 网格按 100 mm 次网格与 1 m 主网格绘制，刻度标签以米显示；画布显示 `(0,0)` 起点、轴标签、初始朝向箭头与当前比例；窗口调整大小时重绘画布，保持世界坐标数据不变。
- 路线初始包含固定起点 `(0,0)`，`sample` 可由复选框切换，默认 `false`，`dwell_ms=0`；点击网格从索引 1 开始追加点，默认 `sample=false`、`dwell_ms=0`，最多 32 点，至少 2 点才能保存或执行。新点校验 `[-2000,2000] mm` 与到上一点距离 `>=50 mm` 后加入；失败在状态栏显示原因并保留原路线。
- 点列表显示 0-based 索引、`x_mm/y_mm`、采样勾选、`dwell_ms` 输入和删除末尾点操作；画布用编号、折线、采样点不同形状/颜色区分，列表与画布共享同一 `Route` 对象并通过控制器刷新。
- 参数控件限制：名称非空 UTF-8 字符串；速度 `50..200 mm/s`；转向速率 `5000..30000 mdeg/s`；策略在本地 JSON 使用小写 `continue`/`stop`，上传 BEGIN 与 `route_crc` 时分别编码为大写 `CONTINUE`/`STOP` 与 `0/1`；`dwell_ms` `0..10000`；输入非法时控件回退并提示，模型始终保存合法值。

### 3. 路线模型、JSON 校验与原子保存

- `Route` 字段与 `docs/contracts.md` 一致：`format_version=1`、`name`、`start_heading_mdeg=90000`、`speed_mm_s`、`turn_rate_mdeg_s`、`sample_failure_policy`、`waypoints[]`（`x_mm`、`y_mm`、`sample`、`dwell_ms`）。JSON 文件不包含 `route_id` 与 `route_crc`，二者由窗口上传时按 03 规范生成。
- 校验规则：JSON 必须为对象且字段类型正确；整数校验拒绝布尔值；`format_version` 非 1 返回 `BAD_VERSION`；`start_heading_mdeg` 非 90000 返回 `INVALID_HEADING`；点数 2–32 返回 `POINT_COUNT`；起点非 `(0,0)` 返回 `START_POINT`；坐标范围、速度、转向速率、dwell 越界返回 `RANGE`；相邻点欧氏距离平方 `<2500` 返回 `SEGMENT_TOO_SHORT`；`sample` 非布尔、策略非小写 `continue`/`stop`、未知字段返回 `TYPE` 或 `BAD_FIELD`。所有错误携带字段路径与中文说明。上传时策略映射 `continue→CONTINUE/0`、`stop→STOP/1`。
- `route_crc`：按合同把 `route_id`、点数、速度、转向速率、策略编码为无填充 little-endian 字节序列，随后按点序串联 `i32 x_mm`、`i32 y_mm`、`u8 sample`、`u16 dwell_ms`，使用 CRC-16/CCITT-FALSE 计算；其中策略字节取小写 `continue=0`、`stop=1`，`route_id` 按会话单调非零递增，在每次上传前分配并写入运行状态，同一次上传重试复用同一 `route_id` 与 CRC。
- 原子保存 `file_store.save_route_atomic(path, route)`：先完整校验并序列化 UTF-8 JSON 文本；在目标目录创建 `tempfile.NamedTemporaryFile(delete=False, dir=parent, prefix=f".{name}.", suffix=".tmp")`，写入文本、`flush()`、`os.fsync(fd)`、关闭；用 `os.replace(temp, path)` 原子替换。任一阶段异常时删除临时文件、保留目标旧文件并返回 `SAVE_FAILED` 及原因；成功后可读回校验或记录文件路径与 SHA-256。读取使用 UTF-8 解码并完整校验后构造对象。
- 原子写同样用于 `run_state.py`，默认状态路径 `%LOCALAPPDATA%\RouteEditor\last_run.json`，环境变量 `ROUTE_EDITOR_STATE_DIR` 可覆盖用于测试；状态包含 `state_version=1`、`session_token`、`request_counter`（当前请求水位）、`route_id`、`run_id`、`last_request`（请求号、verb、帧文本）、`last_response`、`route_path`、`updated_at`。每次 OPEN、COMMIT、STOP 与 STATUS 更新时原子写入；发送 `EXECUTE` 前必须先原子写入请求水位、`route_id`、`run_id` 与最后请求，写入失败时停止发送；收到 ACK 后补写响应，读取失败回到空状态并提示。

### 4. 串口客户端、协议与线程模型

- `protocol.py` 按 v1 编码：`@1|<session>|<request>|<verb>|<fields>|<crc>\n`；CRC-16/CCITT-FALSE（poly `0x1021`、init `0xFFFF`、xorout 0、不反射）覆盖 `1|...` 到最后一个数据字段的 ASCII 字节，排除 `@`、CRC 前 `|`、CRC 与换行；CRC 输出四位大写十六进制；session 为 16 位十六进制；request 为 `1..UINT32_MAX`；完整帧上限 256 字节；接收兼容 CRLF。编码器校验字段数量与数字范围，解码器按换行分帧、重组分片/粘包、丢弃超长与坏 CRC 并计数。
- `serial_client.py` 使用 pyserial 两阶段打开：先创建 `serial.Serial(port=None, baudrate=115200, bytesize=8, parity='N', stopbits=1, timeout=..., write_timeout=..., xonxoff=False, rtscts=False, dsrdtr=False)`，在绑定端口前显式设置 `dtr=False`、`rts=False`，即 `s.port = port; s.open()`，避免打开瞬间 DTR/RTS 跳变触发复位；打开失败报告占用/驱动错误，关闭时在 `finally` 中关闭句柄释放端口。打开前提示用户确认 VS Code 监视器与烧录软件已释放端口。
- 客户端使用一个后台 I/O/工作线程与队列：UI 线程提交任务并通过 `queue.Queue` + `root.after(50, ...)` 更新界面，Tk 主线程不执行阻塞读写或等待。后台线程读取串口字节并分帧，按 request 关联响应；超时默认 1 秒，控制请求（OPEN/BEGIN/POINT/COMMIT/EXECUTE/STOP/CALIBRATE）超时后重发同一帧至多 3 次，保持相同 session 与 request；仍超时时发送新的 STATUS 请求（新 request 号）查询当前状态并返回，不自动更换 run_id 或 route_id。
- 会话流程：连接后先以全零 session 发送 STATUS 读取当前 token、state、route_id、run_id、countdown_ms、fault、calibrated。token 为 0 表示 MCU 复位或尚未绑定：清空当前运行关联、生成随机 64-bit 非零 token（`secrets` 或 `os.urandom`，格式化为 16 位十六进制）并发送 OPEN 绑定，随后提示重新上传路线；标定由启动自动加载，OPEN 后立即查询 `CALIBRATE GET STATUS` 与 `DIAG`，若 `calibrated=1` 则直接可用，若未校准或保存无效则进入首次标定向导。token 等于本地保存 token 时复用原会话并显示原任务状态；token 非零且与保存值不同时显示 `SESSION_BUSY` 与其他客户端占用，保留本地状态并按需读取 STATUS/RESULT，等待占用释放或 MCU 复位。请求号在每次上电会话内从 1 单调递增，重启窗口后如 token 不变则从状态文件恢复 request 水位，确保不重用旧请求号；空 token 确认 MCU 复位后从 1 开始新会话。
- 错误处理：`ERR` 帧携带原 verb 与错误码，映射为界面提示与建议操作（如 `BUSY` 等待任务结束、`NOT_CALIBRATED` 上传标定、`NO_ROUTE` 重新提交、`REQUEST_CONFLICT` 重新查询 STATUS）；坏帧与超长帧记录计数并继续读取后续帧；断线时任务失败保留本地状态并允许重新连接。

### 5. 保存并执行、ACK 丢失与 MCU 倒计时

- “保存路线”按钮：调用 `file_store.save_route_atomic`，成功后更新窗口标题/状态栏与最近文件路径；失败显示 `SAVE_FAILED` 与原因，内存路线与旧文件保持可用；该流程不打开或写入串口。
- “保存并执行”流程：
  1. 校验路线与至少 2 个点；未通过时显示错误并结束。
  2. 若尚无本地文件路径先提示选择文件；执行原子保存；保存失败显示错误并结束，串口保持原状态且不发送任何路线上传帧。
  3. 确认串口连接与 STATUS；检查 `calibrated=1`，为 0 时显示 `NOT_CALIBRATED` 并引导进入首次标定向导或可选 JSON 导入恢复（`CHECK` 后显式 `SAVE`），结束本次执行。
  4. 分配新的非零 `route_id` 与 `run_id`（会话内单调），计算 `route_crc` 与 `EXECUTE` 请求号；依次发送 `BEGIN(route_id,count,speed,turn_rate,policy)`、全部 `POINT(route_id,index,x,y,sample,dwell)`、`COMMIT(route_id,route_crc)`（策略编码大写 `CONTINUE`/`STOP`），每个请求按第 4 节重试并核对 COMMIT 响应点数与 CRC。
  5. 发送 `EXECUTE(route_id,run_id)` 前先将 `request_counter`（下一/当前请求水位）、`route_id`、`run_id`、会话 token、最后请求帧与路线路径原子写入 `last_run.json`；本地缓存/持久化失败时显示错误并停止发送 `EXECUTE`，保持已提交路线状态不变。写入成功后发送 `EXECUTE`；ACK 丢失时重试同一帧至多 3 次，保持同一 `(route_id,run_id)` 与 request；收到受理响应后补写 `last_response` 与状态；仍无响应时查询 STATUS：若 STATUS 的 `route_id/run_id` 与本次相同且状态为 countdown/running/completed/fault，则显示已受理并按 MCU 状态继续；若处于 ready 且 run_id 不同，则提示未受理并允许用户重新执行（新 run_id）；若状态无法确认，保留运行状态并提示重新连接后查询。
  6. 受理后界面显示 `run_id`、`state`、`countdown_ms=2000` 与“下位机已接受执行，默认保持 USB 连接；脱线验收可在倒计时期间拔线”，补写运行状态响应；窗口按 MCU 状态显示倒计时，不用本地计时启动任务或修改截止时间。
- 本地状态更新时机：OPEN 成功记录 token；BEGIN/POINT/COMMIT 更新请求水位与 route_id；发送 EXECUTE 前原子记录请求水位、run_id、route_id 与最后请求，ACK 后补写响应；STOP 记录请求与结果；STATUS 查询更新最近状态。ACK 丢失或断线重启窗口后读取 `last_run.json`，先 STATUS 核对 token 与 run_id，同 token 时查询同一次执行，不重复提交新 run_id；状态文件读取失败时提示重新查询 STATUS 并按结果恢复。
- 默认连接与可选脱线：默认保持 USB 连接，窗口持续轮询/刷新 STATUS 并在终态分页读取结果。可选脱线验收或异常断线时窗口检测串口读失败/设备移除后显示连接断开、保留 `run_id` 与已保存状态、不发送取消；重连时先零 session STATUS：同 token 显示当前状态/终态并可读取结果；空 token 表明 MCU 已复位，清空当前运行关联并重新绑定会话、提示重新上传路线，随后通过 `GET STATUS`/`DIAG` 确认 Flash 标定自动加载的 `calibrated` 与保存页信息；非零异 token 显示 `SESSION_BUSY` 与其他客户端占用，保留本地状态并等待释放或复位。
- 停止按钮：使用当前 `run_id` 发送 `STOP` 并按同一帧重试；界面显示 MCU 返回的 `cancelled` 或状态错误。窗口轮询/刷新 STATUS 时按按钮状态控制频率，避免与上传争用串口队列。

### 6. 重连结果、采样与轨迹叠图

- 结果读取：`RESULT` 请求字段为 `run_id,kind,offset,limit`，`kind` 使用大写 `SUMMARY`/`SAMPLES`/`TRACE`，`limit` 限制 1–8；`SUMMARY` 读取单条，`SAMPLES` 与 `TRACE` 循环分页直至 `next_offset >= total`，每页校验响应属于当前 `run_id` 与 kind。若任一页返回 `RESULT_CHANGED`，从 `offset=0` 重新读取当前 `run_id` 全部结果，最多重试 3 轮后提示结果持续变化；`NO_RESULT`、`BAD_RUN`、`STALE_RUN` 显示对应错误并保留计划路线。
- 摘要与采样显示：摘要面板按合同显示 `state`、`fault`、`reached_count`、`sample_count`、`trace_count`、`records_truncated`、`trace_interval_ms`、`rx_overflow`、`tx_dropped`、`max_control_interval_us`、`calibration_version`；采样表按记录顺序显示 `point_index`、`timestamp_ms`、`x_mm`、`y_mm`、`heading_mdeg`、`gas_adc`、`gas_permille`、`gas_quality`、`pm_adc`、`pm_course_milli`、`pm_quality`、公式标识/单位/标定状态，转换失败值 `-1` 与 `OK/TIMEOUT/INVALID` 使用不同样式，截断标志在摘要与表格提示。
- 轨迹叠图：使用与编辑画布相同的米制坐标变换，计划路线用实线+点编号+起点朝向箭头，编码器估计轨迹用虚线/不同颜色并带时间顺序标记，图例与画布标题明确写出“计划路线”和“编码器估计轨迹”；若本地无对应路线文件，仍单独绘制估计轨迹并标注；轨迹与采样位置可点击/悬停查看字段。结果刷新不清除当前编辑路线，结果视图与编辑视图通过标签页或分栏区分。
- 估计轨迹与采样图导出可选，证据记录中保存界面截图与日志文本；实板测量同时以尺量和外部拍摄为参照，界面显示采用“编码器估计轨迹”标注。

### 7. 首次标定向导、启动自动加载、持久化控制与诊断

- 启动与会话：窗口连接后以零 session STATUS 发现会话并 OPEN，随后发送 `CALIBRATE GET STATUS` 与 `CALIBRATE DIAG`，显示 `cal_ver`、`complete`、`calibrated`、`verified_mask`、`fault`、Flash `schema/length/generation/slot/crc32`、`slot0_valid/slot1_valid`。未保存记录时显示无有效页并进入首次向导；已保存有效记录时显示自动加载结果与参数版本，`calibrated=1` 且无故障时可直接进入绘制/执行流程。复位后路线清空需重传，标定保持可用，窗口不无条件重传标定；非零异 token 显示 `SESSION_BUSY`。
- 首次向导步骤：第一步架空测轮，逐轮提示手转检查编码器计数与方向，再按轮发送 `WHEEL`（固定安全参数 `speed=100 mm/s`、`duration=800 ms`）读取计数与故障，记录四轮映射/符号/`pwm_start`/`pwm_deadzone`；RAW（`pulse=200`、`duration=500 ms`）保持为收起的高级台架区独立入口；第二步设置 `SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`×4、`SET_TURN`、`SET_LIMITS`；第三步引导测距离与角：提示摆车到原点朝 +Y，发送 `STRAIGHT_DISTANCE`（50–1000 mm、有界速度）与 `TURN_ANGLE`（±3000–±180000 mdeg、有界速率），按 `ACCEPTED` 的 `duration_ms`/`timeout_ms` 轮询 `GET TEST`，显示目标值、编码器估计与用户输入的尺量距离/角标角度，记录测量表并提示调整 `counts_per_m`、`forward_scale_permille`、`turn_effective_track_mm`、`turn_scale_permille` 后用 `SET_*`/`GET` 核对；第四步发送 `CHECK` 确认 `calibrated=1`，启用“保存标定”按钮发送 `CALIBRATE SAVE`。向导全程经既有 `CALIBRATE` verb 与 USB 串口发送，默认 USB 保持连接。
- 持久化与诊断控制：`SAVE` 仅在任务 `idle`/`ready`、无活动任务/标定测试、四轮停车且轮速停稳、`calibrated=1` 时可用；按钮显式触发并显示返回的 `generation/calibrated`（`SAVE|generation|calibrated`），并刷新 `DIAG` 显示 schema/len/generation/slot/CRC，失败返回 `FLASH_IO`/`INCOMPLETE`/`FAULT`/`BUSY` 时显示错误且保留旧页与当前 RAM 参数。`LOAD` 读取最新有效页恢复 RAM 并刷新参数与状态，返回 `LOAD|generation|calibrated`，无记录返回 `NO_SAVED`，校验/读取失败返回 `FLASH_IO`，任务故障返回 `FAULT`；`DEFAULTS` 仅将 RAM 恢复内置默认值并在确认后执行，返回 `DEFAULTS|0`，不改写 Flash；`DIAG` 面板可随时刷新两页有效标志、schema/len/generation/slot/CRC 与当前 RAM 状态；`CHECK` 重新判定 `calibrated`。`calibrated=0` 时“保存并执行”在执行前提示并停止，引导进入向导、`LOAD` 或可选 JSON 导入。
- 标定 JSON 与台架测试：保留 02 标定 JSON 校验、字段路径错误提示、`RESET`/各 `SET_*`/`GET`/`CHECK` 导入序列与 `RAW/WHEEL/STRAIGHT/TURN/STRAIGHT_DISTANCE/TURN_ANGLE/STOP` 手动测试；JSON 作为记录、备份与可选恢复路径，导入并 `CHECK` 通过后可按需 `SAVE`。`verified_mask` 显示最近台架诊断证据，`CHECK` 按完整有效参数判定 `calibrated`，启动自动加载/`LOAD` 恢复已保存证据；初次标定通过向导完成轮/距离/角实测并保存验收 JSON 与 Flash 记录。
- 自动标定采用 iCar 顺序 M1 左前、M2 左后、M3 右前、M4 右后。逻辑 FL/FR/RL/RR 依次下发 MAP 1/3/2/4、编码器符号 −/+/+/+、电机符号 −/−/+/−。前后互换选项将 MAP 改为 2/4/1/3，符号跟随物理通道。原有 JSON 按文件值加载。
- 两份镜像的对照依据为 iCar.bin（7c914aa1）的混控 0x0800BD88、PWM 0x08008B40 和编码器累加 0x080084D0，以及 route_car.bin（e602b22e）的 PWM 0x08009860 与轮位映射 0x08009DE0。左转目标按 M1..M4 分为 −/−/+/+，左移分为 −/+/+/−。同侧前后按常用麦轮布局设定，单轮自检用于核对装配。
- 自动标定先 RESET、SET、GET，再逐轮 WHEEL 100 mm/s、800 ms。轮测间隔 200 ms，反馈反向、零计数、超出最高均速或轮位不符时停止。四轮通过后 CHECK、SAVE、写入本地 JSON。SAVE BUSY 每隔 200 ms 重试一次，最多 10 次。
- 模拟与测试共享 02/03 的 schema 常量、CAL1 载荷字段、Flash 记录布局、响应字段顺序与固定向量；窗口测试覆盖启动自动加载、无有效页、`SAVE`/`LOAD`/`DEFAULTS`/`DIAG`、待机停车约束、写失败保留旧页、首次向导轮/距离/角、可选 JSON 导入与未校准阻止执行。

### 8. 模拟下位机与主机测试

- `mock_mcu.py` 提供内存字节流传输层：`write(bytes)` 入队待读字节、`read()` 按可配置分片大小返回、可注入坏 CRC、超长帧、丢响应、断开与重连；内置虚拟时钟 `advance(ms)` 推进 MCU 倒计时与任务执行，实现 v1 帧解析、CRC、会话/OPEN/STATUS、请求去重、BEGIN/POINT/COMMIT、EXECUTE 受理与 ACK 后 2000 ms 倒计时、任务状态到 completed、`RESULT` 的 `SUMMARY`/`SAMPLES`/`TRACE` 分页与 `RESULT_CHANGED`、`CALIBRATE` 全部动作（含 `STRAIGHT_DISTANCE`/`TURN_ANGLE`、`SAVE/LOAD/DEFAULTS/DIAG`）与 `GET TEST`；模拟双页 Flash 持久化（schema/len/generation/CRC/commit、两页有效标志、写失败保留旧页、启动自动加载、`DEFAULTS` 不写 Flash），支持模拟 MCU 复位后保留保存页并清空路线/结果/会话；策略字段按小写 JSON 与大写协议编码校验。模拟器与 01–05 的固定向量、字段表和 CRC 测试向量保持一致。
- 主机测试使用标准库 `unittest`，目录 `tests/editor/`：`test_route_model.py`（坐标转换、范围/段长/CRC、小写策略与协议大写编码）、`test_file_store.py`（合法保存、非法拒绝、临时文件/替换失败回退、JSON 往返、EXECUTE 前状态持久化失败阻断）、`test_protocol_retry.py`（分包/粘包/坏 CRC/超长/ACK 丢失重试与 STATUS 兜底、`Serial(port=None)` 打开顺序）、`test_app_flow.py`（点击加点、采样点、保存与保存并执行分离、保存失败阻断上传）、`test_reconnect_result.py`（2000 ms 倒计时显示、默认 USB 连接与可选拔线重连、空 token 复位、`SUMMARY`/`SAMPLES`/`TRACE` 分页与 `RESULT_CHANGED`、轨迹叠图数据）、`test_calibration_editor.py`（向导轮/距离/角、启动自动加载、`SAVE/LOAD/DEFAULTS/DIAG`、写失败旧页、读回不一致、已验收文件 `CHECK`、可选 JSON 导入）、`test_raw_wheel_buttons.py`（主轮测区仅四个独立 WHEEL 按钮固定 100/800、完成状态/四路计数展示、RAW 仅在收起高级台架区并保持独立 200/500 语义、折叠与 JSON 入口保留）、`test_auto_calibration_flow.py`（自动基础参数写入/GET 回读、四轮 WHEEL 轮询与协议范围/500 ms 故障阈值校验、无编码器响应/故障停止、CHECK/SAVE/JSON 失败不得报告成功、成功时四轮计数+CHECK+SAVE+默认目录 JSON、UI 简短帮助、FR 大灯提示与诊断汇总）与 `test_mock_e2e.py`（完整模拟串口端到端、持久化与故障注入）；另设历史 USB 回归测试覆盖 DTR/RTS 电平组合、端口打开/关闭、USB 插拔、复位后 `calibrated=1` 自动加载与默认连接/可选脱线分支。Tk 界面测试在可用显示环境下创建隐藏窗口并调用事件回调，测试结束销毁窗口；模型/协议/模拟测试可在无界面方式运行。
- 测试命令：`python -m unittest discover -s tests/editor -p "test_*.py" -v`；结果写入 `evidence/host/editor/`（命令、退出码、用例数、日志）。`route_editor.py --mock` 可直接用模拟下位机手工操作窗口，用于无硬件演示与界面检查，包含首次向导、保存/复位自动加载、诊断、默认 USB 连接与可选脱线流程。

## Risks / Trade-offs

- [Tk 主线程阻塞导致界面卡死] → 串口读写、重试与结果分页全部在后台工作线程，UI 通过队列和 `after` 刷新；按钮在操作期间禁用并显示阶段状态。
- [ACK 丢失后窗口与 MCU 状态分叉] → 发送 EXECUTE 前持久化请求水位与 run_id/route_id，持久化失败时停止发送；同帧同请求号重试，ACK 后补写响应，随后查询 STATUS 核对 route_id/run_id；确认未受理后才允许新 run_id，确认已受理则按 MCU 状态显示。
- [默认 USB 连接、可选脱线、空 token 复位或非零异 token 占用导致误判] → 窗口不本地倒计时；默认连接持续更新状态与分页结果；断线/脱线重连先零 session STATUS，空 token 清空运行关联与路线并重新绑定，标定通过自动加载 `calibrated` 与 `DIAG` 确认，非零异 token 显示 `SESSION_BUSY` 并保留本地状态，同会话读取结果。
- [Windows 原子替换或文件占用失败] → 同目录临时文件 + fsync + `os.replace`，异常清理临时文件并保留旧文件；界面显示可读错误并保留内存路线；EXECUTE 前状态写入失败时停止发送。
- [DTR/RTS 自动翻转导致打开串口复位] → 先创建 `Serial(port=None)` 并将 DTR/RTS 置低，再绑定端口打开；按 01 实板测量结果记录驱动实际行为，提供端口占用释放说明；复位后空 token 识别并核对 Flash 自动加载标定。
- [模拟器与真实固件协议字段偏差] → 使用 01–05 的共享测试向量与字段表（大写 RESULT kind、小写策略映射、CAL1 与 Flash 扩展字段）；主机测试校验 Python 与 C 侧向量一致；实板联合核对 ACK、倒计时、结果分页、采样与 `SAVE/LOAD/DEFAULTS/DIAG`。
- [分页期间结果变化或页面过长] → 每页 1–8 条、跨页校验版本，收到 `RESULT_CHANGED` 从首页重读并限制重试次数；结果刷新在后台线程执行。
- [首次向导或持久化面板与固件字段范围不一致] → 02/06 共用 schema 常量、CAL1 布局（126 字节）与示例，校验失败在发送前阻止；向导仅在待机停车且运动停稳时可 `SAVE`，写失败显示 `FLASH_IO` 并确认旧 generation 仍有效；启动自动加载与 `DIAG` 显示实际保存页状态。
- [首次向导漏项导致执行被拒绝] → 未校准或保存缺失时窗口显示缺失字段与下一步骤，`CHECK` 未返回 `calibrated=1` 时禁用 `SAVE` 与执行按钮；`LOAD` 可从旧有效页恢复。
- 自检页以四行结果表显示轮位、计数、耗时、估计均速与状态。详细事件存入会话日志，RAW 测试位于高级台架区。

## Migration Plan

- 先建立 `tools/route_editor/` 模型、JSON 原子保存、协议编解码与单元测试，使用 `tests/protocol/fixtures/` 固定向量校验 CRC 与字段；再接模拟下位机完成首次向导、启动自动加载/诊断、`SAVE/LOAD/DEFAULTS/DIAG`、上传、执行、ACK 丢失、默认 USB 与可选脱线倒计时、重连结果、采样、轨迹叠图与历史 USB 回归，输出 `evidence/host/editor/`。
- 并行接入 02 的 `calibration.py` 与首次向导/诊断面板，完成校验、持久化写失败保留旧页、读回不一致、已验收文件 `CHECK`、闭环动作与复位自动加载测试；窗口在无硬件模式即可完成完整手工流程。
- 全部软件主机测试、ARM 构建与 DSH 复查完成后，在 07 集中烧录最终综合固件一次；Windows 实板联调按 01 的 DTR/RTS 与端口参数执行 `Serial(port=None)` 先置低再绑定打开 COM 口，默认保持 USB 连接依次完成首次向导与 `SAVE`、复位自动加载确认、绘制保存、保存并执行（EXECUTE 前状态持久化）、结果/采样/轨迹回读；可选脱线验收中在倒计时内拔线并用电池完成、重连读取同 run_id；记录保存到 `evidence/hardware/editor/` 与 `evidence/hardware/`。
- 回退策略：窗口版本随项目目录保留，协议字段变化同步更新 `tests/editor/`、模拟器与 `docs/contracts.md`；固件回退使用上一版 `dist/firmware/route_car.*` 与匹配标定 JSON，Flash 双页旧记录仍可 `LOAD`，课程源码和历史固件保持原样。
