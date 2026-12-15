# 公共接口与运行约定 v1

本文为七个 change 的共同输入。字段和阈值为首版设计默认值，实测标定值记录在标定文件中。

## 1. 运行与坐标

- 控制平台：AT32F403A、OpenHarmony 4.1 / LiteOS-M，单个综合镜像 `route_car`。
- Windows Python 窗口承担路线编辑、保存、上传和结果显示；MCU 承担定时、闭环、里程计、路线执行、采样和停车。
- 世界坐标：+X 向网格右侧，+Y 向网格上方；车辆初始车头朝 +Y，原点 `(0,0)`；朝向角以 +X 为 0，逆时针为正，初始 `90000 mdeg`。
- 窗口以米显示，串口与 JSON 位置为整数毫米、角度为整数毫度。输入范围 x/y 为 `[-2000,2000] mm`；首轮实测路线安排在约 2 × 2 米场地内。
- 起点固定 `(0,0)`，包括起点共 2–32 个点；相邻点距离至少 50 mm。直线段默认 100 mm/s，允许 50–200 mm/s；转向默认 20000 mdeg/s，允许 5000–30000 mdeg/s。
- 首版依次停车、原地转向、前进，按轮速和编码器估计到点。终点停车。初始位姿由摆车与地面标记确定。
- 任务与结果驻 RAM：最大 32 点、128 条采样、256 个轨迹点。轨迹采用递增间隔抽取，压缩时保留起点和最新点；结果附抽取间隔。复位回到空路线待机。

## 2. 本地路线文件

UTF-8 JSON，整数单位。示例结构：

```json
{
  "format_version": 1,
  "name": "L-route",
  "start_heading_mdeg": 90000,
  "speed_mm_s": 100,
  "turn_rate_mdeg_s": 20000,
  "sample_failure_policy": "continue",
  "waypoints": [
    {"x_mm": 0, "y_mm": 0, "sample": false, "dwell_ms": 0},
    {"x_mm": 0, "y_mm": 800, "sample": true, "dwell_ms": 1000},
    {"x_mm": 800, "y_mm": 800, "sample": false, "dwell_ms": 0}
  ]
}
```

`dwell_ms` 为到点停稳后的额外停留时间，范围 0–10000；采样超时另计。采样点索引为 0-based；起点可采样。所有数值、布尔类型、版本、点数和相邻段长在窗口与 MCU 两端校验；未知版本、超限和零长度段返回明确错误。

“保存路线”写本地文件。“保存并执行”依次完成本地原子保存、上传、提交确认、EXECUTE 受理确认；保存失败时停在错误提示。GUI 保存本地 run_id 与最后请求，便于 ACK 丢失时查询同一次执行。

## 3. 串口帧

USART1 PA9 TX / PA10 RX，115200、8N1、无流控。开启接收，RX 中断收字节进入有界环形缓冲；工作线程解析。TX 有界排队，控制线程和编码器 ISR 保持可运行。

ASCII 行帧：`@1|<session>|<request>|<verb>|<fields>|<crc>\n`。`fields` 为零个或多个 `|` 分隔字段；无字段时直接接 CRC。CRC-16/CCITT-FALSE，poly `0x1021`、init `0xFFFF`、xorout 0、不反射，覆盖 `1|...` 到最后数据字段的 ASCII 字节，排除 `@`、CRC 前的 `|`、CRC 和换行。CRC 四位大写十六进制；接收兼容 CRLF。完整帧上限 256 字节。数字使用十进制，session 固定 16 位十六进制。文本错误码为固定 ASCII 标识符。

校验参考：字节串 `123456789` 的 CRC 为 `29B1`；完整状态请求为 `@1|1234567890ABCDEF|1|STATUS|2E43\n`。这些是协议测试向量。

`session` 是本次上电绑定的客户端随机 64-bit 非零 token。`STATUS` 可用全零 session 查询当前 token；`OPEN` 在上电未绑定时绑定 token；同 token OPEN 可重试，其他 token 返回 `SESSION_BUSY`。复位清空 token；重连先 STATUS，显示复位或原任务结果。该 token 用于区分会话与复位后的请求。

