# 课程任务 16/17：引脚差异与暂定算法

本文件记录 **原理图、教程代码、旧适配源码** 三者之间的引脚差异，以及本轮编译所采用的暂定算法。它不是实板测量记录；所有结论都来自课程附件中的原理图/数据表/源码，均待实板复核。

- 证据目录：`exp_2/task2/附件`（真实课程包，798 个文件）
- 原理图：`exp_2/task4/media/16.机器人外设之电机转动/media/image7.png`（MCU-AT32F403A，第 3/6 页）
- 电机驱动：同目录 `image6.png`、`image8.png`（AM2857 真值表）
- 编码器参数：`exp_2/task4/media/17.机器人外设之编码器的转速调整/media/image4.png`
- 教程：`16.机器人外设之电机转动.md`、`17.机器人外设之编码器的转速调整.md`
- 旧适配源码：`exp_2/task4/src-motor`、`exp_2/task4/src-encoder`、`exp_2/openharmony-car/apps`
- 本轮没有连接、烧录、复位、擦除或串口操作任何硬件。`flash_approved=false`、`hardware_tested=false`。

## 1. 电机映射：原理图 vs 教程

原理图网络名到 MCU 引脚（AT32F403A-LQFP100）：

| 电机 | 原理图网络 | MCU 引脚 | TMR/通道 | 教程 16 代码实际使用 | 教程 16 头文件注释 | 差异结论 |
| --- | --- | --- | --- | --- | --- | --- |
| M1 | M1A / M1B | PA0 / PA1 | TMR2_CH1 / CH2 | TMR4_CH4 / CH3（PD15/PD14） | “tmr2 motor1” | 代码错，注释对；本轮用 TMR2 CH1/CH2 |
| M2 | M2A / M2B | PB11 / PB10 | TMR2_CH4 / CH3 | TMR2_CH1 / CH2（PA0/PA1） | “tmr1 motor2” | 定时器对、通道和引脚错；注释也错；本轮用 TMR2 CH3/CH4 + `TMR2_MUX_10` |
| M3 | M3A / M3B | PD15 / PD14 | TMR4_CH4 / CH3 | TMR1_CH1 / CH2（PE9/PE10） | “tmr4 motor3” | 代码错，注释对；PE10 是 TMR1_CH2C（互补），不是普通 CH2；本轮用 TMR4 CH3/CH4 |
| M4 | M4A / M4B | PE5 / PE6 | TMR9_CH1 / CH2 | TMR9_CH1 / CH2 | “tmr9 motor4” | 一致；本轮相同 |

补充：

1. 原理图上 M1 的 A/B 是 PA0/PA1，M1_C1/C2 才是 PA2/PA3（编码器）。不要把 PA2/PA3 当成 M1 的电机输入。
2. M2 与 M1 共用 TMR2：CH1/CH2 给 M1，CH3/CH4 给 M2。要同时使用 PA0/PA1 和 PB10/PB11，必须打开 `TMR2_MUX_10`。教程 16 的电机片段漏了这一步；教程 17 的编码器片段里有。
3. M3 的 PD14/PD15 需要 `TMR4_MUX`；M4 的 PE5/PE6 需要 `TMR9_MUX`。
4. 教程 16 打开 `TMR1_MUX_11` 并把 M3 指向 TMR1_CH2（PE10）。但该复用表明确写着 PE10 是 `tmr1_ch2c`（互补输出），不是 `tmr1_ch2`；而且原理图上 PE9/PE10 没有接电机。本轮不使用 TMR1。
5. 旧 `openharmony-car` 适配也沿用了“M1=TMR4、M2=TMR2 CH1/2、M3=TMR1、M4=TMR9”的教程逻辑，因此不能把它当作本次映射的依据。

### 1.1 重映射与时钟

