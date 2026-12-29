# Route Editor（AT32F403A 路线小车 Windows 图形操作端）

Tkinter + pyserial 桌面程序，对应 `docs/contracts.md` 与 OpenSpec change 06。窗口完成米制折线绘制与原子保存、路线上传/提交/执行、STOP、倒计时与断线/复位识别、结果分页回读与计划/编码器估计轨迹叠图、标定 JSON 校验上传读回、首次标定向导、Flash 标定 SAVE/LOAD/DEFAULTS 与诊断日志。

## 1. 依赖与安装

- Windows Python 3（系统 Python 或 Miniconda `jetson` 环境），Tkinter 为标准库。
- 真实串口模式需要 pyserial：

```powershell
python -m pip install pyserial
```

模拟模式（`--mock`）不需要 pyserial，也不会打开任何真实 COM 口。

## 2. 启动命令

在 `project/` 目录下：

```powershell
# 真实串口图形界面（启动时不打开端口，点击“连接”后才打开所选 COM）
powershell -ExecutionPolicy Bypass -File .\start_ui.ps1
.\start_ui.ps1 -Port COM5

# 无硬件模拟模式（内置协议模拟器，自动连接并推进虚拟时钟）
powershell -ExecutionPolicy Bypass -File .\start_ui.ps1 -Mock
python tools\route_editor\route_editor.py --mock

# 仅扫描 COM 口后退出，不打开任何端口
powershell -ExecutionPolicy Bypass -File .\start_ui.ps1 -ListPorts
python tools\route_editor\route_editor.py --list-ports

# 预加载示例文件并覆盖状态目录
python tools\route_editor\route_editor.py --mock --route examples\routes\l_route.json --calibration examples\calibration\calibration.example.json --state-dir .\tmp_state
```

`start_ui.ps1` 依次查找 `-Python` 参数、`ROUTE_EDITOR_PYTHON` 环境变量、项目 `.venv`、Miniconda `jetson` 环境与系统 `python`/`py`，并检查 Tkinter 可导入。脚本只启动程序，不打开 COM 口、不读取凭据。

## 3. 串口与会话行为

- 参数固定 115200、8N1、无流控。`PyserialTransport` 先创建 `Serial(port=None, ...)`，将 `dtr=False`、`rts=False` 并在构造参数中设置 `dsrdtr=False`、`rtscts=False`、`xonxoff=False`，再绑定端口调用 `open()`，避免打开瞬间 DTR/RTS 翻转复位。
- 连接前释放 VS Code 串口监视器、烧录软件等对同一端口的占用；窗口退出或断开时在 `finally` 中关闭句柄释放端口。
- 连接握手先以全零 session 发送 `STATUS`：空 token 表示 MCU 复位/未绑定，清空本地运行关联、`last_result`/`last_execution`/最近测试缓存并生成随机 64-bit 非零 token；`OPEN` 使用严格大于该探测请求号的下一请求号（真实 C 固件把零 session `STATUS` 计入本次上电全局高水位，不能重置为 1），随后更新持久化水位。同 token 复用本地会话与请求水位并保留原任务/结果；非零异 token 显示 `SESSION_BUSY` 并保留本地状态，可继续观察 STATUS。`open()` 成功后握手阶段发生超时、`OPEN` 返回 `SESSION_BUSY` 或其他异常时统一关闭 client/transport、清除 `connected`/`bound` 与 `client` 引用，并保留本地 `run_state`/session token 与请求水位以便立即重新打开。
- 同一控制器在 MCU 复位后重连（新 token）会清空控制器 `last_result`/`last_execution` 以及界面结果摘要、采样表和画布上的旧轨迹；只有同 token 重连才保留并显示原结果。
- 请求号在整次上电周期单调递增且跨窗口重启保留水位；帧重试发送**完全相同**的 session/request/verb/fields/CRC 帧字节，默认 1 秒超时、同帧重试至多 3 次（总尝试 4 次）；仍超时则发送新的全零 session `STATUS` 兜底。
- 接收线程处理分片/粘包、CRLF、坏 CRC、超长帧（>256 字节丢弃至换行并恢复同步）与错误计数。

