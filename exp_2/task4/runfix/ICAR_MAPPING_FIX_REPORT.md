# iCar.bin 电机通道分析与 task4 修正指引

日期：2026-12-22

范围：对 `下位机刷机/iCar.bin` 做静态二进制分析，提取电机初始化、GPIO 复用与 PWM 通道；对照 task4 当前源码和实车观察，供 task2–task4 分工修正。

## 结论

原车 `iCar.bin` 的四路电机 PWM 使用 **TMR4、TMR9、TMR2、TMR1**。第四路使用 TMR1 的 PE9/PE10 互补输出。它没有把 PB10/PB11 配置为 TMR2 PWM；二进制中 PB10/PB11 被配置为普通 GPIO 并成组翻转。

当前综合固件原先按 task4 工作副本将 FR→M2→PB10/PB11，用户实测该动作会闪动车头大灯。结合 iCar 的 PB10/PB11 GPIO 写入，这说明现有 task4/综合项目中的 M2 引脚假设与可工作的原车固件不一致。车头大灯与板载状态灯 PC1、PM2.5 LED PC8、氛围灯是不同电路；本报告中的实测特指车头大灯。

## 文件特征

| 项目 | 值 |
| --- | --- |
| 路径 | `下位机刷机/iCar.bin` |
| 大小 | 181,552 bytes |
| SHA-256 | `7c914aa1d3cfecbd2533839a073c9f643b95cc22f4a4279d281f7c15b9ea1811` |
| 格式 | 裸 ARM Thumb-2 固件，加载基址 `0x08000000` |
| 初始 MSP | `0x20018000` |
| Reset 向量 | `0x0801715d` |
| 可见字符串 | `OpenHarmony-4.1.7.5`、`SLHSP104`、`OpenHarmony 4.1 Release`、`motor start`、`1:%d,2:%d,3:%d,4:%d`、`TaskSpeed`、`PID_Param_Init` |

该文件是剥离符号的 BIN，没有 ELF 符号表。反汇编地址按 BIN 基址定位，调用地址最低位为 Thumb 状态位。

## 电机相关的指令级分析

在本机可用环境中，`arm-none-eabi-objdump` 不可用；分析使用 Python Unicorn 2.1.4 装载 BIN、执行电机函数并 hook 外设 MMIO 写入，再按 AT32F403A 地址表解释寄存器。结果可按下列地址与写入复核。

### 初始化入口与调用路径

| 地址 | 识别内容 |
| --- | --- |
| `0x08008750` | `motor_init`；依次调用时钟、GPIO/IOMUX、定时器初始化 |
| `0x0800878c` | CRM 时钟初始化调用点 |
| `0x08008818` | GPIO 与 IOMUX 初始化 |
| `0x080088bc` | TMR1/TMR2/TMR4/TMR9 初始化 |
| `0x08008a54` | `Motor_Stop`；更新四个电机使用的八个 CCR |
| `0x08008b40` | `Motor_Set_Pwm`；按电机编号写入对应定时器 CCR |
| `0x0800b97c`, `0x0800b99c`, `0x0800b9bc`, `0x0800b9dc` | 应用层四路电机 PWM 调用点 |
| `0x0800b466` | 应用层 `Motor_Stop` 调用点 |

### 引脚复用及定时器写入

| MMIO 写入 | 含义 |
| --- | --- |
| `0x40010800 ← 0x00000099` | GPIOA PA0/PA1 设为复用输出 |
| `0x40011404 ← 0x99000000` | GPIOD PD14/PD15 设为复用输出 |
| `0x40011800 ← 0x09900000` | GPIOE PE5/PE6 设为复用输出 |
| `0x40011804 ← 0x00000990` | GPIOE PE9/PE10 设为复用输出 |
| `0x40010024 ← 0x00001003` | IOMUX 中启用 TMR1_MUX_11 与 TMR4_MUX；不含 TMR2_MUX_10 |
| `0x40010020 ← 0x00000001` | IOMUX 中启用 TMR9_MUX |

GPIOB 的 PB10/PB11 没有设为定时器复用，TMR2_MUX_10 未启用。TMR2 使用默认 PA0/PA1 通道。

### 四路电机编号到 PWM 的关系

Unicorn 运行 `Motor_Set_Pwm(id, pulse)` 并记录 CCR 写入，得到：

| iCar 编号 | 正脉冲输出 | 负脉冲输出 | PWM 引脚对 |
| --- | --- | --- | --- |
| id 0 | TMR4 CCR4 | TMR4 CCR3 | PD15 / PD14 |
| id 1 | TMR9 CCR1 | TMR9 CCR2 | PE5 / PE6 |
| id 2 | TMR2 CCR2 | TMR2 CCR1 | PA1 / PA0 |
| id 3 | TMR1 CCR2（CH2C） | TMR1 CCR1 | PE10 / PE9 |