| 项目 | 值 | 说明 |
| --- | --- | --- |
| TMR2 重映射 | `TMR2_MUX_10` | CH1 PA0、CH2 PA1、CH3 PB10、CH4 PB11 |
| TMR4 重映射 | `TMR4_MUX` | CH1 PD12、CH2 PD13、CH3 PD14、CH4 PD15 |
| TMR9 重映射 | `TMR9_MUX` | CH1 PE5、CH2 PE6 |
| TMR1 重映射 | 不使用 | 教程中的 `TMR1_MUX_11` 不作为本轮电机映射 |
| 定时器时钟 | 假定 APB1 = 120 MHz | 120 MHz / 2 / 4000 = 15 kHz；若 TMRxCLK = 2×APB1，则实际为 30 kHz，必须用示波器复核 |
| PWM 模式 | PWM mode B + active low | CCR=0 → 引脚整周期低；CCR=x → 高 x 个计数；CCR=4000 → 整周期高 |

`Motor_Log_Config()` 会打印 `crm_clocks_freq_get()` 得到的 sclk/ahb/apb1/apb2、TMR2/4/9 的 PR/DIV、按 APB1 和 2×APB1 两种假设算出的频率，以及每个电机的引脚/通道。实板串口日志应以此为准。

### 1.2 AM2857 真值表与停止语义

原理图 `image8.png`：

| IN_A | IN_B | OUT_A | OUT_B | 模式 |
| --- | --- | --- | --- | --- |
| L | L | Hi-Z | Hi-Z | Stop（滑行） |
| L | H | L | H | Reverse |
| H | L | H | L | Forward |
| H | H | L | L | Brake（刹车） |

本轮的实现：

- `Motor_Set_Pwm(id, +cmd)`：IN_A 输出占空比，IN_B 为低；`-cmd` 反过来。
- `Motor_Stop(0)`：两路都写 0 → 两输入低 → Stop/Hi-Z（滑行）。
- `Motor_Stop(1)`：两路都写 4000 → 两输入高 → Brake。
- `oc_idle_state=FALSE`：定时器输出未使能时引脚为低，初始化阶段是滑行而不是刹车；这是相对教程 `oc_idle_state=TRUE` 的安全改动，仍需实测确认。

### 1.3 其它引脚差异

| 功能 | 原理图 | 课程包 BSP / 教程 | 影响 |
| --- | --- | --- | --- |
| LED | PC1（LED） | task3 使用 PC1；`at32_board_init()` 中 LED/按键初始化已注释 | 不冲突 |
| 蜂鸣器 | BEL = PC2，经 R32 1k 驱动 Q5（SS8050 NPN） | 教程思考题未给引脚 | 候选 PC2，高电平有效；本轮不实现，待确认蜂鸣器类型/极性/电流 |
| 调试串口 | CH340_RX/TX 接 PA9/PA10（USART1） | 课程包 BSP 的 `printf` 走 USART2 PD5/PD6（`USART2_GMUX_0001`） | 串口日志不一定从 CH340 出来；本轮未改 BSP，复现时需注意 |
| 编码器 M1 | PA2/PA3 | USART2 默认也是 PA2/PA3，但 BSP 已重映射到 PD5/PD6 | 软件上不冲突；硬件上以原理图为准 |
| 编码器 M3 | PB13/PB12 | 可能与 SPI2 复用；本产品不启用 SPI2 | 软件上不冲突；外设扩展时需复核 |
| 电机 M3 | PD15/PD14 | 官方 AT-START 板把 PD15 当 LED4；本课程包 `at32_board_init()` 未初始化 LED | 不冲突 |

## 2. 编码器映射：原理图 vs 教程

原理图网络名：

