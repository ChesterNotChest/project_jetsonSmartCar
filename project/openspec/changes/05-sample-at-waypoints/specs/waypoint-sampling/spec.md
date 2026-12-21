# Spec Delta

## Purpose

定义折线路点停稳后对 MQ-2 与 PM2.5 的采样行为，覆盖共享 ADC2 访问、课程换算与质量标记、单点 1000 ms 预算、记录容量与失败策略、结果分页数据源、默认 USB 连接与可选脱线回读，以及复位清空规则，为定点采样验收提供契约。

## ADDED Requirements

### Requirement: 停稳停留后触发采样
采样服务 SHALL 仅在 04 到达 `sample=true` 的路点、车辆停车且速度连续 200 ms 低于标定停稳阈值、并完成该点 `dwell_ms` 后开始单点采样；采样期间四轮保持停车目标为 0，任务点序不因采样改变。

#### Scenario: 停稳和停留完成后开始采样
- **WHEN** 车辆到达 `sample=true` 的路点，轮速低于停稳阈值持续 200 ms，`dwell_ms` 为 500 ms
- **THEN** 采样在停稳 200 ms 与停留 500 ms 均完成后启动，记录时间戳取采样启动时刻

#### Scenario: 非采样路点跳过采样
- **WHEN** 车辆到达 `sample=false` 的路点并完成停留
- **THEN** 采样服务保持空闲且该路点无采样记录，执行器直接推进下一段

#### Scenario: 采样期间保持停车
- **WHEN** 某路点采样进行中
- **THEN** 四轮目标速度为 0 且运动线程继续按 10 ms 周期运行

### Requirement: 共享 ADC2 互斥与超时释放
MQ-2 与 PM2.5 共用 ADC2；采样服务 SHALL 在每次转换期间通过互斥锁独占通道选择、软件触发、转换等待与结果读取，转换等待设置上限并在超时路径释放互斥锁；ADC 等待期间禁止长中断锁，格式化、记录构造与任务调度位于互斥锁之外；ADC 初始化校准循环同样设置超时。

#### Scenario: 两路访问串行化
- **WHEN** MQ-2 与 PM2.5 采样请求同时到达
- **THEN** 两次转换按顺序取得互斥锁，每次转换前设置各自 ADC2 通道，结果不混用到另一通道数据

#### Scenario: 转换超时释放锁
- **WHEN** 某次 ADC2 转换在超时上限内未置完成标志
- **THEN** 读取返回超时哨兵并释放互斥锁，随后一次 ADC2 请求能够取得锁并完成转换

#### Scenario: ADC 等待期间控制继续
- **WHEN** 共享 ADC2 转换处于互斥锁内等待或超时路径
- **THEN** 四轮 PWM 与编码器中断继续运行，运动线程按微秒记录 `max_control_interval_us`

#### Scenario: ADC 校准超时退出
- **WHEN** 上电 ADC2 校准初始化或校准启动在超时上限内未完成
- **THEN** 初始化报告 ADC 不可用并返回，后续采样将该路转换记为 `TIMEOUT`，采样线程继续运行

### Requirement: MQ-2 引脚与课程换算
MQ-2 采样 SHALL 使用 PA4/ADC2_IN4 的 12 位右对齐转换结果；记录 `gas_adc`（0–4095，转换失败输出 -1）、`gas_permille=(raw_adc×1000+2047)/4095` 整数除法结果、`gas_quality` 以及公式、ADC 比例单位与未现场标定状态。

#### Scenario: 正常气体采样
- **WHEN** PA4/ADC2_IN4 返回原始值 2048 且转换成功
- **THEN** 记录 `gas_adc=2048`、`gas_permille=500`（50.0%）、`gas_quality=OK`，并注明课程公式与未现场标定状态

#### Scenario: 气体转换超时
- **WHEN** MQ-2 的 ADC2 转换在超时上限内未完成
- **THEN** 记录 `gas_adc=-1`、`gas_permille=-1`、`gas_quality=TIMEOUT`，内部哨兵映射为串口无效值 -1

#### Scenario: 气体原始值越界
- **WHEN** MQ-2 读取返回大于 4095 的非哨兵值
- **THEN** 记录 `gas_adc=-1`、`gas_permille=-1`、`gas_quality=INVALID`

