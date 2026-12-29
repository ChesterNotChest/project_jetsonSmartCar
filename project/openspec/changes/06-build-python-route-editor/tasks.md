# Tasks

## 1. 路线模型、JSON 校验与原子保存软件

- [x] 1.1 建立 `tools/route_editor/route_model.py` 实现 `Waypoint`/`Route` 数据模型、米/毫米与毫度单位转换、字段范围/点数/起点/相邻段长校验、小写 `continue`/`stop` 策略解析与上传大写 `CONTINUE`/`STOP` 及 `route_crc` 0/1 字节编码、`route_crc` 规范字节计算与 JSON 字典互转；用 `tests/editor/test_route_model.py` 对照 `docs/contracts.md` 与固定向量覆盖合法路线、边界值、非法类型/版本/朝向/段长、策略双向编码与 `route_crc` 一致计算验证。
- [x] 1.2 实现 `tools/route_editor/file_store.py` 的 UTF-8 JSON 读取与原子保存（同目录临时文件、flush/fsync、`os.replace`、失败清理临时文件并保留旧文件），以及 `tools/route_editor/run_state.py` 的 `%LOCALAPPDATA%\RouteEditor\last_run.json`（环境变量可覆盖）原子状态读写（含 `request_counter`、`route_id`、`run_id`、`last_request`、`last_response`），提供发送 EXECUTE 前强制持久化接口与失败返回值；用 `tests/editor/test_file_store.py` 通过故障注入验证合法保存、非法拒绝、替换失败回退、无临时残留、往返读写、EXECUTE 前状态写入失败阻断发送与运行状态字段持久化。
- [x] 1.3 在 `examples/routes/` 提供直线、L 形、方形与含起点采样/停留/`stop` 策略的版本化路线 JSON，并编写 `tests/editor/test_route_examples.py` 用模型与固定校验规则验证全部示例文件 `format_version=1`、小写策略、整数单位、2–32 点、相邻 ≥50 mm、范围与 CRC 计算通过。

## 2. 串口协议客户端与线程软件

- [x] 2.1 实现 `tools/route_editor/protocol.py` 的 v1 ASCII 行帧编解码、CRC-16/CCITT-FALSE、字段解析/范围校验、CRLF 兼容、256 字节上限与错误响应解析，并支持 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 响应字段（`SAVE|generation|calibrated`、`LOAD|generation|calibrated`、`DEFAULTS|0`、`DIAG` 完整字段）与 `crc32` 8 位大写十六进制解析；用 `tests/editor/test_protocol.py` 与 `tests/protocol/fixtures/` 共用向量验证分包、粘包、坏 CRC、超长、负数、整数溢出、CRC 计算、新动作字段顺序与既有响应字段一致。
- [x] 2.2 实现 `tools/route_editor/serial_client.py` 的 pyserial 两阶段打开（先 `Serial(port=None, ...)` 设置 `dtr=False`、`rts=False`、无流控，再绑定端口 `open()`）、可注入 mock transport 抽象、后台 I/O/工作线程、请求号单调分配、同帧重试至多 3 次（默认 1 秒超时）、之后 STATUS 兜底与端口关闭释放；用 `tests/editor/test_protocol_retry.py` 模拟分片/粘包、ACK 丢失、重试帧一致性、超时后 STATUS 查询、错误码、打开顺序无 DTR/RTS 跳变与端口释放参数进行验证。
- [x] 2.3 在 `serial_client.py`/会话层实现零 session STATUS、空 token 识别 MCU 复位并清空运行关联与路线提示、随机非零 64-bit token 生成与 OPEN 绑定、OPEN 后查询 `CALIBRATE GET STATUS`/`DIAG` 确认自动加载状态、非零异 token 显示 `SESSION_BUSY` 其他客户端占用、同 token 重连恢复请求水位，以及串口断开/设备移除事件检测；用 `tests/editor/test_session.py` 模拟新上电、同 token 重连、空 token 复位且 `calibrated=1`、无有效保存未校准、非零异 token 占用、OPEN 与断线场景验证会话状态与界面事件。
- [x] 2.4 编写历史 USB 行为主机回归测试 `tests/editor/test_usb_regression.py`：覆盖 `Serial(port=None)` 打开顺序、DTR/RTS 电平组合、端口打开/关闭、USB 插拔、可选脱线断开与同/异/空 token 重连、MCU 复位后路线清空与 Flash 自动加载标定保留；验证默认 USB 保持连接完成全流程、可选脱线分支可重连同 run_id 读取结果，日志保存到 `evidence/host/editor/`。