## 4. 窗口功能

### 4.1 路线编辑

- 画布以米显示 100 mm 次网格、1 m 主网格、+X 向右、+Y 向上、固定起点 `(0,0)` 与初始朝向 `90000 mdeg (+Y)`。
- 点击网格添加路点，坐标转换为整数毫米；拒绝越界、点数超过 32、与上一点距离小于 50 mm 的输入并在状态栏与日志给出错误码/原因，原路线保持不变。
- 路点列表逐点显示 0-based 索引、毫米/米坐标、采样勾选框、`dwell_ms`（0–10000）编辑与删除；固定起点可勾选采样，不可删除；支持删除末尾点，删除导致相邻段不足 50 mm 时拒绝。
- 名称非空、速度 50–200 mm/s、转向速率 5000–30000 mdeg/s、策略小写 `continue`/`stop`；非法输入回退到原值。上传 `BEGIN` 与 `route_crc` 中策略编码为大写 `CONTINUE`/`STOP` 与 0/1。
- `route_crc` 按合同对无填充 little-endian 字节序列计算 CRC-16/CCITT-FALSE；`COMMIT` 请求/响应字段使用十进制（与 C 固件 `protocol_parse_u32` 一致，例如 `61443`），界面日志同时显示 `0x` 四位十六进制便于核对。
- “保存路线”仅做本地校验与同目录临时文件 + `flush`/`fsync` + `os.replace` 原子保存，不发送任何串口帧。“保存并执行”依次完成本地原子保存、STATUS/校准检查、`BEGIN`/`POINT`×N/`COMMIT`（校验响应点数与 CRC）、发送 `EXECUTE` 前原子持久化请求水位/`route_id`/`run_id`/会话/最后请求、发送 `EXECUTE` 并补写响应；本地保存失败时不发送任何路线上传帧，持久化失败时停止发送 `EXECUTE`。
- `EXECUTE` ACK 丢失时按同帧重试，仍超时通过 STATUS 判断已受理（同 `route_id/run_id` 且进入倒计时/运行/终态）、未受理（仍为 `ready` 且 `run_id` 不同，可重新执行使用新 `run_id`）或无法确认。
- 倒计时全部来自 MCU 的 `STATUS`（`state`/`countdown_ms`），窗口不本地启动或重设计时。默认执行期间保持 USB 连接；倒计时/运行期间拔线是可选流程，车辆由电池继续执行，重连同 token 后读取同 `run_id` 结果，不重复发送 `EXECUTE`。
- 任务终态后再次执行前窗口提示确认车辆已重新摆到原点 `(0,0)` 并朝向 +Y。

### 4.2 结果与轨迹

- 按页读取大写 `SUMMARY`（1 条）/`SAMPLES`/`TRACE`，每页 `limit` 1–8，处理 `next_offset`/`total` 与 `END` 帧；`RESULT_CHANGED` 时从 SUMMARY 重新读取，最多 4 轮后报错；显示 `RESULT` 的 `BUSY`/`NO_RESULT`/`BAD_RUN`/`STALE_RUN`。
- 同一米制画布叠绘“计划路线”（实线蓝色、点号、采样菱形、起点朝向）与“编码器估计轨迹”（橙色虚线、时间顺序标记），图例与标题明确区分；无本地路线时仍单独绘制估计轨迹。
- 摘要显示全部合同字段；采样表显示 `point_index`、`timestamp_ms`、`x_mm`、`y_mm`、`heading_mdeg`、`gas_adc`、`gas_permille`、`gas_quality`、`pm_adc`、`pm_course_milli`、`pm_quality`，并标注公式 `MQ2_ADC_RATIO_V1`（`gas_permille/10` 显示 %）、`PM25_COURSE_V1`（`pm_course_milli/1000` 显示 µg/m³）与 `course_uncalibrated`；`TIMEOUT`/`INVALID` 与 `records_truncated` 用颜色/提示突出。点击结果画布可查看轨迹/采样字段。

### 4.3 标定、首次向导与 Flash