### Requirement: PM2.5 脉冲时序与课程换算
PM2.5 采样 SHALL 使用 PA6/ADC2_IN6 与 PC8 控制；每次采样将 PC8 拉低 280 µs 后触发 ADC 转换，转换完成后保持低电平 23 µs 再拉高，并等待约 9680 µs 恢复期进入下一周期（周期约 10 ms）；记录 `pm_adc`（0–4095，转换失败输出 -1）、`pm_course_milli=170×raw_adc−100`、`pm_quality` 与公式、单位和未现场标定状态；任意退出路径与初始化失败均将 PC8 恢复高电平。

#### Scenario: 正常颗粒物采样
- **WHEN** PC8 脉冲时序执行完成且 PA6/ADC2_IN6 返回 100
- **THEN** 记录 `pm_adc=100`、`pm_course_milli=16900`（16.900 µg/m³）、`pm_quality=OK`，PC8 回到高电平

#### Scenario: 采样超时恢复 LED 高电平
- **WHEN** PM2.5 转换超时、ADC 初始化失败或通道读取失败
- **THEN** PC8 恢复高电平，记录 `pm_adc=-1`、`pm_course_milli=-1` 与 `pm_quality=TIMEOUT`

#### Scenario: 低原始值标记无效
- **WHEN** PA6/ADC2_IN6 返回 0 且转换成功
- **THEN** 记录 `pm_adc=0`、`pm_course_milli=-100`（-0.100 µg/m³）与 `pm_quality=INVALID`，保留负换算值

### Requirement: 单点采样预算与质量判定
单个采样路点从采样启动到结果返回的预算 SHALL 为 1000 ms，覆盖 MQ-2 与 PM2.5 两路；预算到期未完成的传感器 SHALL 记为 `TIMEOUT`，无效读数记为 `INVALID`，任务状态机在 1000 ms 内获得该点结果并继续按采样策略处理；超时后到达的采样结果不写入当前路点记录。

#### Scenario: 预算内完成两路采样
- **WHEN** 两路传感器均在 1000 ms 内返回有效转换
- **THEN** 生成一条双路 `quality=OK` 的记录，任务状态机在预算内收到完成通知

#### Scenario: 单点预算到期
- **WHEN** 单点采样进行到 1000 ms 仍有传感器未完成
- **THEN** 执行器在 1000 ms 收到完成通知，未完成传感器记为 `TIMEOUT`，迟到结果被丢弃，任务按失败策略继续或停车

### Requirement: 采样记录字段与位姿关联
每条采样记录 SHALL 包含内部关联 `run_id` 与字段 `point_index`、相对 EXECUTE 倒计时开始的 `timestamp_ms`、采样开始时刻位姿 `x_mm`/`y_mm`/`heading_mdeg`、`gas_adc`、`gas_permille`、`gas_quality`、`pm_adc`、`pm_course_milli`、`pm_quality` 及公式/单位/标定状态；同一路点最多生成一条采样记录。

#### Scenario: 记录字段与位姿一致
- **WHEN** 车辆在坐标 `(0,800)`、朝向 `90000 mdeg`、相对倒计时开始 5200 ms 时对路点 2 完成采样
- **THEN** 记录包含匹配 run_id、`point_index=2`、`timestamp_ms=5200`、位姿 `(0,800,90000)`、两路原始值、换算值与质量标记

#### Scenario: 两路质量独立记录
- **WHEN** MQ-2 有效而 PM2.5 转换超时
- **THEN** 同一记录中 `gas_quality=OK`、`pm_quality=TIMEOUT`，两路字段分别保留

### Requirement: 记录容量与截断标志
采样记录容量 SHALL 为 128 条；记录已满时 SHALL 停止追加、保留已有记录并置 `records_truncated=true`，再按 `sample_failure_policy` 继续或停车；记录与截断标志 SHALL 在复位、成功 COMMIT 或新 run 受理时清空。

#### Scenario: 达到 128 条后停止追加
- **WHEN** 已有 128 条采样记录且又到达新的采样路点
- **THEN** 记录数保持 128，已有记录保持不变，`records_truncated=true`

#### Scenario: 记录满时 CONTINUE 策略
- **WHEN** 记录已满且 `sample_failure_policy=CONTINUE`
- **THEN** 执行器继续执行后续路点，摘要保留 `records_truncated=true` 与 128 条记录