## 3. Tkinter 米制网格与采样点界面软件

- [x] 3.1 实现 `tools/route_editor/app.py` 与入口 `route_editor.py` 的米制网格画布（100 mm/1 m 网格、+X/+Y、起点 `(0,0)`、初始朝向 `90000 mdeg`、比例与坐标变换）、点击添加点、越界/短段拒绝、点编号与折线绘制；用隐藏 Tk 窗口测试触发画布点击事件，验证坐标取整、点数上限/下限、拒绝原因显示与画布/列表数据一致。
- [x] 3.2 实现路点列表的采样勾选、0-based 索引、`dwell_ms` 0–10000 输入、速度/转向速率/名称控件与小写 `continue`/`stop` 策略选择（上传编码大写 `CONTINUE`/`STOP` 与 0/1）及删除末尾点操作，并保持画布采样标记、列表与模型同步；用 `tests/editor/test_app_flow.py` 验证起点采样、勾选/取消采样、非法参数回退、策略编码、参数变更摘要与模型字段。
- [x] 3.3 实现“保存路线”和“保存并执行”按钮及保存失败提示、缺少本地路径选择与操作期间按钮禁用/状态日志；用 `tests/editor/test_app_flow.py` 与 mock 串口验证“保存路线”不发送帧、“保存并执行”先本地保存再上传、保存失败阻断上传且保持旧文件与界面状态。
- [x] 3.4 编写 `tools/route_editor/README.md` 的安装/运行/mock 模式/状态文件/端口释放/测试命令章节；按文档在 Windows 或带 Tkinter 环境启动 `python tools/route_editor/route_editor.py --mock`，核对窗口可打开、点击添加点、采样勾选、保存按钮行为与文档一致。
- [x] 3.5 实现首次启动与标定状态面板：连接/OPEN 后查询 `CALIBRATE GET STATUS` 与 `DIAG`，显示自动加载的 `cal_ver`、`complete`、`calibrated`、`verified_mask`、`fault`、schema/len/generation/slot/crc32 与两页有效标志；无有效页或未校准时进入首次向导提示，已校准时允许直接绘制执行；用 `tests/editor/test_startup_diag.py` 验证有保存记录、无记录、记录损坏、非零异 token、复位后自动加载与窗口状态切换。
- [x] 3.6 实现首次标定向导界面：分步引导架空测轮（手转编码器提示、`RAW`/`WHEEL`、映射/符号/`pwm_start`/`pwm_deadzone` 输入）、`CHECK` 前参数设置、`STRAIGHT_DISTANCE`/`TURN_ANGLE` 距离与角测量（目标值、编码器估计、用户输入尺量距离/角标角度、迭代参数与记录表），以及“保存标定”按钮显式 `SAVE`、`LOAD`、确认后 `DEFAULTS`（不改写 Flash）与 `DIAG` 刷新；用 `tests/editor/test_first_run_wizard.py` 覆盖完整向导交互、未校准/非待机停车禁用保存、`SAVE` 返回 `generation/calibrated` 与 `DIAG` 刷新、`FLASH_IO` 保留旧页提示、`LOAD`/`DEFAULTS` 语义与向导中途取消保留原状态。

## 4. 保存并执行、倒计时、重连结果与轨迹叠图软件

