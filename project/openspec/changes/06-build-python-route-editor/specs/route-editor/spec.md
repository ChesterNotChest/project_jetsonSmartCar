# Spec Delta

## Purpose

定义 Windows Python 路线编辑窗口的外部行为契约，覆盖米制网格点击绘制折线、采样点与停留参数、JSON 校验与原子保存、保存与保存并执行分离、串口协议客户端重试、ACK 丢失与 MCU 倒计时处理、断线重连结果与估计轨迹叠图、标定上传读回以及模拟下位机测试。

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

MCU 倒计时 SHALL 由下位机在 `EXECUTE` 受理 ACK 最终字节发出后计时 2000 ms；窗口 SHALL 显示 `STATUS` 返回的 `state` 与 `countdown_ms` 并按 MCU 状态更新，不自行启动或重启倒计时；拔线后窗口保留 `run_id` 与最后会话，重连先以全零 session 查询 `STATUS`：空 token 表示 MCU 复位，清空运行关联并要求重新上传标定与路线；非零异 token 表示其他客户端占用并显示 `SESSION_BUSY`；同 token 时显示原任务状态并读取结果。

#### Scenario: 倒计时显示来自 MCU

- **WHEN** 窗口收到 `EXECUTE` 受理响应并查询 `STATUS`
- **THEN** 界面显示 MCU 返回的 `countdown` 状态与剩余 `countdown_ms`，窗口不根据本地计时改变倒计时或启动任务

#### Scenario: 倒计时期间拔线与同会话重连

- **WHEN** 受理后 2 秒内 USB 拔出，并在任务完成后重新插入
- **THEN** 窗口保留原 `run_id`，重连 `STATUS` 得到相同 session token 后查询同 `run_id` 的终态与结果并显示进度，不重复发送 `EXECUTE`

#### Scenario: MCU 复位与异 token 区分

- **WHEN** 重连 `STATUS` 返回空 token 或返回非零且与保存 token 不同的 token
- **THEN** 空 token 时窗口提示 MCU 已复位、清空当前运行关联并重新生成 token、绑定会话、上传标定与路线；非零异 token 时窗口提示 `SESSION_BUSY` 与其他客户端占用，保留本地状态并按需提供 STATUS/RESULT 查询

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

### Requirement: 标定 JSON 导入、上传与读回

窗口 SHALL 提供标定 JSON 选择、校验与上传读回流程：按 02 定义的格式校验文件，生成 `RESET`、各 `SET_*`、`GET` 与 `CHECK` 的 `CALIBRATE` 动作序列，逐项发送并读回比对；每次 MCU 上电或复位后上传已验收文件，`CHECK` 按完整有效参数恢复 `calibrated=1`，`verified_mask` 作为台架诊断证据；初次标定要求四轮实测完成并保存验收 JSON，未校准时阻止“保存并执行”的 `EXECUTE` 步骤。

#### Scenario: 标定文件校验与上传

- **WHEN** 用户选择合法标定 JSON
- **THEN** 窗口校验字段、范围与映射排列，依次发送 `RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`×4、`SET_TURN`、`SET_LIMITS`、`GET` 读回与 `CHECK`，显示 `calibrated`、`complete`、`verified_mask`、`fault` 与缺失项

#### Scenario: 上传后读回不一致

- **WHEN** 任一 `GET` 读回值与 JSON 不一致或 `CHECK` 返回 `complete=0`
- **THEN** 窗口显示不一致字段或缺失节，标定状态显示未校准，阻止进入路线执行步骤

#### Scenario: 上电复位后上传已验收文件

- **WHEN** 重连 `STATUS` 返回空 token 或 `calibrated=0`，随后上传已验收标定 JSON 并 `GET` 读回
- **THEN** 窗口提示重新上传标定，`SET_*` 后 `verified_mask=0` 仅作诊断记录，`CHECK` 依据完整有效参数返回 `calibrated=1` 后允许 `EXECUTE`

#### Scenario: 标定台架测试与验证

- **WHEN** 用户在标定面板对选定轮位发送 `RAW` 200 脉冲测试、`STRAIGHT`/`TURN` 台架测试或 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 闭环标定动作并轮询 `GET TEST`
- **THEN** 窗口显示测试状态、编码器计数、距离或角度估计与故障，测试完成后刷新 `verified_mask` 与 `calibrated`；`verified_mask` 记录初次标定/重测证据，`CHECK` 以完整有效参数与读回一致性决定 `calibrated=1`

#### Scenario: 标定值解析错误

- **WHEN** 标定 JSON 字段越界、映射重复、符号非 `±1` 或缺少 `firmware_sha256`
- **THEN** 窗口拒绝文件并显示字段路径与范围，串口不发送 `CALIBRATE` 动作

### Requirement: 模拟下位机与主机测试

项目 SHALL 提供可推进时钟的模拟下位机与串口字节流注入接口，实现 v1 协议、路线事务、2000 ms 倒计时、任务执行、采样与结果分页，支持故障注入 ACK 丢失、分片/粘包、坏 CRC、断线、重连与 MCU 复位；主机测试 SHALL 覆盖路线模型、JSON 校验、原子保存失败、按钮流程、重试、倒计时、重连结果、轨迹叠图与 mock 端到端，命令与结果保存到 `evidence/host/editor/`。

#### Scenario: 模拟串口端到端

- **WHEN** 在无硬件环境运行模拟下位机端到端测试
- **THEN** 完成绘制路线、保存、上传、`COMMIT`、`EXECUTE` 受理、ACK 丢失重试、2000 ms 倒计时、断线期间执行、重连回读 `SUMMARY`/`SAMPLES`/`TRACE` 与轨迹叠图，全部断言通过

#### Scenario: 故障注入测试

- **WHEN** 注入坏 CRC、超长帧、ACK 丢弃 3 次、`RESULT_CHANGED`、串口断开与 MCU 复位
- **THEN** 客户端按规则重试、查询 `STATUS`、提示复位或重查结果，测试记录实际请求号与会话变化

#### Scenario: 无显示器界面测试

- **WHEN** 在 Tkinter 隐藏窗口或事件循环测试模式执行点击添加点、勾选采样、保存并执行、结果叠图与标定上传
- **THEN** 控件状态与模型数据与预期一致，测试退出码为 0，覆盖小写策略与大写协议编码、`Serial(port=None)` 打开顺序、空/异 token 区分与 EXECUTE 前状态持久化

#### Scenario: 主机测试证据归档

- **WHEN** 运行完整主机测试命令
- **THEN** 测试命令、退出码、用例计数与日志写入 `evidence/host/editor/`，并覆盖协议字段与 03/04/05 固定测试向量的一致性检查
