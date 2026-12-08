# 提案：任务 4 电机转动与编码器测速（事后归类）

## 为什么

课程任务 16/17 要求完成四路直流电机 PWM、方向/停止控制和编码器测速。实际工作已经完成课程附件上的电机/编码器独立产品构建、堆修复、USART1 日志迁移和 OEN 阻断修复；`course_motor_run.bin` 与 `course_encoder_run.bin` 也已实际烧录运行并抓到串口。但四轮中有一轮停转，编码器只有第二通道明确响应，停转根因和 M2/M3 的 A/B 方向问题仍未解决。

本 change 是 **2026-12-08 事后补记**：原始工作先有实现与运行，后补记录；旧 proposal 中“未烧录、hardware_tested=false”的状态已被实际运行推翻，本次按真实结果修正，同时保留未解决问题。

## 变更内容

- 记录 base、heapfix、serial、run 四轮构建与静态检查；运行镜像为 `course_motor_run.bin`、`course_encoder_run.bin`。
- 记录 OEN 预检是本次额外加入的错误阻断：对通用 TMR2/4/9 读 `BRK.OEN` 导致 `motor_init NG`；课程 PDF 也对这些定时器调用 `tmr_output_enable`。现已删除该调用/回读，改用 CCTRL 有效通道使能位校验。
- 记录堆修复：固定 200 KiB 堆改为 `__heap_end - __heap_start`，run 版堆终点均在 `__heap_end` 内。
- 记录串口：USART1 PA9 TX / PA10 输入、115200 8N1、轮询、无 DMA；run 版有实际会话。
- 记录实板：电机命令 100..500 在跑，用户观察三轮转、一轮停；编码器手转停轮返回 `rps_milli=0,-193,0,0`，即第二通道响应。
- 保留未决项：停转根因、M2/M3 A/B 反向、其余编码器通道、1232 计数/圈标定、PWM 实际频率、完整型号/备份/持续稳定性。

## 能力

### 新增能力

- `course-task4-motor-control`：规定任务 16 的四路电机映射、PWM/方向/停止、OEN 校验修正、堆与串口、实板运行边界和未决根因。
- `course-task4-encoder-measurement`：规定任务 17 的四路 AB 相、EXINT/IRQ、计数临界区、1232 计数/圈、实际 tick 速度、实板部分响应和未决标定。

### 修改能力

- 无。

## 影响

- 记录位于 `openspec/changes/complete-task4-motor-encoder/`。
- `exp_2/task4/` 的源码、固件、日志和 `runfix`/`serialfix`/`heapfix` 证据保持原样。
- 后续工作：逐轮排查停转原因，修正 M2/M3 方向并完成四通道标定。