`request` 为 uint32 单调递增，当前上电期间保持唯一；重试发送原帧。MCU 保留最近 8 个有副作用请求的完整输入和响应；同 ID 同输入回原响应，同 ID 异输入返回 `REQUEST_CONFLICT`。超出缓存的旧请求返回 `STALE_REQUEST`。STATUS/RESULT 可用原请求重试并获取当前快照。

route_id/run_id 为非零 uint32，在会话内单调递增，分别保存高水位；更旧 ID 返回 STALE_ROUTE/STALE_RUN。同一当前 EXECUTE 返回原 run_id 与当前状态/剩余倒计时，终态继续保留此受理记录，成功 COMMIT 清空旧结果但保留 ID 高水位。窗口连续发同一请求重试至多 3 次，默认超时 1 秒；之后查询 STATUS。ID 用尽后复位并重新绑定。

| 请求 | 字段 | 结果与行为 |
| --- | --- | --- |
| OPEN | 无 | 绑定 session，响应当前状态 |
| STATUS | 无 | session、state、route_id、run_id、point_index、countdown_ms、fault、calibrated |
| BEGIN | route_id,count,speed_mm_s,turn_rate_mdeg_s,policy | 创建暂存路线；policy `CONTINUE` / `STOP` |
| POINT | route_id,index,x_mm,y_mm,sample,dwell_ms | 写暂存点；sample 为 0/1；相同点可重传 |
| COMMIT | route_id,route_crc | 全量校验、原子替换已提交路线，返回点数和 route_crc |
| EXECUTE | route_id,run_id | 校验已提交路线与标定，返回 run_id、2000 ms 与受理状态 |
| STOP | run_id | 当前运行/倒计时停车并转 cancelled；可重试 |
| RESULT | run_id,kind,offset,limit | 分页回读 summary/samples/trace；limit 1–8 |
| CALIBRATE | action,args | 架空受控单轮/直线/转向测试及 RAM 参数设置，详见 02 design |

所有响应保留 request；成功 verb=`OK`，字段首项为原 verb，失败 verb=`ERR`，字段首项为原 verb，其次为错误码。RESULT 每条记录单独一帧，末帧携带 next_offset 与 total。异步事件使用 request=0、verb=`EVENT`、字段首项为事件类型，执行期默认最多 5 Hz；命令 request 使用 1..UINT32_MAX。

| OK 响应的 fields（按顺序） | 说明 |
| --- | --- |
| `OPEN,state,route_id,run_id,calibrated` | 绑定后的状态；session 位于帧头 |
| `STATUS,state,route_id,run_id,point_index,countdown_ms,fault,calibrated` | 空 ID=0、空 point=-1、无 fault=NONE |
| `BEGIN,route_id,count` / `POINT,route_id,index` | 暂存确认 |
| `COMMIT,route_id,count,route_crc` | 完整提交确认 |
| `EXECUTE,route_id,run_id,state,countdown_ms` | 同次受理及当前状态 |
| `STOP,run_id,state` | 运动线程已应用停车后的确认；活动任务为 cancelled，既有终态保持原状态 |
| `RESULT,run_id,kind,ITEM,index,...record_fields` | 单条记录；kind 为 SUMMARY/SAMPLES/TRACE |
| `RESULT,run_id,kind,END,next_offset,total` | 页结束；offset=total 表示回读完成 |

SUMMARY 记录字段依次为 state、fault、reached_count、sample_count、trace_count、records_truncated、trace_interval_ms、rx_overflow、tx_dropped、max_control_interval_us、calibration_version。SAMPLES 为 point_index、timestamp_ms、x_mm、y_mm、heading_mdeg、gas_adc、gas_permille、gas_quality、pm_adc、pm_course_milli、pm_quality；转换失败值填 -1、质量注明原因。TRACE 为 timestamp_ms、x_mm、y_mm、heading_mdeg。SUMMARY 共 1 条。运行中 RESULT 返回 BUSY，终态分页期间新任务/新提交导致结果替换时返回 RESULT_CHANGED，工具重新 STATUS。每一页只接受同一 run_id，防止跨任务拼接。

ADC 有效值为 0–4095，转换失败在串口中为 -1；内部驱动哨兵按质量映射后输出。`gas_permille=(raw_adc×1000+2047)/4095` 取整数除法，窗口以 `gas_permille/10` 显示 ADC 满量程百分比。`pm_course_milli=170×raw_adc−100`，窗口除以 1000 显示课程 µg/m³ 换算值；负换算保留值并标 INVALID。两路结果均注明公式及未现场标定状态。