#### Scenario: 记录满时 STOP 策略
- **WHEN** 记录已满且 `sample_failure_policy=STOP`
- **THEN** 四轮停车并进入 `fault`，摘要保留 `records_truncated=true` 与已有记录

### Requirement: 继续与停止失败策略
`sample_failure_policy` SHALL 仅控制采样故障（传感器 `TIMEOUT`/`INVALID`、记录满）；`CONTINUE` 时记录状态并继续执行后续路点，`STOP` 时立即停车、转为 `fault` 并保留已记录样本与轨迹；轮速、控制周期、到点与停稳故障始终停车并发 `fault`；策略值来自已提交路线并在任务受理后固定。

#### Scenario: CONTINUE 策略记录失败后继续
- **WHEN** 某采样路点 MQ-2 为 `TIMEOUT`、PM2.5 为 `OK` 且策略为 `CONTINUE`
- **THEN** 写入带 `TIMEOUT` 质量标记的记录后车辆继续下一段，任务保持运行

#### Scenario: STOP 策略采样失败停车
- **WHEN** 某采样路点传感器为 `TIMEOUT` 或 `INVALID` 且策略为 `STOP`
- **THEN** 四轮立即停车，任务进入 `fault` 并记录采样失败类别（`SAMPLE_TIMEOUT`/`SAMPLE_INVALID`/`SAMPLE_CAPACITY`），后续路点停止执行

#### Scenario: 非采样故障始终停车
- **WHEN** 策略为 `CONTINUE` 且发生 `WHEEL_NO_COUNT`、`CONTROL_OVERRUN`、`SEGMENT_TIMEOUT`、`ENDPOINT_MISS` 或 `SETTLE_TIMEOUT`
- **THEN** 四轮停车并进入对应 fault，`CONTINUE` 仅作用于采样故障

#### Scenario: 策略在受理后固定
- **WHEN** 路线以 `STOP` 策略提交并受理 EXECUTE
- **THEN** 本次 run 的失败策略保持 `STOP`，后续命令保持该值

### Requirement: 采样结果分页与复位清空
采样服务 SHALL 按记录顺序提供最多 128 条记录数据源，供 03 以大写 `kind=SAMPLES` 按 offset 与 limit（1–8）在终态稳定分页；运行中 RESULT 返回 `BUSY`，新任务受理或成功 COMMIT 替换结果时 03 返回 `RESULT_CHANGED`；记录关联当前 run_id，旧 run_id 不再返回；复位清空记录、计数与 `records_truncated`。

#### Scenario: 采样记录分页回读
- **WHEN** 当前 run 终态记录 5 条采样且 RESULT 请求 `kind=SAMPLES`、offset=0、limit=8
- **THEN** 返回 5 条按合同字段顺序排列的记录，末帧携带 END、next_offset=5 与 total=5，重复读取结果相同

#### Scenario: 运行中与结果替换
- **WHEN** 任务运行中请求 RESULT，或终态分页期间新 run/COMMIT 替换结果
- **THEN** 运行中返回 `BUSY`，终态替换返回 `RESULT_CHANGED` 并重新 STATUS

#### Scenario: 复位清空记录
- **WHEN** 存在采样记录时控制器复位
- **THEN** 采样计数为 0，`records_truncated=false`，读取 SAMPLES 返回无结果状态；标定由 Flash 自动加载保持可用，窗口重新上传路线后即可再次采样

### Requirement: 采样线程与静态资源复用
采样服务 SHALL 在独立工作线程执行，复用启动时一次性创建的线程、4 × 48 字节采样队列与互斥锁；运行期零动态内存分配与释放；采样期间运动控制周期与编码器计数保持运行，任务摘要记录 `max_control_interval_us`。

#### Scenario: 运行期资源复用
- **WHEN** 任务在多个采样路点间运行并反复执行新任务
- **THEN** 采样线程、采样队列与互斥锁句柄保持不变，堆分配与释放计数保持启动后基线

#### Scenario: 采样期间控制周期保持
- **WHEN** PM2.5 280 µs 低脉冲、23 µs 恢复与约 10 ms 周期执行
- **THEN** 运动线程控制周期持续运行，首次目标 `max_control_interval_us` 不超过 20000 µs，采样结束后继续执行下一段
