# 提案：任务 4 电机转动与编码器测速（事后归类）

## 为什么

课程任务 16/17 要求完成四路直流电机 PWM、方向/停止控制和编码器测速。实际工作已经完成课程附件上的电机/编码器独立产品构建、堆修复、USART1 日志迁移和 OEN 阻断修复；`course_motor_run.bin` 与 `course_encoder_run.bin` 也已实际烧录运行并抓到串口。但四轮中有一轮停转，编码器只有第二通道明确响应。2026-12-22 对可工作 `iCar.bin` 的 GPIO/IOMUX/PWM 通道静态分析确认：旧源码按原理图把 PB10/PB11 误作 M2（TMR2 CH3/CH4）并漏掉 TMR1 CH2C/CH1（PE9/PE10），这正是单轮停转和车头大灯误闪的引脚根因；`src-course` 源码与文档已按 iCar 实车通道修正，修正后重新构建和实板逐轮复核仍待完成。M2/M3 的 A/B 方向问题仍待实板标定。

本 change 是 **2026-12-08 事后补记**：原始工作先有实现与运行，后补记录；旧 proposal 中“未烧录、hardware_tested=false”的状态已被实际运行推翻，本次按真实结果修正，同时保留未解决问题。

## 变更内容

- 记录 base、heapfix、serial、run 四轮构建与静态检查；运行镜像为 `course_motor_run.bin`、`course_encoder_run.bin`。
- 记录 OEN 预检是本次额外加入的错误阻断：对通用 TMR2/4/9 读 `BRK.OEN` 导致 `motor_init NG`；课程 PDF 也对这些定时器调用 `tmr_output_enable`。现已删除该调用/回读，改用 CCTRL 有效通道使能位校验。
- 记录堆修复：固定 200 KiB 堆改为 `__heap_end - __heap_start`，run 版堆终点均在 `__heap_end` 内。
- 记录串口：USART1 PA9 TX / PA10 输入、115200 8N1、轮询、无 DMA；run 版有实际会话。
- 记录实板：电机命令 100..500 在跑，用户观察三轮转、一轮停；编码器手转停轮返回 `rps_milli=0,-193,0,0`，即第二通道响应。
- 2026-12-22 引脚修正：按 `iCar.bin` 静态分析把四路电机通道改为 TMR4/PD14–15（id0）、TMR9/PE5–6（id1）、TMR2/PA0–1（id2）、TMR1/PE9–10 CH2C/CH1（id3）；PB10/PB11 移出电机映射（GPIO/车头大灯线索）；仅 TMR1 使用主输出 OEN，TMR2/4/9 使用 CCTRL 通道使能位校验。
- 保留未决项：修正源码的重新构建与实板逐轮验证、M2/M3 A/B 反向、其余编码器通道、1232 计数/圈标定、PWM 实际频率、完整型号/备份/持续稳定性。

## 能力

### 新增能力

- `course-task4-motor-control`：规定任务 16 的四路电机映射、PWM/方向/停止、OEN 校验修正、堆与串口、实板运行边界和未决根因。
- `course-task4-encoder-measurement`：规定任务 17 的四路 AB 相、EXINT/IRQ、计数临界区、1232 计数/圈、实际 tick 速度、实板部分响应和未决标定。

### 修改能力

- 无。

## 影响

- 记录位于 `openspec/changes/complete-task4-motor-encoder/`。
- `exp_2/task4/` 历史 BIN、日志和 `runfix`/`serialfix`/`heapfix` 证据保持原样；`src-course` 电机源码、`PIN_MAPPING_AND_ALGORITHM.md` 与相关报告按 2026-12-22 引脚修正更新（未重编、未烧录）。
- 后续工作：按修正后的 iCar 通道重编并逐轮实板复核，修正 M2/M3 方向并完成四通道标定。
