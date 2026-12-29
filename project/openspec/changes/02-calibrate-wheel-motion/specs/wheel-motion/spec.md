# Spec Delta

## Purpose

定义四轮麦克纳姆底盘的运动控制与标定契约，覆盖电机 OEN 初始化修复、轮位映射与独立符号、10 ms 实际 dt 闭环与编码器里程计、麦轮前进与转向等效几何、原始 PWM 起动与无计数故障保护、`CALIBRATE` 标定动作、双页 Flash 持久化与启动自动加载。

## ADDED Requirements

### Requirement: 电机 OEN 修复与初始化安全

电机驱动 SHALL 按 iCar id0..id3 顺序将 M1..M4 映射为 TMR4 CH3/CH4（PD14/PD15）、TMR9 CH1/CH2（PE5/PE6）、TMR2 CH1/CH2（PA0/PA1）与 TMR1 CH1/CH2C（PE9/PE10），TMR2/4/9 用 CCTRL 通道使能/极性位校验且不调用 `tmr_output_enable`，TMR1 高级定时器启用主输出并校验 `BRK.OEN=1` 与 CCTRL，移除 PB10/PB11 占用与 `TMR2_MUX_10`，并校验 PR、DIV 与 TMREN；初始化失败时四轮输出保持停车且不创建驱动线程。

#### Scenario: OEN 阻断与 TMR1 主输出

- **WHEN** 检查 `route_car` 电机初始化源码与反汇编
- **THEN** TMR4 CH3–CH4、TMR9 CH1–CH2、TMR2 CH1–CH2 按 CCTRL 掩码 `0x3300`、`0x0033`、`0x0033` 校验且不含 OEN 调用或 `BRK.OEN` 读取；TMR1 CH1 主输出与 CH2C 互补输出按 CCTRL 掩码 `0x00C3`、`TMR1_MUX_11`、CRM TMR1 时钟与 `tmr_output_enable(TMR1, TRUE)`/`BRK.OEN=1` 校验；代码不含 PB10/PB11 与 `TMR2_MUX_10`

#### Scenario: 初始化失败停车

- **WHEN** 定时器寄存器校验失败或电机初始化返回失败
- **THEN** 四轮输出进入停车，驱动线程保持未创建，启动日志与 STATUS 报告电机初始化故障

### Requirement: 四轮映射与逐轮响应

系统 SHALL 使用 FL/FR/RL/RR 到物理 M1..M4 的映射表驱动四轮，并支持单轮原始 PWM 与闭环测试核对映射；固件 SHALL 在架空条件下确认四轮各自按映射响应且编码器产生对应计数，历史停轮根因修复后记录在标定文件中。

#### Scenario: 四轮逐一轮询

- **WHEN** 对 FL、FR、RL、RR 依次施加低占空比原始 PWM 或单轮速度测试
- **THEN** 对应物理 M 通道车轮转动（M1=PD14/15、M2=PE5/6、M3=PA0/1、M4=PE9/10），其余车轮保持停车，对应编码器产生非零计数

#### Scenario: 映射表可配置

- **WHEN** 标定上传新的 FL/FR/RL/RR 到 M1..M4 排列
- **THEN** 后续轮速目标与编码器增量按新映射生效，`GET MAP` 返回相同排列

#### Scenario: 历史停轮定位

- **WHEN** 架空测试发现任一车轮无转动或无计数
- **THEN** 记录轮位、PWM、编码器读数与接线或方向检查结果，修复后重新完成四轮逐轮响应记录

### Requirement: 编码器与电机符号独立标定

系统 SHALL 为每轮独立保存 `encoder_sign` 与 `motor_sign`，取值各为 `+1` 或 `-1`；编码器 SHALL 使用四路 EXINT 强向量和 32 位带符号增量，在短临界区内读清，方向修正通过对应符号字段完成，速度与里程计公式使用标定符号。

#### Scenario: 符号独立生效

- **WHEN** 将某轮 `motor_sign` 取反而保持 `encoder_sign` 不变
- **THEN** 该轮电机转动方向反转，编码器增量符号与速度估计方向由 `encoder_sign` 决定并保持可区分

#### Scenario: 编码器正转计数

- **WHEN** 车轮按前进方向手动旋转
- **THEN** 对应编码器输出符号为 `+1` 的计数增量，读清后计数值归零，其他轮计数不受影响

#### Scenario: 短临界区读清

- **WHEN** 运动线程周期读取四轮编码器增量
- **THEN** 读清在单一短临界区内完成四个 32 位拷贝与清零，格式化和运算位于临界区外

