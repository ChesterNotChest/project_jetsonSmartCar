# Spec Delta

## Purpose

定义 Windows Python 路线编辑窗口的外部行为契约，覆盖首次标定向导（测轮/距离/角）、自动基础标定与四轮自检、启动自动加载与诊断、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 持久化控制、米制网格点击绘制折线、采样点与停留参数、JSON 校验与原子保存、保存与保存并执行分离、串口协议客户端重试、ACK 丢失与 MCU 倒计时处理、默认 USB 连接与可选脱线重连结果、估计轨迹叠图、标定 JSON 可选导入以及模拟下位机/历史 USB 回归测试。

## ADDED Requirements

### Requirement: 米制网格折线绘制

窗口 SHALL 在米制网格画布上显示世界坐标（+X 向右、+Y 向上）与固定起点 `(0,0)`，点击网格添加折线路径点并转换为整数毫米坐标；路线包含 2–32 个点，坐标位于 `[-2000,2000] mm`，相邻点距离至少 50 mm，加载与编辑时拒绝零长度段与越界点。

#### Scenario: 点击添加路径点

- **WHEN** 用户在米制网格上依次点击路线坐标
- **THEN** 画布按点序显示路径点编号与折线，点坐标转换为整数毫米并落在网格对应的像素位置，起点固定为 `(0,0)`，坐标轴与刻度以米显示

#### Scenario: 越界与短段拒绝

- **WHEN** 新点超出 `[-2000,2000] mm` 或与上一点距离小于 50 mm
- **THEN** 窗口拒绝添加并显示坐标范围或最小段长原因，已有路线保持不变

#### Scenario: 编辑路线参数

- **WHEN** 修改路线名称、速度 `50–200 mm/s`、转向速率 `5000–30000 mdeg/s`、失败策略 `continue`/`stop` 或路点 `sample` 与 `dwell_ms` `0–10000`
- **THEN** 网格与参数摘要更新，非法值被拒绝并保留原值，JSON 保存小写策略并在上传 BEGIN 与 route_crc 时编码为 `CONTINUE`/`STOP` 与 0/1

#### Scenario: 固定起点朝向显示

- **WHEN** 窗口显示空路线或已加载路线
- **THEN** 起点 `(0,0)` 显示采样勾选框，画布标出初始朝向 `90000 mdeg` 与 +X、+Y 轴方向

### Requirement: 采样点与停留参数编辑

窗口 SHALL 为每个路点（含起点）提供采样勾选与 0-based 索引标记，显示 `sample=true` 的采样点样式，并允许设置 `dwell_ms` `0–10000`；保存的路线 JSON 逐点保留 `x_mm`、`y_mm`、`sample` 与 `dwell_ms`，采样点数量与位置在画布与列表中保持一致。

#### Scenario: 勾选采样点

- **WHEN** 用户勾选第 0 点与第 2 点的采样框
- **THEN** 画布对应点显示采样标记，列表显示索引 0、2，路线模型的对应 waypoint `sample` 为 `true`

#### Scenario: 取消采样与停留设置

- **WHEN** 取消某点采样并设置 `dwell_ms=1000`
- **THEN** 保存结果中该点 `sample=false`、`dwell_ms=1000`，画布采样标记同步移除

#### Scenario: 采样参数范围校验

- **WHEN** 输入负数或超过 10000 的 `dwell_ms`
- **THEN** 窗口拒绝输入并保留原值，保存结果不包含非法 `dwell_ms`

### Requirement: 路线 JSON 校验与原子保存

路线文件 SHALL 为 UTF-8 JSON，`format_version=1`，字段与整数单位符合 `docs/contracts.md`，`sample_failure_policy` 使用小写 `continue`/`stop`；保存前 SHALL 校验类型、版本、坐标范围、点数、相邻段长、`start_heading_mdeg=90000`、速度、转向速率、策略、`sample` 布尔与 `dwell_ms` 范围；保存 SHALL 先写同目录临时文件、flush/fsync 后原子替换目标文件，失败时保留原文件并清理临时文件。

#### Scenario: 合法路线保存

- **WHEN** 用户点击“保存路线”且路线通过校验
- **THEN** 同目录临时文件写入完整 JSON 并原子替换目标文件，文件包含 `format_version=1`、整数毫米/毫度与全部 waypoint 字段

#### Scenario: 非法路线拒绝保存