- [x] 4.1 在控制器/客户端实现“保存并执行”完整编排：校验→原子保存→OPEN/STATUS/标定检查（启动自动加载 `calibrated=1` 时直接继续，未校准时引导向导或可选 JSON 导入）→BEGIN/POINT/COMMIT→EXECUTE 前原子持久化请求水位/run_id/route_id/最后请求→发送 EXECUTE→ACK 后补写响应，处理持久化失败停发、COMMIT 响应校验、ACK 丢失同帧重试与 STATUS 核对（route_id/run_id）、返回未受理/已受理分支；用 `tests/editor/test_execute_flow.py` 与模拟下位机验证正常顺序、保存失败、状态持久化失败停发、COMMIT ACK 丢失、EXECUTE ACK 丢失、未校准阻断与未受理重试。
- [x] 4.2 实现 MCU 倒计时显示与默认连接/可选脱线重连流程：显示 STATUS 的 state/countdown_ms、不本地倒计时、默认 USB 保持连接持续刷新状态与分页结果、可选脱线或断线时保留状态并在重连以零 session STATUS 区分空 token 复位、非零异 token `SESSION_BUSY` 与同 token 查询原任务；复位后提示重传路线并查询 `DIAG` 确认自动加载标定；用 `tests/editor/test_reconnect_result.py` 与虚拟时钟验证 2000 ms 边界、默认连接、可选拔线重连、空 token 复位不重复上传标定、异 token 占用提示、STOP 与不重复发送 EXECUTE。
- [x] 4.3 实现大写 `SUMMARY`/`SAMPLES`/`TRACE` 的 RESULT 分页读取（limit 1–8、next_offset/total、RESULT_CHANGED 从首页重查、NO_RESULT/BAD_RUN/STALE_RUN 提示）与合同字段摘要/采样表显示（`state`、`fault`、`reached_count`、`sample_count`、`trace_count`、`records_truncated`、`trace_interval_ms`、`rx_overflow`、`tx_dropped`、`max_control_interval_us`、`calibration_version`；`point_index`、`timestamp_ms`、`x_mm`、`y_mm`、`heading_mdeg`、`gas_adc`、`gas_permille`、`gas_quality`、`pm_adc`、`pm_course_milli`、`pm_quality`、公式/标定状态）；用 `tests/editor/test_result_pages.py` 验证多页读取、跨页变化重查、错误码与字段展示模型。
- [x] 4.4 实现结果视图与编辑画布的米制坐标叠图：计划路线实线/点号/朝向与编码器估计轨迹虚线/颜色/图例分别标注，采样点显示与悬停/点击字段查看，本地无路线时单独显示估计轨迹；用 `tests/editor/test_trace_overlay.py` 验证绘制图元数据、标签文字、颜色/线型区分与坐标变换一致。
- [x] 4.5 更新 `tools/route_editor/README.md` 的执行、倒计时、默认 USB 连接与可选脱线、断线重连、结果分页与轨迹叠图章节，记录界面标注、状态文件与恢复步骤；按文档在 mock 模式核对流程与 `evidence/host/editor/` 记录一致。

## 5. 标定集成、模拟下位机、主机测试与文档

- [x] 5.1 集成 `tools/route_editor/calibration.py` 到首次向导/标定与诊断面板：导入校验、动作序列、`GET` 逐节读回比对、`CHECK` 以完整有效参数判定 `calibrated`、`verified_mask` 作为台架诊断证据显示、`SAVE/LOAD/DEFAULTS/DIAG` 按钮与响应字段显示、待机停车与未校准前置约束、写失败旧页提示、启动自动加载状态显示、台架 `RAW/WHEEL/STRAIGHT/TURN` 与闭环 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 及 `STOP` 操作、`GET TEST` 轮询、可选 JSON 导入并 `CHECK` 恢复且不再要求每次上电重传及未校准阻止执行；用 `tests/editor/test_calibration_editor.py` 模拟串口验证向导轮/距离/角、`SAVE`/`LOAD`/`DEFAULTS`/`DIAG`、写失败保留旧页、读回不一致、已验收文件 `CHECK`、闭环动作、复位自动加载与非法 JSON 不发帧。
- [x] 5.2 实现 `tools/route_editor/mock_mcu.py` 的可推进时钟模拟下位机与内存串口传输：v1 帧/CRC、会话/OPEN/STATUS（空 token 复位、非零异 token `SESSION_BUSY`）、小写策略与大写 BEGIN/CRC 编码、请求去重、路线事务、EXECUTE 与 2000 ms 倒计时、任务终态、大写 `SUMMARY/SAMPLES/TRACE` 分页与 `RESULT_CHANGED`、`CALIBRATE` 全动作（含 `STRAIGHT_DISTANCE`/`TURN_ANGLE`、`SAVE/LOAD/DEFAULTS/DIAG`）、双页 Flash 模拟（schema/len/generation/CRC/commit、两页有效标志、写失败保留旧页、启动自动加载、DEFAULTS 不写 Flash、复位保留保存页）及 `GET TEST`、ACK 丢失/坏 CRC/断线/复位注入；用 `tests/editor/test_mock_e2e.py` 与 `tests/protocol/fixtures/` 验证字段/CRC 一致和完整模拟串口端到端。
- [x] 5.3 运行完整主机测试命令 `python -m unittest discover -s tests/editor -p "test_*.py" -v`，覆盖模型、原子保存、协议重试、会话、历史 USB 回归、界面流程、首次向导/启动/诊断、执行流程、重连结果、分页、叠图、标定持久化与 mock 端到端；保存命令、退出码、用例计数、日志与证据索引到 `evidence/host/editor/`。
- [x] 5.4 完善 `tools/route_editor/README.md` 的首次导向与启动诊断、绘制流程、保存与保存并执行差异、默认 USB 连接与可选脱线倒计时、重连读取、标定 `SAVE/LOAD/DEFAULTS/DIAG` 与可选 JSON 导入、mock 模式、状态文件与故障排查章节；按 README 在 `--mock` 模式完成一次“启动诊断→首次向导→SAVE→复位自动加载→绘制→保存→上传→倒计时→默认连接完成/可选拔线→重连→结果/轨迹→LOAD/DEFAULTS/DIAG”窗口控件流程并保存操作记录与原生窗口截图到 `evidence/host/editor/`。

