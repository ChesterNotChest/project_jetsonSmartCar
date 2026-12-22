# Spec Delta

## Purpose

定义课程任务 16 在新课程附件与真实 AT32 小车上完成四路直流电机映射、PWM 初始化、方向/停止控制、OEN 校验修正、独立构建和实板运行边界的能力，并区分三轮转动与四轮验收。

## ADDED Requirements

### Requirement: 任务 4 记录必须标注事后归类

任务 4 记录 SHALL 明确说明这是 2026-12-08 事后补记，并按构建、静态检查、串口实测、用户实板观察、未决项分别标注；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅时能识别来源

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写有“事后归类/事后补记”，且“三轮转一轮停”标为用户实板观察

#### Scenario: 旧报告状态被纠正

- **WHEN** 旧 proposal/报告仍写 `hardware_tested=false` 或“未烧录”
- **THEN** 本次记录明确写出 run 镜像已实际运行，同时保留未解决问题；旧状态按实际运行结果更新

### Requirement: 电机工程必须从课程附件独立构建

任务 16 MUST 使用课程附件 `vendor/device` 构建独立 `course_motor` 产品，链接 `motor_ctrl` 与 `motor_demo`，并用 `--whole-archive` 保留入口；历史 `course_motor_run.bin`（旧引脚映射）保留为历史产物，2026-12-22 引脚修正后的源码 MUST 重新构建并记录新的 `course_motor_run.bin` 哈希。

#### Scenario: 历史 run 镜像保留

- **WHEN** 检查任务 4 固件
- **THEN** 旧 `course_motor_run.bin` 存在，151,404 字节，SHA-256 为 `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d`，标注为旧引脚映射历史产物；修正源码尚未重编

#### Scenario: 入口与线程已链接

- **WHEN** 检查 run ELF
- **THEN** `MotorEntry`、`MOTOR_Task`、`motor_init`、`Motor_Set_Pwm`、`Motor_Stop` 均存在，且 `MotorEntry` 调用 `motor_init`

### Requirement: 四路电机必须按 iCar 实车通道映射

M1..M4 MUST 按可工作 `iCar.bin` 的实车通道映射：M1/id0 PD15/PD14=TMR4_CH4/CH3（`TMR4_MUX`），M2/id1 PE5/PE6=TMR9_CH1/CH2（`TMR9_MUX`），M3/id2 PA1/PA0=TMR2_CH2/CH1（默认映射，MUST NOT 启用 `TMR2_MUX_10`），M4/id3 PE10/PE9=TMR1_CH2C/CH1（`TMR1_MUX_11` + TMR1 主输出 OEN）；PB10/PB11 MUST NOT 作为电机 PWM（iCar 中为普通 GPIO/车头大灯线索）。

#### Scenario: 映射表可复核

- **WHEN** 审阅 `PIN_MAPPING_AND_ALGORITHM.md` 或 `src-course/.../motor.c`
- **THEN** 四路均列出 iCar 编号、正/负 CCR、MCU 引脚、TMR/通道与重映射，旧原理图 PB10/PB11 假设作为冲突来源保留

#### Scenario: 使用 TMR1 CH2C 互补通道

- **WHEN** 检查 M4 的 PWM 配置
- **THEN** 使用 TMR1 CH2C/CH1（PE10/PE9），配置 `TMR1_MUX_11` 并校验 CCTRL 的 C1EN|C2CEN（`0x41`）

### Requirement: OEN 只用于 TMR1，TMR2/4/9 使用 CCTRL 通道使能位

TMR1 MUST 启用主输出 OEN 并校验 CCTRL 的 C1EN|C2CEN（`0x41`）；对通用定时器 TMR2/TMR4/TMR9 初始化校验 MUST 使用 CCTRL 通道使能位（TMR2 `0x11`、TMR4 `0x1100`、TMR9 `0x11`），MUST NOT 读取 `BRK.OEN` 作为启动门禁，MUST NOT 对 TMR2/4/9 调用 `tmr_output_enable()`。

#### Scenario: OEN 误阻断被记录

- **WHEN** 检查 `20261208_160257_COM9` 的历史日志
- **THEN** 可见 `[MOTOR] verify TMR2 NG ... oen=0` 与 `motor_init NG`，并标注这是旧版额外 OEN 预检导致的错误

#### Scenario: CCTRL 与 TMR1 OEN 校验生效

- **WHEN** 检查修正后源码的 `motor_verify_timer`
- **THEN** 该函数读取 CCTRL（+0x20）并按 TMR1 `0x41`、TMR2 `0x11`、TMR4 `0x1100`、TMR9 `0x11` 校验；TMR1 额外校验主输出 OEN，TMR2/4/9 不读取 OEN 且不调用 `tmr_output_enable`

### Requirement: 堆与串口必须满足 run 镜像运行条件

run 镜像 MUST 使用 `__heap_end - __heap_start` 作为堆大小，MUST NOT 使用固定 200 KiB；日志 MUST 走 USART1 PA9 TX / PA10 输入、115200 8N1、轮询发送。

#### Scenario: 堆终点在边界内

- **WHEN** 检查 run ELF
- **THEN** 电机堆为 `0x200018f8..0x20016000`（83,720 B），反汇编中没有固定 `0x32000/204800`

#### Scenario: 串口可从 CH340 观察

- **WHEN** 检查 `uart_print_init` 与 `fputc`
- **THEN** 使用 USART1 基址 `0x40013800`、GPIOA、PA9 掩码 `0x200`，接收器关闭，无 DMA/USART2 日志路径

### Requirement: 电机实板结论必须按部分通过记录

run 镜像已运行和串口命令存在 MUST 记录；用户观察“四轮中三轮转、一轮停” MUST 记录为旧实板事实；2026-12-22 iCar 通道分析定位引脚根因后，MUST NOT 写成修正后已实板验证或四轮全部正常。

#### Scenario: 命令在跑

- **WHEN** 读取 `20261208_161243_COM9`
- **THEN** 可见 `[MOTOR] cmd=100..500`、每步约 50 tick，说明控制线程和命令在运行

#### Scenario: 一轮停转的旧事实与引脚根因

- **WHEN** 用户观察四轮并核对 iCar.bin 分析
- **THEN** 记录旧实板事实为三轮转动、一轮停转；2026-12-22 由 iCar 通道分析定位旧 M2=PB10/PB11 引脚错误（PB10/PB11 是车头大灯 GPIO、缺少 TMR1/PE9/PE10），修正源码待重编与实板逐轮复核，MUST NOT 写成修正后已实板通过

### Requirement: M2/M3 A/B 反向与方向标定必须保留为未决

M2/M3 的 A/B 相接与原理图相反 MUST 被记录为会影响方向判断；方向符号、相序、PWM 实际频率和停止/刹车行为 MUST 保持未验证，直到逐轮实测。

#### Scenario: 方向问题被记录

- **WHEN** 审阅电机映射/实板记录
- **THEN** 明确写出 M2/M3 A/B 反向会影响方向；先查接线/相序，再评估符号修正

#### Scenario: 软件状态记录

- **WHEN** 总结任务 4 电机结论
- **THEN** 写明旧软件状态为“三轮转动、一路停转”；2026-12-22 由 iCar 分析定位引脚根因，修正源码仍需重编后逐轮实板确认