定时器初始化的观测值：TMR1 CCTRL 写入 `0x41`（CH1 与 CH2C 输出使能位），TMR2 `0x11`（CH1/2），TMR4 `0x1100`（CH3/4），TMR9 `0x11`（CH1/2）；PWM 周期寄存器 PR 为 3999。原车代码对 TMR1 还启用高级定时器主输出 OEN；TMR2、TMR4、TMR9 不使用 OEN。

方向顺序不能简单照搬“第一引脚为正”的抽象：iCar id0 的正脉冲在 PD15，id2 的正脉冲在 PA1，id3 的正脉冲在 PE10。修正时应将这些 CCR 方向纳入 `motor_sign` 默认值或驱动通道顺序，并用反汇编写入复核。

### PB10/PB11 的原车用途线索

iCar 对 GPIOB 的 PB10/PB11 做普通 GPIO 输出配置，存在将两脚同时置高、延时、再同时置低的操作；它们没有出现在 PWM 复用表，也没有出现在四路 `Motor_Set_Pwm` CCR 分发中。按 AM2857 输入语义，两脚同高/同低不会形成单向 PWM 驱动，行为符合灯类控制信号。

用户在综合固件上选择 FR 轮测时观察到车头大灯闪烁；综合固件当时把 FR→M2→PB10/PB11。该实测与 iCar 的 GPIO 写入相互印证。现有资料还不足以单独区分 PB10/PB11 在当前底板上直接接到大灯，或经过线束/驱动电路接到大灯；应将此电气归属列为待核对项。

## 与 task4 工作副本的关键差异

task4 当前工作副本此前按下列映射组织电机驱动：M1=TMR2 PA0/PA1、M2=TMR2 PB10/PB11、M3=TMR4 PD14/PD15、M4=TMR9 PE5/PE6。它与 iCar 二进制有三处关键出入：

1. 把 PB10/PB11 当作 M2 PWM；iCar 将其作为 GPIO 翻转，且用户实测 FR 测试会闪车头大灯。
2. 漏掉 TMR1 CH1/CH2C 与 PE9/PE10，iCar id3 的第四路输出因此没有对应实现。
3. iCar 电机编号顺序为 TMR4、TMR9、TMR2、TMR1；task4 工作副本的编号顺序不同，PA0/PA1 与 PD14/PD15 的正负 CCR 方向也相反。

task4 的原理图工作副本把 PB10/PB11 标为 M2A/M2B，与 iCar 固件实际用途发生冲突。对当前这辆车，用户已验证 iCar 能控制四轮，因此按 iCar 的可工作固件证据修正源码和实验文档，并在记录中保留原理图冲突来源；不要把两者写成一致。

## 给 exp/task 修复者的指引

- task4 `motor.c/.h`、PWM 示例、引脚表和 README 采用 iCar 的四组通道：`TMR4/PD14–15`、`TMR9/PE5–6`、`TMR2/PA0–1`、`TMR1/PE9–10`。
- 移除 PB10/PB11 作为电机 PWM 的假设以及 `TMR2_MUX_10` 电机初始化；保留 PB10/PB11 为待确认的灯类 GPIO 网络，不把它们重新分配给电机。
- TMR1 是高级定时器：配置 TMR1_MUX_11、CH1 与 CH2C、主输出 OEN；OEN 校验只用于 TMR1。TMR2/4/9 是通用定时器，不读 BRK.OEN。
- 比对正负 CCR 顺序、active-low 极性、停车和四路软件编号；把 iCar 编号与 FL/FR/RL/RR 逻辑轮位映射分开记录。
- 编译与静态检查分别报告“源码/反汇编结果”；实车轮子、车头大灯、电机插头和编码器响应仍按实际观测记录，不能仅由二进制推断连接器名称。
- task2/3 如需复用 AT32 示例，检查官方板载 LED/按键初始化是否会占用 PD14/PD15 或其它电机脚；小车固件应按小车引脚表初始化。

## 证据边界与下一步

- **二进制证据：** iCar 的向量、字符串、GPIO/IOMUX 写入、定时器寄存器写入和 `Motor_Set_Pwm` 的 CCR 路由。
- **源码证据：** task4 工作副本和 route_car 当前曾使用的 PB10/PB11=M2 映射及 FR 默认 wheel_map。
- **实板证据：** 用户验证 iCar 可控制四轮；route_car 的 FR RAW 使车头大灯闪烁。
- **仍需实物记录：** PB10/PB11 到车头大灯插座/电机插座的断电导通矩阵；修正后四个轮位的实际响应和编码器计数。

最短复核只需给 iCar BIN 做一次独立反汇编/模拟复跑并比对上述 MMIO/CCR 表，再在修正后的 task4/route_car 上逐轮短测；不需要先做整套距离、转角标定。