| 电机 | 原理图网络 | A / C1 | B / C2 | EXINT 线 | NVIC IRQ | 教程 17 代码 | 差异结论 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| M1 | M1_C1 / M1_C2 | PA2 | PA3 | EXINT2 | `EXINT2_IRQn`（8） | 教程把 PA2/PA3 计为 `l2`/M2 | 编号错位：原理图 M1，教程 M2 |
| M2 | M2_C1 / M2_C2 | PB0 | PB1 | EXINT0 | `EXINT0_IRQn`（6） | 教程把 PB0/PB1 计为 `l3`/M3 | 编号错位：原理图 M2，教程 M3 |
| M3 | M3_C1 / M3_C2 | PB13 | PB12 | EXINT13 | `EXINT15_10_IRQn`（40） | 教程用 PB14/PB15、EXINT14 | 引脚和中断线都不对 |
| M4 | M4_C1 / M4_C2 | PB9 | PB8 | EXINT9 | `EXINT9_5_IRQn`（23） | 教程用 PB9/PB8、EXINT9 | 一致 |

关键结论：

1. 四路 A 相分别是 PA2、PB0、PB13、PB9；B 相只作电平采样，不占 EXINT。
2. 教程 17 的 `EXINT15_10_IRQHandler` 检查的是 `EXINT_LINE_14`（PB14）；按原理图应检查 `EXINT_LINE_13`（PB13）。本轮改为 line 13。
3. 教程 17 的 `EXINT0_IRQHandler` 对应 PB0/PB1，原理图是 M2；`EXINT2_IRQHandler` 对应 PA2/PA3，原理图是 M1。本轮按原理图把计数下标改为 M2/M1。
4. `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT` 在课程包中为 **0**（`device/soc/artery/at32f4xx/liteos_m/include/target_config.h:57`）。因此本轮使用 **Flash 向量表 + 强符号 `EXINTx_IRQHandler`**，不调用 `LOS_HwiCreate()`。旧 `openharmony-car` 适配针对的是另一个支持包（该值为 1），所以它用 `LOS_HwiCreate()`；不能照搬。
5. 启动文件已经把 EXINT0/2/9_5/15_10 的向量位置留给弱符号；强符号覆盖后，向量表项应指向应用处理函数。`verify_course_firmware.py` 会解析 ELF 的 `.isr_vector` 并核对这四个表项。
6. 四路处理函数都在 `--whole-archive` 链接的静态库里；否则“仅被弱向量引用”的 ISR 对象不会被链接器从归档中取出。
7. NVIC 优先级分组保留 `main()` 的 `NVIC_PRIORITY_GROUP_2`，不按教程改成 GROUP_4；优先级 1/0 在该分组下有效。

## 3. 暂定算法

### 3.1 电机速度命令与死区

公开接口 `Motor_Set_Pwm(motor_id, command)`：

- `command` 范围按 `-4000..+4000` 的“脉冲单位”解释，不是头文件注释里的 `-100..100`。
- 非零命令按 `pulse = command + sign(command) * MOTOR_DEAD_ZONE_PULSE` 抬升，再饱和到 `±4000`。
- 例子：`0→0`、`1→2001`、`1000→3000`、`2000→4000`、`4000→4000`。
- 这是对教程缺失的 `Motor_Ignore_Dead_Zone()` 的**暂定解释**：它把 0..2000 的命令映射到约 50%..100% 的高电平占空比。非零第一步就接近 50%，可能过强；必须架空、限流、从最低可动值开始实测。
- `Motor_Set_Pulse()` 是绕过死区的原始脉冲接口（-4000..4000），只用于编码器台架的低占空比测试。

### 3.2 演示序列

- M1/M2 用 `+command`，M3/M4 用 `-command`。
- `command` 从 0 每次 +1，到 2000 后回 0；每步 50 ms（约 100 s 一个完整斜坡）。
- 50 ms 通过 `osKernelGetTickFreq()` 换算成 tick，日志同时打印实际经过的 tick 数。
- 线程创建失败时调用 `Motor_Stop(1)` 刹车；初始化失败时不创建线程。
- 方向符号、M1/M2 与 M3/M4 的“正转”定义均未实测；如果轮向相反，交换对应电机的 IN_A/IN_B 或取反命令。

### 3.3 编码器解码

