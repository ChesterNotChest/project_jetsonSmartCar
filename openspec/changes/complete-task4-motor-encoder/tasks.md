# Tasks

> 本清单是 2026-12-08 事后回填。已勾选项表示**真实发生并有文件/串口/用户事实支撑**，不是“原计划已完成”。

## 1. 输入与源码

- [x] 1.1 以课程附件 `vendor/device` 为基线，确认 798 个文件；验证方式：`COURSE_TASK4_REPORT.md` 与附件清单
- [x] 1.2 建立 `src-course` 覆盖层：`demo/motor`、`demo/encoder`、`bsp_encoder`、`vendor/task4/course_motor|course_encoder`；验证方式：源码目录存在且 `prepare_workspace.sh` 可用
- [x] 1.3 记录原理图 M1..M4、编码器 A/B/EXINT/IRQ 映射，以及教程 M1/M2/M3 错位；验证方式：`PIN_MAPPING_AND_ALGORITHM.md`
- [x] 1.4 确认 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0`，使用 Flash 向量 + 强符号 ISR；验证方式：`target_config.h`、ELF 向量表解析
- [x] 1.5 不使用旧 `car_motor.bin`/`car_encoder.bin` 作为本次构建输入；验证方式：旧 BIN 保留但未覆盖

## 2. 构建迭代

- [x] 2.1 构建 base `course_motor`/`course_encoder`，记录退出码 0 与产物；验证方式：`COURSE_TASK4_REPORT.md` 与 `firmware/manifest.json`
- [x] 2.2 审计并修复固定 200 KiB 堆，生成 heapfix 版本；验证方式：`heapfix/apply_heapfix.py`、`heapfix_verification.json`
- [x] 2.3 把日志迁到 USART1 PA9/PA10，生成 serial 版本；验证方式：`serialfix/SERIAL_FIX_REPORT.md`
- [x] 2.4 删除 TMR2/4/9 的 `tmr_output_enable()` 与 `BRK.OEN` 校验，改用 CCTRL，生成 run 版本；验证方式：`runfix/RUN_FIX_REPORT.md`、`runfix/motor_oen_fix.patch`
- [x] 2.5 归档 `course_motor_run.bin` 151,404 B / SHA-256 `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d`；验证方式：`Get-FileHash`
- [x] 2.6 归档 `course_encoder_run.bin` 154,276 B / SHA-256 `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1`；验证方式：`Get-FileHash`
- [x] 2.7 保留 base/heapfix/serial/run 全部 BIN 与 ELF/HEX/MAP，不覆盖；验证方式：`firmware/manifest.json` 与 `firmware/SHA256SUMS`

## 3. 静态检查

- [x] 3.1 检查 BIN 非空、ELF ARM、硬浮点 ABI、初始 SP `0x20018000`、复位向量 Thumb；验证方式：`verify_motor_run.json`、`verify_encoder_run.json`
- [x] 3.2 检查 `LOS_KernelInit`、`LOS_Start`、`OHOS_SystemInit`、`MotorEntry`/`EncoderEntry`、线程符号；验证方式：ELF 符号与 initcall 表
- [x] 3.3 检查电机镜像不含编码器强符号，编码器镜像四路 EXINT 向量均为强符号；验证方式：向量表解析与 `nm`
- [x] 3.4 检查 run 版 `motor_verify_timer` 读 CCTRL、无 `tmr_output_enable`、无 `BRK.OEN`；验证方式：`runfix/verify_*_run.json` 与反汇编
- [x] 3.5 检查 run 版堆为 `__heap_end - __heap_start`，无固定 204800；验证方式：反汇编/符号
- [x] 3.6 检查 USART1 PA9 TX / PA10 输入、115200 8N1、无 DMA；验证方式：`uart_print_init`/`fputc` 反汇编与串口摘要

## 4. 实板运行

- [x] 4.1 烧录并运行 `course_motor_run.bin`；验证方式：用户确认 + 会话 `20261208_161243_COM9`
- [x] 4.2 记录电机命令 `cmd=100..500`、每步约 50 tick；验证方式：`[MOTOR] cmd=... elapsed_ticks=50`
- [x] 4.3 记录用户观察“三轮转、一轮停”；验证方式：用户实板观察（不是串口日志）
- [x] 4.4 烧录并运行 `course_encoder_run.bin`；验证方式：用户确认 + 会话 `20261208_161632_COM9`
- [x] 4.5 记录手转停轮得到 `rps_milli=0,-193,0,0`（08:19:34.842）；验证方式：Agent Log CLI 会话
- [x] 4.6 记录编码器第二通道有响应、其余通道多为 0；验证方式：同会话 `raw/rps_milli` 序列
- [x] 4.7 区分历史 OEN NG 会话与 run 版行为；验证方式：`20261208_160257_COM9` 只作历史阻断证据
- [ ] 4.8 定位停转轮根因（电源/驱动/PWM/接线/机械/电机）；验证方式：逐轮测量与替换实验（2026-12-22 iCar 分析已定位引脚映射线索：PB10/PB11 误作 M2 PWM、缺 TMR1/PE9/PE10；见第 7 节，修正后实板逐轮复核仍未完成）
- [ ] 4.9 逐轮确认 M1..M4 的 A/B 相序与方向，修正 M2/M3 反向；验证方式：手转计数符号 + 低速驱动观察
- [ ] 4.10 让 M1/M3/M4 编码器通道也产生可解释计数；验证方式：四通道手转/驱动均有 `raw/rps_milli` 响应
- [ ] 4.11 标定每圈 1232 计数、实际 PWM 频率（15/30 kHz）、死区/饱和/刹车；验证方式：示波器/多圈手转/台架记录
- [ ] 4.12 完成架空低速、限流、可立即断电的持续运行测试；验证方式：连续运行日志与温升/电流记录

## 5. 硬件门禁与恢复

- [ ] 5.1 读取完整 MCU 型号、Flash/RAM 容量和选项字节；验证方式：芯片印字/Bootloader ID/选项字节记录
- [ ] 5.2 建立可恢复原固件备份并回读校验；验证方式：`backups/YYYY-MM-DD/...` 下固件、SHA-256、回读记录
- [ ] 5.3 确认 PA2/PA3 与 USART2 默认复用、M3 PB13/PB12 与 SPI2 复用等不会在实际底板冲突；验证方式：原理图/丝印/测量
- [ ] 5.4 若停转导致过流/过热，立即断电并保留现场；验证方式：异常记录、断电记录、后续不再盲目上电

## 6. 记录与集成

- [x] 6.1 更新 proposal/design，记录 run 镜像实板运行与部分通过；验证方式：本目录文档
- [x] 6.2 在 `WORK_STATUS.md` 中按任务链接源码、固件、验证与待办；验证方式：task4 小节四类链接齐全
- [x] 6.3 保留串口短摘要；验证方式：`evidence.md`
- [x] 6.4 运行 `openspec validate complete-task4-motor-encoder --strict` 并通过；验证方式：退出码 0、无错误（2026-12-08 已通过）
## Workflow follow-up

- 修正源码重编与实板逐轮复核、四通道标定和方向问题解决前，task4 保持“部分完成”。
- “三轮转一轮停”和“第二通道响应”的事实保留。

## 7. 2026-12-22 iCar 引脚修正

- [x] 7.1 依据可工作 `iCar.bin` 的 GPIO/IOMUX 与 CCR 路由分析，确认四路电机通道为 TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1 CH2C/CH1 PE10–PE9，并确认 PB10/PB11 不是电机 PWM（普通 GPIO/车头大灯线索）；验证方式：`PIN_MAPPING_AND_ALGORITHM.md`、`src-course/motor.c` 与 iCar 通道表逐项核对
- [x] 7.2 修正 `exp_2/task4/src-course` 电机源码：移除 PB10/PB11 + `TMR2_MUX_10` 映射，加入 TMR1 CH2C/CH1 + `TMR1_MUX_11`，仅 TMR1 使用主输出 OEN（CCTRL 0x41），TMR2/4/9 以 CCTRL 0x11/0x1100/0x11 校验且不调用 `tmr_output_enable`；验证方式：`motor.c`/`motor.h` 静态检查与 ARM GCC 语法检查
- [x] 7.3 同步历史副本 `src-motor`、`src-encoder`、`openharmony-car` 的引脚/OEN 一致性修改，并更新 `PIN_MAPPING_AND_ALGORITHM.md`、`COURSE_TASK4_REPORT.md`、`REPORT_CORRECTIONS.md`、`firmware/README.md`、`runfix/RUN_FIX_REPORT.md`；验证方式：源码/文档对照检查
- [ ] 7.4 用修正后的 `src-course` 重新构建 `course_motor`/`course_encoder` 镜像并更新 BIN/ELF/HEX/MAP、manifest、SHA256 与 run 静态校验；验证方式：新构建退出码 0、新哈希和实板门禁记录
- [ ] 7.5 实板架空逐轮验证修正后四轮均转动、PB10/PB11 不再被当作电机通道（大灯不随 FR 测试闪烁），并复核编码器通道/方向；验证方式：逐轮低速测试与串口记录