- 标定 JSON 校验按 02 schema：字段类型/范围、四轮映射 1..4 排列、符号 ±1、`pwm_max >= max(pwm_start)`、日期与 64 位 `firmware_sha256`；非法文件在发送任何串口帧前拒绝并显示字段路径。
- 上传序列：`RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`×4、`SET_TURN`、`SET_LIMITS`、`GET STATUS/MAP/SIGNS/WHEEL×4/TURN/LIMITS` 逐项读回比对、`CHECK`；读回不一致列出期望/实际并阻止 CHECK 与执行；`CHECK` 以完整有效参数判定 `calibrated=1`，`verified_mask` 作为台架诊断证据显示。
- 连接时先读取板上 `calibrated`：`calibrated=1` 时直接使用板上校准并读取状态/参数快照与 `CALIBRATE DIAG`，不执行 RESET/SET 或重复上传；`calibrated=0`（如旧固件未开机自动加载）时自动尝试 `CALIBRATE LOAD` 从 Flash 恢复（`fault=NONE` 时），Flash 无有效数据（`NO_SAVED`）则提示导入 JSON、加载或首次标定。
- 标定面板提供“读取板载标定状态”“读取Flash诊断(DIAG)”“从 Flash 加载”“保存到 Flash”“恢复默认 DEFAULTS”“清除故障并 CHECK”；上传 CHECK 成功后按复选框默认通过 `CALIBRATE SAVE` 写入 Flash（响应 `SAVE|generation|calibrated`，要求待机停在 `idle`/`ready`、`calibrated=1` 且无故障；失败错误码 `BUSY`/`FAULT`/`INCOMPLETE`/`RANGE`/`FLASH_IO` 明确显示）。`LOAD` 返回 `LOAD|generation|calibrated`，无有效记录为 `NO_SAVED`，读失败为 `FLASH_IO`。`DEFAULTS` 仅将 RAM 恢复内置默认值并返回 `DEFAULTS|0`，不写入也不擦除 Flash。
- 台架/闭环动作：`RAW`、`WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE` 与 `STOP`，受理后轮询 `GET TEST` 显示状态、四轮计数、距离/角度估计与故障；支持 `WHEEL_NO_COUNT`/`TEST_TIMEOUT` 故障后 `CLEAR_FAULT` 并重新 `CHECK`。
- 架空四轮，点击「自动基础标定与四轮自检」。默认 FL 左前 M1、FR 右前 M3、RL 左后 M2、RR 右后 M4。每轮目标 100 mm/s，持续 800 ms。核对表中轮位、正向计数与估计均速。若左右两侧的前后轮都对调，在「高级台架测试」勾选「同侧前后轮互换」后再次自动标定。
- 四轮通过后执行 CHECK、Flash SAVE、本地 JSON 保存。遇到 SAVE BUSY 时每 200 ms 重试，最多 10 次。连接日志自动存入 %LOCALAPPDATA%\RouteEditor\logs，每轮完成后可查 TEST_RESULT。
- 看到「自动基础标定完成，已保存」后，将车头朝 +Y，对准起点。先画一段 300 mm 直线，点击「保存并执行」。保持 USB 连接，任务结束后在「结果与轨迹」页读取 SUMMARY 和 TRACE。
- 首次标定向导字段覆盖四轮 `map`、`encoder_sign`、`motor_sign`、`counts_per_m`、`pwm_start`、`pwm_deadzone`、`speed_deadzone_mm_s`、转向几何与限幅；流程为应用参数（RESET+SET+GET 读回）→ 逐轮 WHEEL（RAW 仅在高级台架区）、直行 `STRAIGHT_DISTANCE`、转角 `TURN_ANGLE` 试验并显示 `verified_mask` → 按实测更新 `counts_per_m`/`turn_scale` 建议值（`counts_per_m=old*estimated/measured`，`turn_scale=old*estimated/measured`，欠转增大、过转减小）→ 直接点击完成向导。完成时若最终参数与板卡不一致，会在不发 RESET 的前提下用 `SET_VERSION/SET_MAP/SET_SIGNS/SET_WHEEL×4/SET_TURN/SET_LIMITS` 显式写回最终值，再逐节 `GET STATUS/MAP/SIGNS/WHEEL×4/TURN/LIMITS` 校验、`CHECK` 确认 `calibrated=1`、显式 `CALIBRATE SAVE` 写入 Flash，并在 RAM/Flash 均一致后原子保存本地验收 JSON；用户无需再手动点“应用向导参数”。参数无变化时跳过 `SET_*` 保留原 `verified_mask` 与台架测试记录；参数写回按固件合同清零 `verified_mask`，`CHECK` 按完整有效参数判定 `calibrated=1`，首次向导每次尺量/角标测量与修改前后值保留在向导测量记录和日志中，最近一次台架测试记录随 RAM/Flash 快照保留。