- **WHEN** 路线起点非 `(0,0)`、格式版本未知、`start_heading_mdeg` 非 `90000`、点数越界、段长不足或字段类型非整数
- **THEN** 保存失败并显示对应错误码或字段原因，目标文件内容保持不变且不残留临时文件

#### Scenario: 写文件失败原子回退

- **WHEN** 目标目录不可写、磁盘错误或替换阶段失败
- **THEN** 目标旧文件保持原内容，临时文件被清理，窗口显示保存失败提示

#### Scenario: JSON 载入往返

- **WHEN** 载入经保存生成的路线 JSON
- **THEN** 窗口还原全部参数与点序（含小写 `continue`/`stop` 策略），再次保存得到等价字段内容，未知版本返回 `BAD_VERSION`、非 `90000` 朝向返回 `INVALID_HEADING`，上传时策略编码为 `CONTINUE`/`STOP` 与 `route_crc` 的 0/1 字节

### Requirement: 保存与保存并执行分离

“保存路线”按钮 SHALL 执行本地校验与原子保存；“保存并执行”按钮 SHALL 依次执行校验、本地原子保存、串口上传 `BEGIN`/`POINT`/`COMMIT`、提交确认、`EXECUTE` 受理确认；本地保存失败时停在错误提示并停止上传流程，发送 `EXECUTE` 前 SHALL 将 `run_id`、`route_id`、请求水位与最后请求原子写入本地运行状态，写入失败时停止发送，收到 ACK 后补写响应并显示 `run_id`、状态与 `countdown_ms`。

#### Scenario: 保存路线不访问串口

- **WHEN** 点击“保存路线”且本地保存成功
- **THEN** 文件已更新，串口保持空闲，客户端不发送 `OPEN`、`BEGIN`、`POINT`、`COMMIT` 或 `EXECUTE`

#### Scenario: 保存并执行完整顺序

- **WHEN** 点击“保存并执行”且路线合法
- **THEN** 依次完成本地原子保存、`BEGIN`、全部 `POINT`、`COMMIT` 校验、`EXECUTE` 受理，界面显示同一 `run_id` 与 MCU 返回的倒计时状态

#### Scenario: 保存失败阻断上传

- **WHEN** 点击“保存并执行”时本地保存失败
- **THEN** 窗口显示保存错误，保持当前路线与已有运行状态，串口不收到路线上传或执行请求

#### Scenario: EXECUTE 发送前持久化与 ACK 补齐

- **WHEN** 上传与提交成功准备发送 `EXECUTE`
- **THEN** 发送前本地原子状态已记录请求水位、`run_id`、会话 token、`route_id` 与最后请求帧；持久化失败时停止发送并显示错误，收到受理 ACK 后补写受理响应，窗口重启后可读取该记录用于重连查询与 ACK 丢失处理

### Requirement: 串口协议客户端与请求重试

窗口 SHALL 使用 Tkinter + pyserial 打开指定 COM 端口，参数 115200 8N1、无流控，以 `Serial(port=None)` 创建端口并先将 DTR/RTS 置为 False 再绑定端口打开，禁用 DTR/RTS 自动翻转；客户端的会话为随机 64-bit 非零 16 位十六进制 token，请求号为当前上电单调递增 uint32，帧为 v1 ASCII 行帧并计算 CRC-16/CCITT-FALSE；控制请求超时默认 1 秒，同帧重试至多 3 次，之后查询 STATUS。

#### Scenario: 串口参数与端口释放

- **WHEN** 打开串口并开始通信
- **THEN** 先创建未绑定端口的 `Serial` 实例并设置 DTR/RTS 为 False，再绑定端口打开；端口配置 115200 8N1、无流控，打开瞬间无 DTR/RTS 跳变，关闭窗口或断开时释放端口句柄供其他工具接管

#### Scenario: 分包粘包与 CRC 校验

- **WHEN** 串口收到分片到达或多个帧粘连的数据
- **THEN** 客户端按行帧重组并校验 CRC、会话与请求号，坏 CRC 或超长帧被丢弃并记录，合法响应交给对应请求

#### Scenario: ACK 丢失重试

- **WHEN** `EXECUTE` 或控制请求超过默认 1 秒未收到响应
- **THEN** 客户端重发同一帧至多 3 次，每次使用相同会话、请求号与内容，仍无响应时发送 `STATUS` 查询当前会话与运行状态

#### Scenario: 错误码显示与恢复