### Requirement: 10 ms 闭环按实际 dt 运行

运动线程 SHALL 以 10 ms 初值周期运行，先将 `osKernelGetTickCount` 差值按 `tick_hz` 换算为毫秒，再以实际 `dt` 推进速度环、里程计与任务周期；速度反馈 SHALL 按 `delta_counts * 1000000 / (counts_per_m * dt_ms)` 计算并保留余数或采用浮点累计，记录最大控制间隔，连续 3 个周期超过 20 ms SHALL 触发 `CONTROL_OVERRUN` 停车。

#### Scenario: 变周期积分准确

- **WHEN** 连续控制周期实际 `dt` 分别为 8 ms、15 ms 与 25 ms，且 tick 频率不是 1000 Hz 时
- **THEN** tick 差值先换算为毫秒，速度环反馈与里程计位移按各自实际 `dt` 计算，累加保留余数或浮点精度，结果与参考值一致

#### Scenario: 最大控制间隔记录

- **WHEN** 运动线程正常运行并处理多个任务周期
- **THEN** 每次 run 记录最大控制间隔，正常运行时该值不超过 20 ms 并可经任务摘要读取

#### Scenario: 连续过载停车

- **WHEN** 连续 3 个控制周期测量值均超过 20 ms
- **THEN** 四轮目标置零并输出停车，任务状态进入 `fault` 且 fault 为 `CONTROL_OVERRUN`

### Requirement: 四轮速度闭环与编码器里程计

系统 SHALL 将运动目标转换为四轮轮速闭环：前进目标携带目标朝向并按限幅航向误差修正左右两侧轮速，原地转向目标按左右两侧反向等幅驱动，速度输出受 `max_speed_mm_s`、`pwm_max`、`pwm_start` 与速度死区约束；编码器增量 SHALL 按 `counts_per_m` 与转向等效几何积分出估计位置与朝向。

#### Scenario: 前进与转向等效输出

- **WHEN** 接收前进速度目标与目标朝向，或接收原地转向速率目标
- **THEN** 前进时四轮按映射输出同向速度目标并按限幅后的航向误差修正左右轮速差，原地转向时左右两侧输出反向且幅值按转向等效几何换算，目标为零时四轮进入停车输出

#### Scenario: 里程计位姿积分

- **WHEN** 四轮编码器产生带符号增量并发生朝向变化
- **THEN** 估计 `x_mm`、`y_mm` 与 `heading_mdeg` 按实际 `dt` 和标定参数积分，朝向归一化到 `[0,360000) mdeg` 并在回绕处连续

#### Scenario: 标定参数约束输出

- **WHEN** 速度环请求超过 `max_speed_mm_s` 或换算 PWM 超过 `pwm_max`
- **THEN** 输出饱和在标定上限，低于速度死区的请求按死区策略归零，四轮输出不越过 `0..pwm_max`

### Requirement: 麦轮前进与转向等效几何标定

系统 SHALL 支持每轮 `counts_per_m`、前进比例、`turn_effective_track_mm` 与 `turn_scale_permille` 标定，将原地转向速率换算为左右轮反向线速度并补偿等效轨距与打滑；标定后 1 米直线纵向与横向误差各不超过 100 mm，原地 90° 转角误差不超过 10°，每项连续五次测量，最终验收基准使用 04 完整任务路线并由外部尺量/角标评价。

#### Scenario: 1 米直线标定

- **WHEN** 使用当前已加载的标定参数在实板执行 1 米直行并尺量，参数迭代使用 `STRAIGHT_DISTANCE` 闭环动作或窗口向导
- **THEN** 连续五次记录 `abs(纵向距离-1000) ≤ 100 mm` 且横向误差 `≤ 100 mm`，记录固件 hash、标定版本、Flash generation 与地面条件，最终验收由 04 任务路线复测

#### Scenario: 90° 转向标定

- **WHEN** 使用当前已加载的标定参数执行原地 90° 转向并用角标量测，参数迭代使用 `TURN_ANGLE` 闭环动作或窗口向导
- **THEN** 连续五次记录 `abs(实测角-90) ≤ 10°`，左右转向均记录方向、耗时与编码器估计角度，最终验收由 04 任务路线复测

#### Scenario: 标定结果保存

- **WHEN** 完成计数、转向几何与阈值测量
- **THEN** 标定 JSON 保存每轮 `counts_per_m`、`pwm_start`、`pwm_deadzone`、`speed_deadzone_mm_s`、转向等效参数、地面、负载、日期与固件 hash，超标数据保留并重新完成完整五次