## 6. Windows 实板联调

- [ ] 6.1 在集中烧录最终综合镜像后的 Windows 实板用实际 COM 口打开 `route_editor.py`，核对 `Serial(port=None)` 先置 DTR/RTS=False 再绑定端口、115200 8N1、无流控、端口占用提示与退出释放，并记录打开/关闭串口、插拔 USB 时 MCU 是否复位、空/异 token 会话状态及复位后 `DIAG` 自动加载结果；对照 01 的 `dtr_rts_findings.json` 验证驱动行为并执行历史 USB 回归，保存端口参数与日志到 `evidence/hardware/editor/`。
- [ ] 6.2 实板通过窗口首次向导完成测轮/距离/角、`CHECK` 与显式 `SAVE`，复位核对启动自动加载 `calibrated=1` 与 `DIAG` 字段；默认保持 USB 连接完成米制网格绘制、勾选采样点与 dwell、保存路线、保存并执行，核对窗口显示下位机受理 run_id/countdown、终态大写分页结果、采样与估计轨迹叠图显示；保存截图、串口日志与 Agent Log CLI session 索引到 `evidence/hardware/editor/`。
- [ ] 6.3 实板注入 EXECUTE ACK 丢失（或用串口中断/模拟工具复现）、重复执行、倒计时 STOP、运行 STOP、空 token 复位与非零异 token 占用、写失败保留旧页，核对窗口重试、STATUS/DIAG 查询、同一 run_id 结果读取、复位后仅重传路线并保留自动加载标定、`SESSION_BUSY` 与 `FLASH_IO` 提示；保存记录与错误提示截图到 `evidence/hardware/editor/`。
- [ ] 6.4 可选脱线验收：默认 USB 流程完成后，在窗口保存并执行并收到 EXECUTE ACK 后于 2 秒倒计时内拔掉 USB，车辆由电池完成路线后接回串口，核对同 run_id 分页结果、采样、轨迹叠图与复位/重连后的自动加载标定；核对采样表显示原始值、课程换算值、质量、公式与标定状态，保存标定文件引用、截图与日志到 `evidence/hardware/editor/`。
- [ ] 6.5 在实板窗口验证可选 JSON 导入恢复路径：导入标定 JSON、逐项 GET 读回、`CHECK` 后按需 `SAVE`，复位核对启动自动加载与 `verified_mask` 恢复；测试 `LOAD`、确认式 `DEFAULTS`（不写 Flash）与 `DIAG`，核对闭环 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 测试可按需执行，保存标定文件引用、Flash 诊断与日志到 `evidence/hardware/editor/`。

## 7. 自动基础标定与四轮自检 UI

- [x] 7.1 在 `tools/route_editor/app.py` 将主轮测区改为只显示 FL/FR/RL/RR 四个独立 WHEEL 按钮（固定 `speed=100 mm/s`、`duration=800 ms`，`WHEEL_INDEX` 正确映射 0..3）；RAW 独立按钮（固定 `pulse=200`、`duration=500 ms`，保持独立单测语义）仅放在默认收起的高级台架区；名称/帮助/OpenSpec 不再把 RAW 作为自动或主轮测入口，折叠高级台架字段并保留 JSON 入口；测试完成后页面常驻显示测试状态与四路 encoder 计数。
- [x] 7.2 自动下发 iCar 轮位与方向，回读核对，依次运行四轮 WHEEL，检查反馈与 CHECK、Flash SAVE、本地 JSON 写盘结果。
- [x] 7.3 自检页显示四行轮测结果与简短下一步指引，详细事件自动写入会话日志。
- [x] 7.4 覆盖方向、轮位互换、异常速度、无计数、取消、BUSY 重试和日志落盘测试。
- [x] 7.5 在可运行 Python/Tk 的环境执行 `tests/editor/test_auto_calibration_flow.py`、`test_raw_wheel_buttons.py`、完整 `tests/editor` 主机测试与 `openspec validate --all --strict`，并将结果归档到 `evidence/host/editor/`。