- 只对 A 相双边沿触发 EXINT；在 ISR 中读 B 相。
- 采用教程约定：`A == B → +1`，`A != B → -1`。即 A 的每个周期计 2 次。
- `g_encoder_sign[4]` 是每轮标定旋钮，默认全 `+1`；实测正转方向不对时把对应项改成 `-1`，不要在速度公式里偷偷取反。
- 计数使用 `int32_t`，不是教程的 `int16_t`。1 秒内即使达到编码器 100 kHz 上限也只有 100000 个计数，远小于 `INT32_MAX`。
- 读取和清零在 `LOS_IntLock()` / `LOS_IntRestore()` 的短临界区内完成；`printf`、浮点/定点换算都在临界区外。
- 只在 A 相双边沿读 B；高速时 B 可能在读之前已变化，这是教程 2 倍频方案的固有窗口。若实板高速方向误判，应改为 A/B 双相 4 倍频或定时器编码器模式。
- 历史计数不累加到 64 位；每个采样周期只保留 32 位增量。这样既满足“足够位宽”，也避免长时间运行后的累计溢出。

### 3.4 每圈计数与速度

编码器数据表：基础脉冲 11 PPR（电机轴每圈 A 相 11 个脉冲），减速比 56。

- A 相双边沿：每个 A 周期 2 个计数 → 每输出轴圈 `56 × 11 × 2 = 1232`。
- 教程示例用 `1963 / (56*11) = 3 r/s`，分母 616 只含单边沿；但教程 ISR 又对 A 相双边沿计数，二者口径矛盾。按 1232 计算，1963 个计数约为 1.59 r/s。
- 本轮统一使用 1232，并在日志中打印 `counts/rev=1232`。如果实板标定不同，修改 `ENCODER_COUNTS_PER_OUTPUT_REV` 并记录，不要保留双重语义。
- 速度计算：
  `milli_rps = delta × tick_hz × 1000 / (1232 × elapsed_ticks)`
  中间用 `int64_t`，输出 `1/1000 r/s` 的整数，避免低转速被整数除法截断为 0。
- 采样周期用实际 tick 差，不假定 1000 ms；`elapsed_ticks == 0` 时跳过本次换算并打印 invalid。
- 默认 `COURSE_ENCODER_DRIVE_PULSE=0`：电机滑行，车轮可手动转动；这是交付固件的安全默认值。需要台架驱动时把该宏改成 400（10% 原始占空比）等小值，并确认车轮架空、限流、可立即断电。

### 3.5 蜂鸣器思考题

- 原理图候选：`BEL = PC2`，经 R32 1k 接 Q5（SS8050 NPN）基极，Q5 集电极接蜂鸣器/二极管，发射极接地；看起来高电平驱动。
- 但蜂鸣器是有源还是无源、额定电压/电流、PC2 是否与其他功能复用、软件 PWM 频率范围都未确认。
- 本轮**没有实现**蜂鸣器代码，也没有在固件里驱动 PC2。满足“引脚未确认前不实现”的门禁。
- 后续确认后再用软件定时翻转 PC2 产生音阶；与电机/编码器实验分开验证。

## 4. 实板前必须逐项确认

1. 完整 MCU 型号、Flash 容量、选项字节；原理图写 AT32F403A-LQFP100，但完整后缀未读回。
2. 可恢复的原固件备份和回读校验；目前只有旧 `car_motor.bin`/`car_encoder.bin` 等历史编译产物，不是从实板读出的原固件。
3. 用万用表/示波器核对 M1..M4 的 A/B 网络、TMR 通道、AM2857 IN_A/IN_B 极性。
4. 核对 TMRxCLK 到底是 120 MHz 还是 240 MHz（PWM 15 kHz vs 30 kHz）。
5. 编码器 A/B 相序、每轮符号、1232 还是其它标定值；先手转车轮看计数，再低占空比驱动。
6. 串口日志实际从 PD5/PD6（USART2）还是 PA9/PA10（USART1/CH340）输出。
7. 架空四轮、电源限流、独立停止/断电通路；先验证停止和刹车，再谈闭环或落地。
8. 任何烧录/擦除/解保护/复位都必须先满足以上门禁；本轮全部未执行。