`route_crc` 对以下**无填充 little-endian**字节序列计算同一 CRC16：`u32 route_id,u16 count,u16 speed_mm_s,u32 turn_rate_mdeg_s,u8 policy`（0 continue/1 stop），随后按点序串联 `i32 x_mm,i32 y_mm,u8 sample,u16 dwell_ms`。`start_heading_mdeg` 固定 90000，其他值在文件加载时返回 `INVALID_HEADING`。

错误码至少覆盖 BAD_FRAME、BAD_CRC、OVERFLOW、RANGE、BAD_VERSION、SESSION_BUSY、BAD_SESSION、REQUEST_CONFLICT、STALE_REQUEST、STALE_ROUTE、STALE_RUN、BUSY、NO_ROUTE、INCOMPLETE、ROUTE_CRC、NOT_CALIBRATED、NO_RESULT、BAD_RUN、RESULT_CHANGED、INVALID_HEADING、BAD_ACTION、FAULT。帧溢出丢弃至下一换行后重新同步；错误输入保持已有有效路线与运动状态。STOP 走高优先级受理通道；发包拥塞时保留控制响应，遥测允许丢弃并计数。

任务 fault 集合：NONE、TX_TIMEOUT、WHEEL_NO_COUNT、CONTROL_OVERRUN、SEGMENT_TIMEOUT、SETTLE_TIMEOUT、ENDPOINT_MISS、SAMPLE_TIMEOUT、SAMPLE_INVALID、SAMPLE_CAPACITY。活动任务优先报告任务 fault；无活动任务时 STATUS 可报告标定故障。RESULT_CHANGED 等协议错误通过 ERR 帧返回。轮运动故障和控制过载始终停车；CONTINUE/STOP 策略适用于采样故障。多个故障同周期出现时优先保留轮/控制故障，其次运动超时与端点偏差，再次采样失败，摘要保留首次锁存故障。

## 4. 事务与启动状态

`idle → ready → countdown → running → completed / cancelled / fault`。暂存上传与主状态分开；活动任务 countdown/running 时拒绝 BEGIN/POINT/COMMIT 和标定修改/运动。标定运动期间拒绝路线上传和执行。完整 COMMIT 成功才替换当前路线、清空上次结果并进入 ready；新 BEGIN、中断和 CRC 错误保留旧路线。GET/STATUS 可随时查询，停车请求保持优先受理。

fault 状态保留故障原因和结果，故障解除后使用 CALIBRATE CLEAR_FAULT 并重新 CHECK 恢复执行许可；COMMIT 保留尚未解除的故障锁存。completed/cancelled 可使用新 run_id 再次执行，fault 的新运行额外校验故障已清除。

EXECUTE 针对指定已提交 route_id；MCU 在准备发送受理 ACK 时先原子记录 run_id 与倒计时状态。ACK 的最终字节成功发出后启动单调时钟 2000 ms，发包超时则进入 fault 并保持停车。倒计时截止后自主执行。重复 EXECUTE 返回相同 run_id 与当前状态/剩余倒计时，保持首次截止时间；同一路线新的 run_id 在任务结束后可显式再次执行，窗口要求确认车辆已重新摆到原点并朝 +Y。新运行受理时清空上次结果并重置估计位姿。

USB 拔出后保持既定倒计时与任务；重连读取当前状态及结果。启动以显式 EXECUTE 为依据。复位清空路线、结果、会话与标定 RAM，电机输出停车；再次连接需重新上传标定和任务。窗口开端口禁用 DTR/RTS 自动翻转并测试实际驱动行为；供电和复位线路测试见验收文档。

## 5. 控制与资源

