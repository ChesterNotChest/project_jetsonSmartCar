# 设计：任务 4 电机/编码器的事后证据链

## 背景

见 `proposal.md`。本设计解释已经完成的任务 4 工作，并记录 run 镜像下四轮/四通道的实际完成度。

关键事实：

- 课程附件 `vendor/device` 为源码基线；电机/编码器产品分别链接 `motor_ctrl`、`motor_demo`、`bsp_encoder`、`encoder_demo`，并用 `--whole-archive` 保留入口和强符号 ISR。
- 构建经历四轮：base、heapfix、serial、run。前几轮的问题分别是固定 200 KiB 堆越界、USART2 日志不可从 CH340 观察、TMR2/4/9 OEN 预检误阻断。
- run 版 `course_motor_run.bin` 151,404 B，SHA-256 `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d`；`course_encoder_run.bin` 154,276 B，SHA-256 `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1`。
- 两个 run 镜像均实际运行并抓到串口；电机会话 `20261208_161243_COM9`，编码器会话 `20261208_161632_COM9`。
- 用户观察：四轮中三轮转、一轮停。
- 编码器手转停轮：`raw=0,-239,0,0`、`rps_milli=0,-193,0,0`（08:19:34.842），第二通道响应；其余通道多为 0。
- OEN 预检错误：`motor_verify_timer()` 读 TMR2/4/9 的 `BRK.OEN`（+0x44 bit15），通用定时器该位为 0，`motor_init()` 必然返回 NG。课程 PDF 也对 TMR2/4/9 调用 `tmr_output_enable()`；我们额外加入的 OEN 回读才是阻断根因。
- 修复后 `motor_verify_timer()` 改读 CCTRL（+0x20）通道使能位，TMR2 `0x1111`、TMR4 `0x1100`、TMR9 `0x0011`；`tmr_output_enable` 符号不再存在。
- run 版堆：`__heap_start..__heap_end`，不再出现固定 204800；电机 83,720 B、编码器 83,704 B。
- 串口：USART1 PA9 TX / PA10 输入，115200 8N1，轮询，无 DMA。
- 2026-12-22 iCar 引脚修正：可工作 `iCar.bin` 的四路电机通道为 TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1/PE9–10（CH2C/CH1）；PB10/PB11 为普通 GPIO（车头大灯线索）。旧源码将 PB10/PB11 当作 M2 PWM 且未使用 TMR1，已按 iCar 通道修正源码和文档；旧 BIN 保留为历史，修正后未重编/未实板复核。

## 目标与非目标

**目标：**

- 记录四轮构建、堆修复、USART1 迁移、OEN 修复和 run 静态检查。
- 把“串口有命令/有第二通道计数”和“四轮/四通道全部正常”分开。
- 记录 2026-12-22 iCar 通道分析定位的引脚根因（旧 PB10/PB11 映射错误），保留修正后重编与实板逐轮复核未完成。

**非目标：**

- 2026-12-22 只做引脚映射/OEN 规则与配套文档的源码级修正；不重新编译、不烧录、不打开 COM。
- 三轮转动记为部分通过；四轮状态仍待排查。
- 第二通道响应只覆盖该通道；四通道标定未完成。
- 2026-12-22 已由 iCar 通道分析定位旧引脚映射根因；修正源码的重编、逐轮实板复核、接线/驱动/电源/机械记录仍待完成。

## 决策

### 决策 1：以 iCar 实车通道为准（2026-12-22 修正，取代原理图假设）

| 逻辑编号 | iCar 编号 | 正/负脉冲 CCR（引脚） | TMR/通道与复用 |
| --- | --- | --- | --- |
| M1 | id0 | TMR4 CCR4/CCR3 → PD15/PD14 | TMR4 CH4/CH3；`TMR4_MUX` |
| M2 | id1 | TMR9 CCR1/CCR2 → PE5/PE6 | TMR9 CH1/CH2；`TMR9_MUX` |
| M3 | id2 | TMR2 CCR2/CCR1 → PA1/PA0 | TMR2 CH2/CH1；默认映射，不启用 `TMR2_MUX_10` |
| M4 | id3 | TMR1 CCR2(CH2C)/CCR1 → PE10/PE9 | TMR1 CH2C/CH1；`TMR1_MUX_11` + TMR1 主输出 OEN |

可工作 `iCar.bin` 的 MMIO 证据：GPIOA PA0/PA1、GPIOD PD14/PD15、GPIOE PE5/PE6 与 PE9/PE10 复用；IOMUX 启用 `TMR1_MUX_11` + `TMR4_MUX` 与 `TMR9_MUX`，不启用 `TMR2_MUX_10`。PB10/PB11 被配置成普通 GPIO 并成组翻转，是车头大灯线索，不是电机 PWM；旧综合固件 FR→M2→PB10/PB11 实测闪大灯。原原理图把 M2 标为 PB10/PB11、并声称不使用 TMR1，与 iCar 实车固件冲突；该冲突和教程差异保留在 `PIN_MAPPING_AND_ALGORITHM.md` 中作为来源记录，不再作为实现依据。

### 决策 2：OEN 只用于 TMR1，TMR2/4/9 使用 CCTRL 通道使能位

