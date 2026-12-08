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

任务 16 MUST 使用课程附件 `vendor/device` 构建独立 `course_motor` 产品，链接 `motor_ctrl` 与 `motor_demo`，并用 `--whole-archive` 保留入口；最终 MUST 产出 `course_motor_run.bin`。

#### Scenario: run 镜像存在

- **WHEN** 检查任务 4 固件
- **THEN** `course_motor_run.bin` 存在，151,404 字节，SHA-256 为 `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d`

#### Scenario: 入口与线程已链接

- **WHEN** 检查 run ELF
- **THEN** `MotorEntry`、`MOTOR_Task`、`motor_init`、`Motor_Set_Pwm`、`Motor_Stop` 均存在，且 `MotorEntry` 调用 `motor_init`

### Requirement: 四路电机必须按原理图映射

M1..M4 MUST 按原理图映射：M1 PA0/PA1=TMR2_CH1/CH2，M2 PB11/PB10=TMR2_CH4/CH3，M3 PD15/PD14=TMR4_CH4/CH3，M4 PE5/PE6=TMR9_CH1/CH2；M2 MUST 使用 `TMR2_MUX_10`，M3 MUST 使用 `TMR4_MUX`，M4 MUST 使用 `TMR9_MUX`。

#### Scenario: 映射表可复核

- **WHEN** 审阅 `PIN_MAPPING_AND_ALGORITHM.md`
- **THEN** 每个电机均有网络名、MCU 引脚、TMR/通道和重映射，且教程中 M1=TMR4、M3=TMR1 的写法被标为不符

#### Scenario: 不使用 TMR1 互补通道

- **WHEN** 检查 M3 的 PWM 配置
- **THEN** 使用 TMR4 CH3/CH4，不使用 PE10 的 TMR1_CH2C 互补输出

### Requirement: TMR2/4/9 不得用 BRK.OEN 作为初始化门禁

对通用定时器 TMR2/TMR4/TMR9，初始化校验 MUST 使用 CCTRL 通道使能位，MUST NOT 读取 `BRK.OEN` 作为启动门禁；`tmr_output_enable()` 对通用定时器的调用 MUST 删除。

#### Scenario: OEN 误阻断被记录

- **WHEN** 检查 `20261208_160257_COM9` 的历史日志
- **THEN** 可见 `[MOTOR] verify TMR2 NG ... oen=0` 与 `motor_init NG`，并标注这是本次额外 OEN 预检导致的错误

#### Scenario: CCTRL 校验生效

- **WHEN** 检查 run ELF 的 `motor_verify_timer`
- **THEN** 该函数读取 CCTRL（+0x20）并按 TMR2 `0x1111`、TMR4 `0x1100`、TMR9 `0x0011` 校验，且 `tmr_output_enable` 符号不存在

### Requirement: 堆与串口必须满足 run 镜像运行条件

run 镜像 MUST 使用 `__heap_end - __heap_start` 作为堆大小，MUST NOT 使用固定 200 KiB；日志 MUST 走 USART1 PA9 TX / PA10 输入、115200 8N1、轮询发送。

#### Scenario: 堆终点在边界内

- **WHEN** 检查 run ELF
- **THEN** 电机堆为 `0x200018f8..0x20016000`（83,720 B），反汇编中没有固定 `0x32000/204800`

#### Scenario: 串口可从 CH340 观察

- **WHEN** 检查 `uart_print_init` 与 `fputc`
- **THEN** 使用 USART1 基址 `0x40013800`、GPIOA、PA9 掩码 `0x200`，接收器关闭，无 DMA/USART2 日志路径

### Requirement: 电机实板结论必须按部分通过记录

run 镜像已运行和串口命令存在 MUST 记录；用户观察“四轮中三轮转、一轮停” MUST 记录为实板事实；MUST NOT 写成四轮全部正常或停转根因已定位。

#### Scenario: 命令在跑

- **WHEN** 读取 `20261208_161243_COM9`
- **THEN** 可见 `[MOTOR] cmd=100..500`、每步约 50 tick，说明控制线程和命令在运行

#### Scenario: 一轮停转仍未解决

- **WHEN** 用户观察四轮
- **THEN** 记录三轮转动、一轮停转；停转根因未定位，静态检查没有找到足以解释完全停转的软件根因

### Requirement: M2/M3 A/B 反向与方向标定必须保留为未决

M2/M3 的 A/B 相接与原理图相反 MUST 被记录为会影响方向判断；方向符号、相序、PWM 实际频率和停止/刹车行为 MUST 保持未验证，直到逐轮实测。

#### Scenario: 方向问题被记录

- **WHEN** 审阅电机映射/实板记录
- **THEN** 明确写出 M2/M3 A/B 反向会影响方向；先查接线/相序，再评估符号修正

#### Scenario: 软件状态记录

- **WHEN** 总结任务 4 电机结论
- **THEN** 写明软件状态为“三轮转动、一路停转”，停转轮、接线、驱动、电源和机械仍待排查