### Requirement: 闭环距离与角度标定动作

系统 SHALL 提供 `STRAIGHT_DISTANCE`（`distance_mm 50..1000`、`speed_mm_s 50..max_speed_mm_s`）与 `TURN_ANGLE`（`angle_mdeg ±3000..±180000`、`turn_rate_mdeg_s` 幅值 `5000..30000`）闭环标定动作，按 `max(3000 ms, 理论时长×3)` 计算派生超时；动作立即返回 `ACCEPTED|timeout_ms`，结果通过 `GET TEST` 查询（`COMPLETED`/`FAULT`/`ABORTED`/`CONTROL_OVERRUN`/`TEST_TIMEOUT`），到点/到角后停车并报告估计距离或角度。台架 `RAW`/`WHEEL`/`STRAIGHT`/`TURN` 保持 50–2000 ms 短测试，`STRAIGHT_DISTANCE`/`TURN_ANGLE` 用于闭环参数迭代与本地诊断。

#### Scenario: 闭环直行距离标定

- **WHEN** 发送 `STRAIGHT_DISTANCE` 且 `distance_mm=1000`、`speed_mm_s=100`
- **THEN** 响应为 `STRAIGHT_DISTANCE|ACCEPTED|30000`，测试按目标朝向直行并在估计距离达到目标容差后停车，`GET TEST` 返回 `COMPLETED`、四轮计数与估计距离；达到派生超时、500 ms 无计数或连续过载时停车并返回对应故障

#### Scenario: 闭环转角标定

- **WHEN** 发送 `TURN_ANGLE` 且 `angle_mdeg=90000`、`turn_rate_mdeg_s=20000`
- **THEN** 响应为 `TURN_ANGLE|ACCEPTED|13500`，测试按最短方向转向并在角度误差达到容差后停车，`GET TEST` 返回 `COMPLETED`、编码器计数与估计角度；负角度按顺时针执行，超时或故障立即停车

### Requirement: 原始 PWM 起步、死区与 500 ms 无计数故障

台架原始 PWM 测试 SHALL 从满量程 5% 的 200 脉冲起步并逐级升至配置上限 `pwm_max`，单次测试时长最多 2000 ms；非零轮速或原始 PWM 请求持续 500 ms 且目标轮编码器计数为零时 SHALL 立即停止全部电机并报告 `WHEEL_NO_COUNT`，测得的 `pwm_start`、`pwm_deadzone` 与速度死区用于运行输出。

#### Scenario: 5% 原始 PWM 起步

- **WHEN** 对指定轮发送原始 PWM 200 脉冲且时长在 50–2000 ms 内
- **THEN** 请求返回 `RAW|ACCEPTED` 受理响应，运动线程从 5% 满量程 200 脉冲起步输出并受 `pwm_max` 限制，超过 `pwm_max` 或时长的请求返回 `RANGE`

#### Scenario: 死区与起动阈值标定

- **WHEN** 逐级提高原始 PWM 并记录车轮开始持续转动与停止的脉冲值
- **THEN** `pwm_start` 与 `pwm_deadzone` 写入对应轮标定，闭环输出采用单一 `pwm_start` 最小值映射并在速度接近零时应用速度死区，`pwm_deadzone` 用于记录死区测量与诊断，不重复叠加

#### Scenario: 500 ms 无计数停车

- **WHEN** 目标轮收到非零轮速或原始 PWM 请求且连续 500 ms 编码器增量为零
- **THEN** 固件立即将四轮目标置零并停车，`GET TEST` 返回状态 `FAULT` 与 fault=`WHEEL_NO_COUNT`，STATUS 报告 `WHEEL_NO_COUNT` 并将 `calibrated` 置为 0，同一受理请求重试返回原 `ACCEPTED` 响应

#### Scenario: 单次测试超时停车

- **WHEN** 标定运动达到 `duration_ms`、收到 `CALIBRATE STOP` 或超过 2000 ms 上限
- **THEN** 四轮立即停车，`GET TEST` 返回 `COMPLETED` 或 `ABORTED` 状态、当前编码器计数与距离或角度估计，任务路线不受影响

### Requirement: 标定动作、双页 Flash 持久化与启动自动加载