- **WHEN** MCU 返回 `ERR` 帧（如 `BUSY`、`NO_ROUTE`、`NOT_CALIBRATED`、`REQUEST_CONFLICT`）
- **THEN** 窗口显示错误码与对应操作阶段，保持当前路线与本地状态，后续合法请求仍可发送

### Requirement: MCU 倒计时与断线识别

MCU 倒计时 SHALL 由下位机在 `EXECUTE` 受理 ACK 最终字节发出后计时 2000 ms；窗口 SHALL 显示 `STATUS` 返回的 `state` 与 `countdown_ms` 并按 MCU 状态更新，不自行启动或重启倒计时；默认保持 USB 连接完成状态刷新与结果回读，脱线验收时拔线后窗口保留 `run_id` 与最后会话，重连先以全零 session 查询 `STATUS`：空 token 表示 MCU 复位，清空运行关联并提示重新上传路线，随后查询 `CALIBRATE GET STATUS` 与 `DIAG` 确认 Flash 自动加载的 `calibrated` 状态；非零异 token 表示其他客户端占用并显示 `SESSION_BUSY`；同 token 时显示原任务状态并读取结果。

#### Scenario: 倒计时显示来自 MCU

- **WHEN** 窗口收到 `EXECUTE` 受理响应并查询 `STATUS`
- **THEN** 界面显示 MCU 返回的 `countdown` 状态与剩余 `countdown_ms`，窗口不根据本地计时改变倒计时或启动任务

#### Scenario: 默认 USB 连接与可选脱线倒计时

- **WHEN** 受理后默认保持 USB 连接完成 2000 ms 倒计时与执行，或可选脱线验收中在 2 秒内拔出 USB 并在任务完成后重新插入
- **THEN** 默认连接下窗口持续显示状态并在终态读取结果；脱线时窗口保留原 `run_id`，重连 `STATUS` 得到相同 session token 后查询同 `run_id` 的终态与结果并显示进度，不重复发送 `EXECUTE`

#### Scenario: MCU 复位与异 token 区分

- **WHEN** 重连 `STATUS` 返回空 token 或返回非零且与保存 token 不同的 token
- **THEN** 空 token 时窗口提示 MCU 已复位、清空当前运行关联与路线并重新生成 token、绑定会话；随后查询 `CALIBRATE GET STATUS` 与 `DIAG`，若 Flash 有效标定自动加载使 `calibrated=1` 则直接允许上传路线执行，否则进入首次标定向导；非零异 token 时窗口提示 `SESSION_BUSY` 与其他客户端占用，保留本地状态并按需提供 STATUS/RESULT 查询

#### Scenario: 运行中 STOP

- **WHEN** 用户在倒计时或运行期间点击“停止”并确认当前 `run_id`
- **THEN** 窗口发送 `STOP` 并显示 MCU 返回的 `cancelled` 状态或结果

### Requirement: 重连结果、采样与估计轨迹

重连后窗口 SHALL 通过 `STATUS` 与 `RESULT` 分页读取当前 `run_id` 的记录，`kind` 使用大写 `SUMMARY`/`SAMPLES`/`TRACE`（每页 1–8 条，处理 `next_offset`、`total` 与 `RESULT_CHANGED` 重查）；在米制网格以不同样式叠绘计划路线与编码器估计轨迹并分别标注，界面 SHALL 按合同字段显示摘要、采样、质量、公式与标定状态。

#### Scenario: 同 run_id 结果回读

- **WHEN** 任务完成并重连读取结果
- **THEN** 窗口按页读取全部 `SUMMARY`、`SAMPLES` 与 `TRACE`，显示同一 `run_id` 的终态与摘要字段，重复读取不改变数据

#### Scenario: 估计轨迹与计划路线叠图

- **WHEN** 结果包含轨迹点
- **THEN** 画布分别绘制计划路线折线与编码器估计轨迹，使用可区分颜色/线型与图例标注“计划路线”“编码器估计轨迹”，保留米制网格与比例

#### Scenario: 分页期间结果变化

- **WHEN** 分页读取 `RESULT` 时 MCU 返回 `RESULT_CHANGED`
- **THEN** 窗口从主页重新读取当前 `run_id` 结果直至获得一致快照

#### Scenario: 采样记录展示与质量标记

- **WHEN** 结果包含采样记录
- **THEN** 界面表格显示 `point_index`、`timestamp_ms`、`x_mm`、`y_mm`、`heading_mdeg`、`gas_adc`、`gas_permille`、`gas_quality`、`pm_adc`、`pm_course_milli`、`pm_quality`、公式与标定状态，`TIMEOUT`/`INVALID` 与 `records_truncated` 明显标出