### USB 重连与故障恢复

- 首次选择 COM 口并连接。意外断开后，窗口等待原 COM 号与硬件标识再次出现，最多尝试连接三次。手动断开会结束自动重连。
- 任务出现故障时，将车停稳，点击路线页的「清故障并检查」。窗口发送 CLEAR_FAULT 和 CHECK，再读取 STATUS。确认车辆起点与朝向后，点击「保存并执行」。
- R3 新建路线默认直行 150 mm/s、转向 30000 mdeg/s。已有路线沿用文件中的速度。
- Windows 短暂占用状态文件时，窗口会重试原子替换。持续失败时保留原文件并中止发车。

### 4.4 诊断与日志

R3 固件位于 `dist/firmware-r3/route_car.bin`。读取任务结果后，会话日志旁生成 `*.run<编号>.json`，包含轨迹、采样、结果摘要和 `stall_wheels`。遇到 WHEEL_NO_COUNT 时先读取结果，再清除故障。`CALIBRATE GET STALL` 按低四位依次返回 FL、FR、RL、RR 的无计数标志。


- 诊断页分别显示连接/会话、控制与任务状态、轮计数（GET TEST）、输出限幅与各轮 `pwm_start`/`counts_per_m`、控制最大间隔、Flash 持久化 `CALIBRATE DIAG`（`schema/length/generation/slot/crc32/slot0_valid/slot1_valid` 与 RAM 标定状态）、串口收发/坏 CRC/溢出/重试/断线统计、采样质量与公式/标定状态、异步 `EVENT` 帧。
- 所有错误以明确错误码/字段路径/阶段写入日志区并同步到底部状态栏；日志可保存为文本文件（包含日志与诊断 JSON 快照），也可清空界面显示后再次保存完整历史。

## 5. 本地状态文件

- 默认 `%LOCALAPPDATA%\RouteEditor\last_run.json`，可用 `ROUTE_EDITOR_STATE_DIR` 环境变量或 `--state-dir` 覆盖。
- 字段：`state_version=1`、`session_token`、`request_counter`（下一请求号水位）、`route_id`、`run_id`、`last_request`、`last_response`、`route_path`、`calibration_path`、`updated_at`。使用临时文件 + fsync + `os.replace` 原子写入。
- 读取损坏时回到空状态并提示；`EXECUTE` 发送前强制写入上述水位/身份/最后请求帧，写入失败则停止发送；收到 ACK 后补写响应。

## 6. 模拟模式与主机测试

- `tools/route_editor/mock_mcu.py` 提供虚拟时钟、内存字节流、分片/粘包、坏 CRC、超长帧、ACK 丢弃、`RESULT_CHANGED`、断线、MCU 复位、`WHEEL_NO_COUNT`/`TEST_TIMEOUT` 注入、Flash 持久化与完整 `SUMMARY/SAMPLES/TRACE`/`CALIBRATE` 行为。
- 主机测试位于 `tests/editor/`，覆盖模型/CRC/JSON/原子保存/状态持久化失败、协议分片/坏 CRC/超长/重试/STATUS 兜底/两阶段打开、会话重连/复位/`SESSION_BUSY`、握手超时/`OPEN SESSION_BUSY`/异常后端口释放与立即重开、同控制器复位清结果与同 token 重连保留、保存与执行分离、ACK 丢失与持久化阻断、倒计时/STOP/拔线重连、结果分页与 `RESULT_CHANGED`、轨迹叠图、标定校验/上传读回/Flash/向导最终参数自动写回/读回失败阻断/转角建议物理方向与边界/台架故障、模拟端到端与隐藏 Tk 界面流程。