TMR1 是高级定时器：配置 `TMR1_MUX_11`、CH1 与 CH2C，CCTRL 为 `0x41`（C1EN|C2CEN），并启用主输出 OEN。TMR2/4/9 是通用定时器：只按 CCTRL 通道使能位校验（TMR2 `0x11`、TMR4 `0x1100`、TMR9 `0x11`），不得读取或调用 `BRK.OEN`/`tmr_output_enable()`。旧 run 镜像曾对 TMR2/4/9 检查 `BRK.OEN` 导致 `motor_init NG`；该历史阻断记录与旧 `verify_*_run.json`（旧映射）保留为历史证据，不再代表修正后源码。

### 决策 3：堆修复是 run 镜像能运行的前提

课程包固定 `LOSCFG_SYS_HEAP_SIZE=200*1024` 会从 `__heap_start` 起越过 `__heap_end`、`__stack_limit` 和 96 KiB RAM 顶端。run 镜像统一改为：

```c
#define LOSCFG_SYS_HEAP_SIZE ((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))
```

静态复核：电机堆 83,720 B、编码器 83,704 B，堆终点均为 `0x20016000`；反汇编中不再有固定 204800 常量。基础/`serial` 镜像保留为历史迭代，不作为最终运行镜像。

### 决策 4：串口迁移到 USART1 只解决“能看日志”，不解决机械问题

课程 BSP 默认 `printf` 走 USART2 PD5/PD6；CH340 接 USART1 PA9/PA10。serialfix/runfix 把日志迁到 USART1 PA9 TX，PA10 保持输入并关闭接收器，115200 8N1。这样 run 镜像的日志可从 CH340 观察；但串口只证明软件在跑，不证明电机/编码器机械与接线正确。

### 决策 5：编码器计数与速度按 1232、32 位、真实 tick 记录

- 四路 A 相：PA2（M1/EXINT2）、PB0（M2/EXINT0）、PB13（M3/EXINT13）、PB9（M4/EXINT9）。
- A 相双边沿，ISR 读 B 相；`A==B → +1`、`A!=B → -1`。
- 计数用 `int32_t`，读清零在 `LOS_IntLock/LOS_IntRestore` 短临界区。
- 每输出轴圈 `56 × 11 × 2 = 1232`；速度用实际 tick 差和 `int64_t` 中间值，输出 1/1000 r/s。
- 默认 `COURSE_ENCODER_DRIVE_PULSE=0`，电机滑行，便于手转轮观察。

### 决策 6：实板结论按“部分通过”记录

可以写：

- run 镜像已烧录运行；
- 电机命令 100..500 每步约 50 tick；
- 用户观察三轮转、一轮停；
- 编码器第二通道在手动转动时返回非零 `rps_milli`，包括 `0,-193,0,0`。

未通过/未验证：

- 四轮中一轮停转（历史 run 镜像；2026-12-22 已定位为引脚映射错误）；
- 四通道中仅第二通道有明确响应；
- 旧映射下停转根因未定位，2026-12-22 由 iCar 分析定位；
- 旧软件状态：三轮转动、一路停转；修正源码需重编后逐轮实板确认；
- 1232 计数/圈、方向、PWM 频率、持续稳定性未验收。

### 决策 7：证据分类与产物保留

- 构建/静态：`COURSE_TASK4_REPORT.md`、`REPORT_CORRECTIONS.md`、`RUN_FIX_REPORT.md`、`verify_*_run.json`。
- 串口：只保留会话 ID 和短摘要。
- 用户实板：三轮/一轮停、M2/M3 A/B 反向。
- 未决：修正源码重编与实板复核、其余通道、桥接/接线、型号/备份、持续稳定性。
- 不覆盖 base/heapfix/serial/run 任何 BIN；反汇编/符号仅作内部核对，不进入公开链接。

## 风险与取舍

- 三轮转、一轮停 → 四轮状态记为部分通过；逐轮查电源、驱动、PWM、接线、编码器/电机机械。
- M2/M3 A/B 反向 → 会改变方向判断；先标定相序/符号，再谈闭环。
- 编码器只有第二通道 → 其余通道可能是接线、EXINT、GPIO 或 ISR 问题；先查接线/中断，再评估软件符号修正。
- 1232 计数/圈是推导值 → 必须用手转多圈或示波器标定；616/1232 的口径矛盾需要实测解释。
- 串口日志丰富 → 打印本身可能影响实时性；持续运行/高负载未验证。
- 完整型号/备份缺失 → 烧录门禁仍不完整，恢复条件不成立。

## 迁移与回退

本 change 不迁移代码。若记录有误，只回退 `openspec/changes/complete-task4-motor-encoder/` 下的文档。实板回退受完整型号/原固件备份缺失限制，当前恢复条件不成立。run 镜像的历史镜像堆/OEN 状态不同，恢复需单独评估。

## 开放问题

- 停转轮根因已在 2026-12-22 由 iCar 通道分析定位为旧引脚映射错误（PB10/PB11 误作 M2 PWM、漏 TMR1/PE9/PE10）；修正源码的重新构建与逐轮实板确认仍待完成。
- M2/M3 的 A/B 反向是否只影响方向，还是也影响某一通道的计数？需要逐轮手转确认。
- 其余三个编码器通道为何多为 0？需要检查 PA2/PB13/PB9、EXINT 配置和接线。
- 1232 计数/圈是否与实际减速比/双边沿一致？需要实测标定。