#### Scenario: 无结果或旧运行号

- **WHEN** 查询的 `run_id` 无结果或已过期
- **THEN** 窗口显示 MCU 返回的 `NO_RESULT`、`BAD_RUN` 或 `STALE_RUN` 提示，保留计划路线并允许重新查询 `STATUS`

### Requirement: 首次标定向导、启动自动加载、持久化与诊断

窗口 SHALL 在连接后展示启动自动加载的标定状态与 Flash 诊断，未校准或无有效保存时进入首次向导引导测轮、距离与角测量；通过既有 `CALIBRATE` verb 的 `SET_*`/测试动作/`CHECK` 后仅由显式 `SAVE` 写入 Flash，仅待机停车可保存，写失败保留旧页；提供 `LOAD`、确认式 `DEFAULTS`（仅 RAM、不写 Flash）与 `DIAG` 刷新；`calibrated=0` 时阻止“保存并执行”的 `EXECUTE`；标定 JSON 作为记录、备份与可选导入恢复路径，不再要求每次上电上传。

#### Scenario: 启动自动加载与诊断显示

- **WHEN** 窗口连接后完成 OPEN 并查询 `CALIBRATE GET STATUS` 与 `DIAG`
- **THEN** 界面显示 `cal_ver`、`complete`、`calibrated`、`verified_mask`、`fault`、Flash `schema/length/generation/slot/crc32` 与 `slot0_valid/slot1_valid`；存在有效保存记录时显示自动加载参数并使“保存并执行”可直接通过标定检查，无有效页时显示未校准并进入首次向导

#### Scenario: 首次向导测轮、距离与角

- **WHEN** 用户在首次向导中依次执行架空手转/逐轮 `RAW` 与 `WHEEL`、`STRAIGHT_DISTANCE` 与 `TURN_ANGLE`，输入尺量距离、角标角度与映射/PWM 字段
- **THEN** 窗口显示目标值、编码器计数、距离/角度估计、测量记录与待调整参数，通过 `CALIBRATE` 发送 `SET_*`/`GET` 核对，`CHECK` 返回 `calibrated=1` 后启用“保存标定”按钮

#### Scenario: 显式 SAVE 与失败保留旧页

- **WHEN** 任务处于待机停车、运动停稳且 `calibrated=1` 时用户点击“保存标定”发送 `CALIBRATE SAVE`，或保存返回 `FLASH_IO`
- **THEN** 成功时界面显示 `SAVE|generation|calibrated` 并刷新 `DIAG` 的 schema/len/generation/slot/CRC 与两页有效标志；失败时显示 `FLASH_IO`、保留 RAM 参数并显示旧 generation/slot 仍有效；非待机停车/运动未停稳或未校准/故障时按钮禁用或显示 `BUSY`/`INCOMPLETE`/`FAULT`，不发生 Flash 写入

#### Scenario: LOAD 与 DEFAULTS 操作

- **WHEN** 用户在标定面板点击 `LOAD` 或确认 `DEFAULTS`
- **THEN** `LOAD` 显示 `LOAD|generation|calibrated` 与从最新有效页恢复的参数和状态，无记录时显示 `NO_SAVED`，校验/读取失败显示 `FLASH_IO`；`DEFAULTS` 显示 `DEFAULTS|0` 并将 RAM 显示与固件参数恢复内置默认使 `calibrated=0`，Flash `generation` 与有效页保持不变，之后可通过 `LOAD` 恢复已保存配置

#### Scenario: 可选标定 JSON 导入恢复

- **WHEN** 用户选择合法标定 JSON 并执行导入，或在字段/版本/映射/符号/固件 hash/日期错误时加载
- **THEN** 合法文件依次发送 `RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`×4、`SET_TURN`、`SET_LIMITS`、`GET` 读回与 `CHECK`，显示 `verified_mask` 与校准状态并可按需显式 `SAVE`；错误文件显示字段路径且串口不发送 `CALIBRATE` 动作

#### Scenario: 未校准阻止执行

- **WHEN** `STATUS` 或 `GET STATUS` 的 `calibrated=0` 且用户点击“保存并执行”
- **THEN** 窗口显示 `NOT_CALIBRATED` 并停止在上传前，引导进入首次向导、`LOAD` 或可选 JSON 导入