```powershell
cd E:\project_jetsonSmartCar\project
python -m unittest discover -s tests/editor -p "test_*.py" -v
# 可选：归档命令、退出码、用例数与日志
python tests\editor\run_host_tests.py --evidence-dir evidence\host\editor
```

真实 C 核心进程管道回归测试位于 `tests/editor/test_real_c_controller.py`，覆盖 `EditorController` 首次连接（含持久化高请求号）、同会话重连、MCU 重启自动加载 Flash 标定、路线执行/STOP/结果分页与 Flash SAVE/DIAG/DEFAULTS/LOAD。该测试在 WSL/POSIX 下需要先编译真实 C harness（可编译到项目外目录并用 `ROUTE_CAR_PIPE_HARNESS` 指定）：

```bash
cd /mnt/e/project_jetsonSmartCar/project/tests/integration
# 按 run_tests.sh 源文件列表 gcc 编译 build_pipe_mcu 到 /tmp/route_car_pipe/build_pipe_mcu
cd ../editor
ROUTE_CAR_PIPE_HARNESS=/tmp/route_car_pipe/build_pipe_mcu PYTHONDONTWRITEBYTECODE=1 \
  python3 -m unittest -v test_real_c_controller
```

Windows 原生套件会跳过该 POSIX 管道测试，其余 Tkinter/pyserial 主机测试照常运行。

软件测试结果（模拟器/主机测试、真实 C 核心管道互通）与实板测量记录分开保存；实板记录写入 `evidence/hardware/editor/`。

## 7. 实板使用顺序与故障排查

1. 释放串口监视器/烧录软件占用，运行 `start_ui.ps1`，选择 CH340 对应 COM 口点击“连接”；核对 115200 8N1 与打开端口时 MCU 是否复位。
2. 加载已有标定 JSON 并“上传 / GET 读回 / CHECK”，成功后勾选保存 Flash（显式 `CALIBRATE SAVE`）；后续复位/上电由固件自动加载最新有效页，连接直接读到 `calibrated=1` 并直接使用。首次标定使用向导完成四轮映射/符号/PWM/直行/转角试验，保存验收 JSON 后 CHECK 并显式 SAVE；诊断页可核对 `DIAG` 的 generation/slot/CRC 与双页有效标志。
3. 绘制路线、勾选采样与 `dwell_ms`，“保存并执行”；确认窗口显示的 `run_id`、`state=countdown`、`countdown_ms=2000` 来自 MCU。需要脱线运行时在倒计时期间拔线，任务完成后接回并读取结果；默认也可以保持 USB 连接直接等待完成。
4. 读取 `SUMMARY/SAMPLES/TRACE`，核对采样公式/质量与轨迹叠图；实际距离、角度与终点偏差用尺量/地面角标和外部拍摄记录，界面轨迹标注为“编码器估计轨迹”。
5. 常见错误：`OPEN_FAILED`/`NO_PYSERIAL` 检查端口占用与 pyserial；`SESSION_BUSY` 为其他客户端占用，等待释放或复位；`BAD_SESSION` 为 MCU 复位，重新连接会重新绑定并重传路线；`NOT_CALIBRATED` 先上传/LOAD 标定并 CHECK；`ROUTE_CRC`/`INCOMPLETE` 重新检查路线与提交；`BUSY` 等待任务/标定测试结束（`SAVE`/`LOAD` 要求 `idle`/`ready` 待机停车）；`NO_SAVED` 表示 Flash 无有效标定页；`FLASH_IO` 表示 Flash 擦写/校验失败且旧页保持有效；`RESULT_CHANGED` 窗口会自动重读；标定故障先 `CLEAR_FAULT` 再 `CHECK`；端口扫描不到设备时确认 CH340 驱动与设备管理器 COM 号。
