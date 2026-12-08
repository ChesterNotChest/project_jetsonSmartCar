# Spec Delta

## Purpose

定义课程任务 17 在新课程附件与真实 AT32 小车上完成四路 AB 相编码器引脚/中断核验、32 位计数与临界区、1232 计数/圈、真实 tick 速度换算和实板部分响应记录的能力，并区分单通道响应与四通道标定。

## ADDED Requirements

### Requirement: 编码器记录必须标注事后归类

任务 17 记录 SHALL 明确说明这是 2026-12-08 事后补记，并把构建、静态、串口实测、用户实板观察和未决项分开；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅时能识别来源

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写有“事后归类/事后补记”，且编码器手转数据标为串口实测

#### Scenario: 单通道响应不被扩大

- **WHEN** 只有第二通道出现非零 `rps_milli`
- **THEN** 记录为“第二通道响应”，不写成四通道全部通过

### Requirement: 编码器工程必须从课程附件独立构建

任务 17 MUST 使用课程附件 `vendor/device` 构建独立 `course_encoder` 产品，链接 `motor_ctrl`、`bsp_encoder`、`encoder_demo`，并用 `--whole-archive` 保留四个强 EXINT ISR；最终 MUST 产出 `course_encoder_run.bin`。

#### Scenario: run 镜像存在

- **WHEN** 检查任务 4 固件
- **THEN** `course_encoder_run.bin` 存在，154,276 字节，SHA-256 为 `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1`

#### Scenario: 四路 ISR 已链接

- **WHEN** 检查 run ELF
- **THEN** `EXINT2_IRQHandler`、`EXINT0_IRQHandler`、`EXINT15_10_IRQHandler`、`EXINT9_5_IRQHandler` 均为强符号，且向量表项指向对应函数

### Requirement: 四路 AB 相与 EXINT/IRQ 映射必须明确

编码器 MUST 按原理图映射：M1 PA2/PA3=EXINT2/IRQ8，M2 PB0/PB1=EXINT0/IRQ6，M3 PB13/PB12=EXINT13/IRQ40，M4 PB9/PB8=EXINT9/IRQ23；A 相 MUST 触发双边沿中断，B 相 MUST 在边沿时采样。

#### Scenario: 映射表可复核

- **WHEN** 审阅 `bsp_encoder.c` 或 `PIN_MAPPING_AND_ALGORITHM.md`
- **THEN** 四路的 A/B 引脚、EXINT 线、IRQ、向量表项与原理图一致，教程中 M1/M2/M3 的错位被标为差异

#### Scenario: 共用中断线

- **WHEN** 多个编码器共用 EXINT15_10 或 EXINT9_5
- **THEN** ISR 逐线检查并清除各自标志，不误计未触发线

### Requirement: 计数必须使用 32 位并在短临界区内读清零

编码器累计计数 MUST 使用足够位宽（本轮为 `int32_t`），周期读取与清零 MUST 在 `LOS_IntLock/LOS_IntRestore` 短临界区内完成；打印和速度换算 MUST 在临界区外。

#### Scenario: 读清零原子性

- **WHEN** 读取四路计数并清零
- **THEN** 快照与清零之间不被新的编码器中断插入，边沿不会在两步之间丢失

#### Scenario: 临界区不包含打印

- **WHEN** 检查 `encoder_read_and_clear`
- **THEN** 临界区只包含读/存/清零，`printf`、浮点/定点换算在临界区外

### Requirement: 速度必须按 1232 计数/圈和真实 tick 计算

每输出轴圈计数 MUST 使用 `56 × 11 × 2 = 1232` 的口径，速度 MUST 用实际经过 tick 与 `osKernelGetTickFreq()` 计算，输出 MUST 保留 1/1000 r/s 的非零分辨率。

#### Scenario: 低转速不截断

- **WHEN** 一个采样周期内计数不足 1 r/s
- **THEN** 仍输出非零 `rps_milli` 或明确的小数值，不用整数除法截断为 0

#### Scenario: 周期异常

- **WHEN** `elapsed_ticks` 为 0 或异常
- **THEN** 跳过本次速度换算并记录异常，不除以 0

### Requirement: 编码器实板结论必须按第二通道响应记录

run 镜像已运行、手转停转轮得到 `rps_milli=0,-193,0,0` MUST 记录为串口实测；其余三个通道多为 0 MUST 保留为未解决，MUST NOT 写成四通道通过。

#### Scenario: 第二通道响应

- **WHEN** 读取 `20261208_161632_COM9` 的 08:19:34.842
- **THEN** 可见 `raw=0,-239,0,0`、`rps_milli=0,-193,0,0`，说明第二通道有计数响应

#### Scenario: 其余通道未响应

- **WHEN** 检查同一会话的其他采样
- **THEN** 第一、三、四通道大多为 0；第二通道有响应，四通道标定未完成

### Requirement: 方向、相序与 1232 标定必须保留为未决

M2/M3 的 A/B 相接与原理图相反 MUST 作为方向未决项记录；四路方向符号、每圈 1232 计数、PWM/机械响应和持续稳定性 MUST 保持未验证。

#### Scenario: 方向未标定

- **WHEN** 总结编码器结论
- **THEN** 明确写出 M2/M3 A/B 反向会影响方向，四路方向尚未逐轮标定

#### Scenario: 稳定通过状态

- **WHEN** 只有第二通道的短时手动转动数据
- **THEN** 不写“编码器四通道稳定通过”，持续运行/高速/换向/溢出仍未验证