标定参数 SHALL 由 `CALIBRATE` 动作设置、查询和校验，并可通过同一 verb 的 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG` 进行持久化与诊断；只有显式 `SAVE` 写入 Flash，仅待机停车可写，写失败保留旧页；启动 SHALL 自动加载最新有效页，已保存配置开机可用；`SET_*` 动作 SHALL 校验字段类型、范围与映射唯一性并清除验证掩码与 `calibrated`；`calibrated` SHALL 在参数完整、范围有效且 `CHECK` 通过后为 1，`verified_mask` 记录四轮台架非零计数验证证据并随 `SAVE` 保存；初次标定要求向导完成四轮、距离与角测量并显式保存，后续上电自动加载即可使用，无需重复架空测试或每次上传 JSON。

#### Scenario: 各动作完整定义

- **WHEN** 依次发送 `RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`、`SET_TURN`、`SET_LIMITS`、`GET`（含 `STATUS/MAP/SIGNS/WHEEL/TURN/LIMITS/TEST` 分节）、`CHECK`、`RAW`、`WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE`、`STOP`、`CLEAR_FAULT`、`SAVE`、`LOAD`、`DEFAULTS`、`DIAG`
- **THEN** 每个动作按 design 字段表与 `docs/contracts.md` 扩展节返回成功响应或固定错误码，非法范围、重复映射或缺失参数返回 `RANGE`、`INCOMPLETE`、`BAD_ACTION` 或 `BAD_FRAME` 并保持原标定不变，运动测试请求返回 `ACCEPTED` 并通过 `GET TEST` 读取结果

#### Scenario: 四轮验证与 CHECK

- **WHEN** 初次标定参数完整后通过 `RAW` 或 `WHEEL` 逐轮完成非零计数响应，或通过 `STRAIGHT`/`TURN` 使四轮均产生计数并发送 `CHECK`
- **THEN** `verified_mask=0x0F`、`complete=1`、`calibrated=1`；任一 `SET_*` 再次修改参数后 `verified_mask` 清零且 `calibrated=0`，需要重新 `CHECK`

#### Scenario: 显式 SAVE 与待机停车约束

- **WHEN** 任务处于 `idle` 或 `ready`、四轮目标为 0 且输出停车、轮速处于停稳阈值内、无活动测试、参数完整有效且 `CHECK` 返回 `calibrated=1` 时发送 `CALIBRATE SAVE`
- **THEN** 记录写入非当前页并最后编程 commit，响应 `SAVE|generation|calibrated`（`calibrated=1`），`DIAG` 显示对应 slot 有效、generation、schema=1、length=126 与 8 位大写十六进制 CRC；内容未变化时返回原 generation 且不擦写

#### Scenario: 非待机或未校准拒绝保存

- **WHEN** 任务处于 `countdown`/`running`、存在活动标定测试、四轮未停车或运动未停稳、参数未完成、未通过 `CHECK` 或存在故障锁存时发送 `CALIBRATE SAVE`
- **THEN** 未停车/测试/运动未停稳返回 `BUSY`，未校准/参数不完整返回 `INCOMPLETE`，故障锁存返回 `FAULT`，不擦写任何 Flash 页且旧保存记录与 RAM 状态保持不变

#### Scenario: 写入失败保留旧页

- **WHEN** 新页擦除、编程或写入后回读校验失败
- **THEN** `SAVE` 返回 `FLASH_IO`，旧有效页保持可加载，`DIAG` 仍报告旧 generation/slot 与有效标志，RAM 标定参数不变，后续 `LOAD` 或复位自动加载仍恢复旧记录

#### Scenario: 启动自动加载已保存配置

- **WHEN** 成功 `SAVE` 后 MCU 复位或重新上电
- **THEN** 启动自动加载最新有效页，`STATUS` 立即报告 `calibrated=1`、`DIAG` 显示保存的 schema/len/generation/slot/CRC 与参数版本，`GET` 各节读回与保存值一致且参数错误重测后可执行；自动加载不写 Flash

#### Scenario: LOAD 与 DEFAULTS 语义

- **WHEN** 修改 RAM 参数后发送 `CALIBRATE LOAD`，或发送 `CALIBRATE DEFAULTS`
- **THEN** `LOAD` 从最新有效页恢复保存快照并返回 `LOAD|generation|calibrated`（无有效页返回 `NO_SAVED` 且 RAM 不变，校验/读取失败返回 `FLASH_IO`）；`DEFAULTS` 返回 `DEFAULTS|0`，RAM 回到内置未完成默认值且不写 Flash，Flash 保存记录保持可被 `LOAD` 恢复

#### Scenario: 既有 JSON 导入路径

- **WHEN** MCU 复位后以可选方式发送已验收标定 JSON 的 `RESET`、各 `SET_*`、`GET` 读回与 `CHECK`
- **THEN** `SET_*` 后 `verified_mask=0`，`CHECK` 依据完整有效参数返回 `complete=1`、`calibrated=1`，可再显式 `SAVE` 持久化并返回 `SAVE|generation|calibrated`；该路径作为备份/恢复使用，不是每次上电必需步骤

#### Scenario: 活动任务拒绝标定运动与持久化修改

- **WHEN** 任务处于 `countdown_pending_ack`、`countdown` 或 `running` 时收到 `RAW`、`WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE`、`SAVE`、`LOAD` 或 `DEFAULTS`
- **THEN** 返回 `BUSY` 并保持当前任务、标定与输出不变；`CALIBRATE GET/DIAG/STOP` 仍可受理

#### Scenario: 标定测试期间拒绝路线执行

- **WHEN** 标定测试处于 `RUNNING` 时收到 `BEGIN`、`POINT`、`COMMIT` 或 `EXECUTE`
- **THEN** 返回 `BUSY`，标定测试继续到 `duration_ms` 或收到 `CALIBRATE STOP`，四轮输出保持由运动线程独占控制

#### Scenario: 无保存记录的上电状态

- **WHEN** 首次烧录后或无有效 Flash 记录时 MCU 上电或复位
- **THEN** `calibrated=0`、参数为内置默认值、`verified_mask=0`、`DIAG` 显示无有效页（`length=0`、`generation=0`、`slot=-1`、`crc32=00000000`），窗口进入首次标定向导，未标定时 EXECUTE 返回 `NOT_CALIBRATED`

#### Scenario: 标定故障清除与旧页恢复

- **WHEN** 标定运动触发 `WHEEL_NO_COUNT` 后收到 `CALIBRATE CLEAR_FAULT` 或 `RESET`
- **THEN** `fault` 回到 `NONE`，`verified_mask` 与 `calibrated` 保持 0；参数仍完整时重新 `CHECK` 可恢复 `calibrated=1`，修改参数后需重新读回并 `CHECK`；Flash 中旧保存记录保持可经 `LOAD` 恢复

#### Scenario: 历史 USB 回归与默认连接

- **WHEN** 在集中烧录后的实板上保持 USB 连接完成首次向导与 `SAVE`，随后复位、重新打开串口并改变 DTR/RTS 电平
- **THEN** 默认 USB 连接下完整流程可用；复位后 Flash 自动加载使 `calibrated=1` 且无需重新上传标定，脱线电池运行作为可选验收单独记录，窗口按稳定会话识别复位并重新上传路线

### Requirement: 标定 JSON 文件与测量记录

标定 JSON SHALL 记录 `format_version`、`calibration_version`、四轮映射、独立符号、每轮 `counts_per_m`/`pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s`、转向等效参数、`max_speed_mm_s`/`pwm_max`、日期、地面、负载与固件 SHA-256；主机 SHALL 校验文件并生成完整 `CALIBRATE` 上传序列、读回比对与可选 `SAVE` 序列；CAL1 v1 持久化载荷与 Flash 记录 schema 按 `docs/contracts.md` 扩展节校验。

#### Scenario: 标定 JSON 校验

- **WHEN** 加载完整标定 JSON
- **THEN** 主机校验字段类型、范围、四轮映射为 1..4 排列、符号为 `±1`、`pwm_max >= max(pwm_start)`，并生成 `RESET`、各 `SET_*` 与 `CHECK` 动作序列

#### Scenario: 上传与读回核对

- **WHEN** 将标定 JSON 动作序列发送到 MCU 并逐项 `GET` 读回，按需显式 `SAVE` 并复位
- **THEN** 读回值与 JSON 一致，`CHECK` 返回 `calibrated=1`，`SAVE` 返回 `SAVE|generation|calibrated`，复位自动加载使 `STATUS` 直接报告 `calibrated=1` 且 `DIAG` 的 schema/len/generation/slot/CRC 与保存确认一致

#### Scenario: 标定记录可追溯

- **WHEN** 归档实板标定结果
- **THEN** 标定 JSON、`calibration_version`、固件 SHA-256、日期、地面、负载与读回日志归档到 `evidence/hardware/calibration/`，五次运动测量表与原始日志索引归档到 `evidence/hardware/motion/`，示例 JSON 存于 `examples/calibration/`
