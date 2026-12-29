# 课程能力与证据入口

基础设施阶段署名 **yggdts**，综合集成由 **chester** 接续维护；分项来源与原始提交见 [贡献记录](contributions.md)。

相对链接均指向仓库现有文件。综合项目从这些源码和修正中提取能力，形成 `route_car` 单一产品。

| 能力 | 复用入口 | 已有记录 / 集成任务 |
| --- | --- | --- |
| 课程板级适配 | [task2 说明](../../exp_2/task2/01.OpenHarmony基础-轻量系统编译与烧录.md)、本地课程附件 `exp_2/task2/附件/vendor`、`device` | OpenHarmony 4.1 / LiteOS-M、ARM GCC 10.3-2021.10；完整源码和附件通过路径参数定位 |
| 隔离构建 | [task6 准备脚本](../../exp_3/task6/scripts/01_prepare_workspace.sh)、[task8 准备脚本](../../exp_3/task8/course_build/scripts/01_prepare_tree.sh) | 新建隔离树，记录输入 hash、工具版本和补丁顺序 |
| 堆边界 | [task4 heapfix](../../exp_2/task4/heapfix/target_config_heapfix.patch)、[task6 平台修正](../../exp_3/task6/scripts/02_apply_platform_fixes.py) | 链接符号 `__heap_start/__heap_end`；核对集成后的 MAP、栈和 RAM 余量 |
| USART1 | [task4 串口补丁](../../exp_2/task4/serialfix/usart1_log_path.patch) | 115200 8N1 日志已使用；综合版开启 RX、有界收发和缩短关中断区间 |
| 电机 PWM | [motor.c](../../exp_2/task4/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c)、[runfix](../../exp_2/task4/runfix/motor_oen_fix.patch)、`下位机刷机/iCar.bin` Unicorn MMIO 分析 | 按 iCar id0..id3 修正为 TMR4/9/2/1：TMR1 为高级定时器需 OEN，TMR2/4/9 仅校验 CCTRL；不再占用 PB10/PB11 或启用 `TMR2_MUX_10` |
| 编码器 | [bsp_encoder.c](../../exp_2/task4/src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.c)、[encoder_demo.c](../../exp_2/task4/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo.c) | 四路 EXINT、带符号增量、短临界区读清；已有第二通道手转响应，四轮独立标定 |
| 引脚 / 算法 | [映射记录](../../exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md)、[OEN 修正](../../exp_2/task4/runfix/RUN_FIX_REPORT.md)、`iCar.bin` MMIO 分析 | 课程旧映射的 PB10/PB11/TMR2_MUX_10 与实车不符，路由固件按 iCar id 顺序使用 TMR4/9/2/1；M2/M3 编码器 A/B 与课程顺序仍存在差异，FL/FR/RL/RR 和麦轮安装方向实板确认 |
| 共享 ADC | [sensor_adc.c](../../exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/sensor_adc/sensor_adc.c) | 统一 ADC2 互斥、通道切换、超时和错误释放 |
| MQ-2 | [gas/main.c](../../exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/gas/main.c) | PA4/ADC2_IN4，用户确认采集；记录 ADC 与满量程比例 |
| PM2.5 | [PM25/main.c](../../exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/PM25/main.c) | PA6/ADC2_IN6、PC8 脉冲；用户确认采集，集成后量测时序 |
| RTOS | [task8 源码](../../exp_3/task8/src/vendor/hihope/HIHOPE-HH-SLHSP104/demo/)、[固件观察](../../exp_3/task8/firmware/README.md) | 启动建立线程/锁/队列并持续复用，针对 `OsMemFree check error` 路径验证稳定性 |

## 资源表初值

| 资源 | 规划用途 | 核对重点 |
| --- | --- | --- |
| TMR4 CH3/4 PD14/PD15 | M1/iCar id0 PWM | TMR4_MUX、CCTRL 掩码 `0x3300`、A/B 顺序与方向符号 |
| TMR9 CH1/2 PE5/PE6 | M2/iCar id1 PWM | TMR9_MUX、CCTRL 掩码 `0x0033` |
| TMR2 CH1/2 PA0/PA1 | M3/iCar id2 PWM | 默认 TMR2 映射，不使用 `TMR2_MUX_10`，CCTRL 掩码 `0x0033` |
| TMR1 CH1/CH2C PE9/PE10 | M4/iCar id3 PWM | TMR1_MUX_11、CH1 主输出 + CH2C 互补 PE10、主输出 OEN、CCTRL 掩码 `0x00C3` |
| PB14/PB15、PB8/PB9、PA2/PA3、PB0/PB1 | M1/id0–M4/id3 编码器 | EXINT14/8/2/0（共享 EXINT15_10 仅处理 line14、EXINT9_5 仅处理 line8），按 iCar.bin id0..id3 通道对修正，向量强符号 |
| USART1 PA9/PA10 | CH340 双向命令与结果 | RX、溢出恢复、DTR/RTS 与复位线路 |
| ADC2 CH4/CH6、PC8 | MQ-2 / PM2.5 | 互斥、脉冲定时器资源、转换上限 |
| SysTick / LiteOS tick | 调度与单调时间 | tick 频率、毫秒换算、回绕 |
| PC1 | 状态 LED | 运行状态反馈 |

PM2.5 脉冲初选 TMR3 内部 1 MHz 计数，由 01 核对适配代码占用和 IRQ 分配后登记资源表。完整 MCU 后缀、可用内存、PWM 时钟和麦轮几何参数在实板测量表记录。

## 集成证据

[仓库工作状态](../../openspec/WORK_STATUS.md) 汇总后续实板观察；各独立修复报告保留当时执行情况。综合项目采用单入口、单套板初始化、单份中断与堆配置，把驱动源码接入同一产品。

光照当前存在满量程问题；BME280 连续采集与 I2C 尾序列待复核。基础采样选用 MQ-2 与 PM2.5。`task8_chassis` 演示通过软件变量模拟底盘状态，综合运动执行接入 task4 PWM 和编码器驱动。