### Requirement: 自动基础标定与四轮 WHEEL 自检

窗口 SHALL 按 FL、FR、RL、RR 顺序执行 WHEEL，默认物理通道为 M1、M3、M2、M4。每轮速度 100 mm/s，时长 800 ms。单轮 WHEEL 按钮使用相同参数，RAW 在默认收起的高级台架区以脉冲 200 和时长 500 ms 独立运行。

#### Scenario: 自动基础流程成功

- **WHEN** 用户点击自动基础标定
- **THEN** 窗口写入并回读映射、方向与参数，依次检查四轮完成、故障为空、对应编码器正向且估计均速在上限内。CHECK 返回 complete=1、calibrated=1、verified_mask=15，SAVE 返回 calibrated=1 和 generation，本地 JSON 写盘并校验非空后显示成功。

#### Scenario: 轮位异常或取消

- **WHEN** 回读动作或轮位不符、反馈反向、无计数、轮测故障或用户停止
- **THEN** 结束自动流程，跳过剩余轮测与保存。高级区支持同侧前后互换，重新标定时按物理通道同步变换电机和编码器符号。

#### Scenario: 保存时设备忙

- **WHEN** SAVE 返回 BUSY
- **THEN** 每隔 200 ms 用新请求号重试 SAVE，最多重试 10 次，其他错误立即结束。

### Requirement: 自动基础标定反馈与日志

窗口 SHALL 用四行表格显示轮位、计数、耗时、估计均速和状态，并按连接自动记录日志。

#### Scenario: 查看自检

- **WHEN** 轮测完成
- **THEN** 更新对应行并写入 TEST_RESULT，记录目标、耗时、四路反馈、均速与故障。自检成功后提示下一步画线执行。

### Requirement: 模拟下位机与主机测试

项目 SHALL 提供可推进时钟的模拟下位机与串口字节流注入接口，实现 v1 协议、路线事务、2000 ms 倒计时、任务执行、采样与结果分页、双页 Flash 持久化（schema/len/generation/CRC/commit、写失败保留旧页、启动自动加载、`SAVE/LOAD/DEFAULTS/DIAG`），支持故障注入 ACK 丢失、分片/粘包、坏 CRC、断线、重连与 MCU 复位；主机测试 SHALL 覆盖首次向导/启动/诊断、路线模型、JSON 校验、原子保存失败、按钮流程、重试、倒计时、默认 USB 连接与可选脱线重连、历史 USB 回归、结果、轨迹叠图与 mock 端到端，命令与结果保存到 `evidence/host/editor/`。

#### Scenario: 模拟串口端到端

- **WHEN** 在无硬件环境运行模拟下位机端到端测试
- **THEN** 完成启动诊断、首次向导、显式 `SAVE`、复位自动加载、绘制路线、保存、上传、`COMMIT`、`EXECUTE` 受理、ACK 丢失重试、2000 ms 倒计时、默认连接完成与可选脱线分支、重连回读 `SUMMARY`/`SAMPLES`/`TRACE`、`LOAD`/`DEFAULTS`/`DIAG` 与轨迹叠图，全部断言通过

#### Scenario: 故障注入测试

- **WHEN** 注入坏 CRC、超长帧、ACK 丢弃 3 次、`RESULT_CHANGED`、串口断开、Flash 写失败、MCU 复位与标定记录损坏
- **THEN** 客户端按规则重试、查询 `STATUS`/`DIAG`、提示 `FLASH_IO`/`NO_SAVED` 或重查结果；复位后保留 Flash 保存页并清空路线/结果，测试记录实际请求号、会话与 generation 变化

#### Scenario: 无显示器界面测试

- **WHEN** 在 Tkinter 隐藏窗口或事件循环测试模式执行首次向导、点击添加点、勾选采样、保存并执行、结果叠图与持久化面板操作
- **THEN** 控件状态与模型数据与预期一致，测试退出码为 0，覆盖小写策略与大写协议编码、`Serial(port=None)` 打开顺序、历史 USB 回归、空/异 token 区分、启动自动加载与 EXECUTE 前状态持久化

#### Scenario: 主机测试证据归档

- **WHEN** 运行完整主机测试命令
- **THEN** 测试命令、退出码、用例计数与日志写入 `evidence/host/editor/`，并覆盖协议字段与 01–05 固定测试向量（含 CAL1/Flash 持久化与 DIAG）的一致性检查