- 运动线程初值周期 10 ms，按实际单调时间 dt 计算；接管编码器增量、四轮速度环、位姿和所有电机输出。任务状态机在该线程推进，采样工作线程通过消息返回结果。
- 串口接收/命令线程提交有界消息，运动线程在周期边界应用 START/STOP；线程/队列/锁在启动分配并持续复用。
- 编码器读清使用短临界区，串口输出、格式化和 ADC 等待放在临界区外。记录最大控制间隔、队列溢出与 UART 丢帧；首次目标最大间隔 ≤20 ms，超出连续 3 周期转 CONTROL_OVERRUN 并停车。
- 默认位置容差 20 mm、角度容差 3000 mdeg 为控制器内部阈值。实测误差由尺量/地面角标评价。段末以沿程距离与越过目标线联合判断减速/停车；超出横向容差时停车报告到点偏差，防止越过目标后持续前进。
- 单段以段起点和终点定义单位方向，计算沿程进度与横向误差；满足终点距离 ≤20 mm，或已到/越过目标线且横向误差 ≤20 mm 时到点停车；到/越过目标线且横向误差 >20 mm 时停车进入 ENDPOINT_MISS。转向采用角度误差递减目标与限加速度，进入阈值后先停稳再直行。停稳等待上限 2000 ms，超时为 SETTLE_TIMEOUT。
- 正向速度请求与 encoder_sign/motor_sign 分别标定；保存 wheel=FL/FR/RL/RR 到物理 M1..M4、counts_per_m、转向等效几何系数与 PWM 起动阈值。初次标定逐轮量测并保存验收记录。标定 JSON 由 PC 保存，每次上电上传；完整有效参数经过 CHECK 后 calibrated=1，verified_mask 反映本次上电的台架诊断结果。轮运动故障锁存后 calibrated=0，修复、CLEAR_FAULT 并重新 CHECK 后恢复。
- 标定初始速度/输出有界，单轮测试最长 2 秒、原始 PWM 从满量程 5% 起步，上限由台架结果配置。电机超时/编码器无响应立即停车。
- CALIBRATE 的动作、参数范围、分节 GET 响应与 JSON 以 [02 的完整定义](../openspec/changes/02-calibrate-wheel-motion/design.md) 第 6–7 节为准。测试动作立即返回 ACCEPTED，再通过 GET TEST 读取完成状态；台架短测试用于识别轮序、起动阈值和响应。地面基准通过 STRAIGHT_DISTANCE 与 TURN_ANGLE 诊断动作完成，按目标距离/角度和最大理论时长停止，记录外部尺量/角标；04 再用完整路线回归。
- 运动目标前进接口包含 speed_mm_s 与 target_heading_mdeg，运动线程做限幅航向修正与加减速，编码器行程保留亚毫米余数，防止每周期整数截断累计。
- 运行停车采用 Motor_Stop(0) 滑行语义，先减速到零后量测停稳；突发故障立即清零输出。制动距离与停止时间在台架及地面分别记录。
- 初值故障界限：有轮速请求连续 500 ms 无对应计数、单段耗时超过 `max(3000 ms, 理论段时长×3)`、控制过载、传感器 STOP 策略超时进入 fault。速度接近零的死区在标定中量测并应用。

## 6. 采样与结果

基础采样：MQ-2 PA4/ADC2_IN4；PM2.5 PA6/ADC2_IN6，PC8 LED 脉冲。共享 ADC 服务持锁选择通道、转换并在超时路径释放；PWM 和编码器继续运行。PM2.5 低脉冲 280 us 采样，再 23 us 恢复高电平，约 10 ms 周期，优先用定时器，限定短临界区并量测。

到点停车、速度连续 200 ms 低于标定停稳阈值、完成 dwell_ms 后开始采样；单点采样预算 1000 ms。MQ2/PM2.5 分别记录 raw_adc、课程换算值和 quality（OK/TIMEOUT/INVALID），初始策略失败记录后继续，policy=STOP 则停车 fault。换算结果保留公式、单位和标定状态。

记录含 run_id、point_index、timestamp_ms（相对 EXECUTE 倒计时开始）、estimated_x_mm/y_mm/heading_mdeg、两传感器原始值及质量。最多 128 条，满后停止追加并设置 `records_truncated`，依据 policy 继续或停车。轨迹与采样在接回串口后分页读取；摘要含终态、fault、到点数、各记录数、缓冲溢出、最大控制间隔、标定版本。

## 7. 实测目标

校准后 1 米直线纵向与横向误差分别 ≤100 mm，原地 90° 转角误差 ≤10°，每项连续五次记录。直线、L 形、方形路线均量测实际终点及朝向、累计漂移，保存标定参数、固件 hash、地面与负载条件。实际轨迹参照尺量与外部拍摄，编码器轨迹以估计值显示。
