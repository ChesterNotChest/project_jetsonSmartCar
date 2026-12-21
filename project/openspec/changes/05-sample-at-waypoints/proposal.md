# Proposal

## Why

04 将车辆逐点停在采样路点，课程任务 6 已提供 MQ-2 与 PM2.5 的引脚、采集时序和换算公式；项目需要把两路采样接入停稳后的路点流程，在 RAM 限额内记录带质量的样本，并支持默认 USB 连接下或可选脱线重连后的分页回读；标定由 02 保存到 Flash 并启动自动加载，采样流程无需每次上电重新上传标定。

## What Changes

- 新增采样工作线程与共享 ADC2 服务：MQ-2 使用 PA4/ADC2_IN4，PM2.5 使用 PA6/ADC2_IN6 与 PC8 LED 脉冲；ADC2 通道选择、互斥锁内转换等待（设上限）、超时释放与初始化校准超时由共享服务管理，长中断锁与格式化位于临界区外。
- 实现 MQ-2 `gas_permille=(raw×1000+2047)/4095` 与 PM2.5 `pm_course_milli=170×raw−100`，PM2.5 使用 PC8 低电平 280 µs、触发采样、23 µs 后恢复高电平、约 9680 µs 恢复期与约 10 ms 周期时序；串口无效 raw 与换算值输出 -1，质量区分 TIMEOUT/INVALID。
- 在 04 到点停车、沿程/目标线 20 mm 判据与速度连续 200 ms 低于标定停稳阈值后执行 `dwell_ms`，随后进入采样；单点采样预算 1000 ms，超时与无效读数记录对应质量标记。
- 每条采样记录包含 run_id、point_index、相对 EXECUTE 倒计时开始的 timestamp_ms、位姿 x/y/heading、gas_adc、gas_permille、gas_quality、pm_adc、pm_course_milli、pm_quality 及公式/单位/标定状态。
- 采样记录最多 128 条，满后停止追加并设置 `records_truncated`；`sample_failure_policy` 为 CONTINUE 时记录采样失败后继续执行，为 STOP 时停车并转 `fault`；轮速、控制与到点故障始终停车。
- 向 03 的 RESULT 分页提供 `kind=SAMPLES` 数据源，运行中返回 BUSY，终态稳定分页，新任务替换返回 RESULT_CHANGED；复位清空记录；默认 USB 保持连接完成采样与回读，脱线重连作为可选验收分支；新增主机测试与实板测试覆盖停稳采样、错误质量、超时、STOP 策略和容量边界。

## Capabilities

### New Capabilities

- `waypoint-sampling`: 路点停稳后的 MQ-2/PM2.5 采集、共享 ADC 调度、课程换算与质量标记、采样记录容量与失败策略、结果回读数据源。

### Modified Capabilities

- 无。

## Impact

- 依赖 03 `serial-route-service` 的 RESULT 分页与策略字段，依赖 04 `polyline-missions` 的到点停稳、`dwell_ms` 和任务状态机协调。
- 为 06 `route-editor` 提供采样显示字段，为 07 `integrated-mission-delivery` 提供采样验收对象。
- 复用 `exp_3/task6` 的引脚、时序与课程换算约定、`exp_3/task8` 的有界队列/互斥/线程模式和 `exp_2/task4/runfix` 的平台修复；源码位于 `firmware/`，测试位于 `tests/`，证据位于 `evidence/`；课程既有源码和固件保持不变。
