# 工作状态总览（事后归类）

> 2026-12-08 事后归类：按真实构建、用户实板现象和串口会话整理；本文只记录已保存证据。2026-12-22 增补 task4 iCar 引脚修正（源码/文档静态更新，未重编/未烧录）。

## 0. 状态标记

| 标记 | 含义 |
| --- | --- |
| `构建/静态` | 主机侧编译、链接、反汇编、符号/向量/哈希检查；实板状态另列。 |
| `用户实板` | 用户明确反馈的烧录、观察或操作现象。 |
| `串口实测` | 通过 Agent Log CLI 读取既有会话得到的事实。 |
| `未解决` | 已观察到的异常，根因未定位或修复未验证。 |
| `未验证` | 没有构建、烧录、串口或测量证据。 |

## 1. 总表

| 任务 | OpenSpec 记录 | 构建/静态 | 用户实板/串口 | 未解决/未验证 | 结论 |
| --- | --- | --- | --- | --- | --- |
| task2 OpenHarmony 构建与烧录 | [complete-task2-openharmony-build-flash](changes/complete-task2-openharmony-build-flash/proposal.md) | 课程附件 `HIHOPE-HH-SLHSP104` 固件已生成；工具链与官方产品构建有记录 | 用户已烧录，从观察孔看到 LED 频闪 | 完整构建日志、串口日志、完整 MCU 型号/Flash 容量/原固件备份未确认 | 课程现象已发生，验收材料不完整 |
| task3 PC1 LED 控制 | [complete-task3-led-control](changes/complete-task3-led-control/proposal.md) | 课程 LED 835/835、18/18；堆修复版已构建并复核边界 | 用户已烧 `car_led` 成功 | 课程 LED 各版本是否烧录/500 ms 实测、USART2→CH340 串口路径未确认 | 部分完成；课程 LED 实板验收未完成 |
| task4 电机与编码器 | [complete-task4-motor-encoder](changes/complete-task4-motor-encoder/proposal.md) | 电机/编码器 base、heapfix、serial、run 均构建；run 静态检查通过；2026-12-22 按 iCar 通道修正源码（未重编） | 两个 run 镜像已实际运行并抓取串口；三轮转、一轮停；编码器第二通道响应 | 修正后源码的重编与实板复核、M2/M3 A/B 方向、其余编码器通道、1232 标定、持续稳定性未解决 | 部分完成；停转根因定位为引脚映射错误并修正源码，待重编与实板复核 |
| task6 四类传感器 | [complete-task6-sensors](changes/complete-task6-sensors/proposal.md) | 四产品均构建；33/33、33/33、39/39、35/35 | MQ2 与 PM2.5 用户确认实板通过；光照、BME280 有串口记录 | 光照首条 96%、随后 100% 并持续，LDR_ADC1→PA5 未知；BME280 189.30 °C 与 failed 6/10/1；N>2 尾部双 TDC 待修/验 | 部分完成；光照未通过，BME280 待稳定 |
| task8 内核例程 | [complete-task8-kernel-routines](changes/complete-task8-kernel-routines/proposal.md) | 六变体 6/6 构建、126/126 静态通过 | `task8_msgq` 用户实板收发与删除成功 | demo done 后 `OsMemFree check error`；退出回收未定位；其余五变体未逐项实板验收 | 部分完成；回收异常未定位 |
| task7 GPS/北斗 | 无新增 change；仅报告草稿 | 无已实现固件 | 无 | 无源码/固件/串口证据 | 只有示例预写，未实现 |

## 2. task2：OpenHarmony 课程附件构建与烧录

### 2.1 链接

| 类别 | 路径 |
| --- | --- |
| 记录 | [proposal](changes/complete-task2-openharmony-build-flash/proposal.md) / [design](changes/complete-task2-openharmony-build-flash/design.md) / [tasks](changes/complete-task2-openharmony-build-flash/tasks.md) / [spec](changes/complete-task2-openharmony-build-flash/specs/course-task2-openharmony-build-flash/spec.md) |
| 证据摘要 | [evidence.md](changes/complete-task2-openharmony-build-flash/evidence.md) |
| 固件清单 | [firmware/manifest.json](<../exp_2/task2/firmware/manifest.json>) / [firmware/SHA256SUMS](<../exp_2/task2/firmware/SHA256SUMS>) |
| 工具链/适配记录 | [TOOLCHAIN_AUDIT.md](<../exp_2/task2/at32-template-check/TOOLCHAIN_AUDIT.md>) / [OPENHARMONY_ADAPTATION.md](<../exp_2/task2/at32-template-check/OPENHARMONY_ADAPTATION.md>) |

### 2.2 已确认事实

- 课程附件共 798 个文件；旧 ZIP 共 447 个文件；两边规范化路径交集为 0。按职责映射 96 对，其中 1 对字节完全相同、9 对仅换行差异、86 对内容不同。
- 课程附件产品为 `HIHOPE-HH-SLHSP104`，SoC 为 `artery/at32f4xx`，板级为 `hihope/slhsp104`；产品默认 demo 是 `led_demo`。
- 课程附件构建出的固件为 `HIHOPE-HH-SLHSP104.bin`，148,780 字节，SHA-256 `d045636706ae3630bdbcce5c8e414d93a966b61a2fdee5fbec847432f4326e75`。
- 官方 `at32f403a_demo` 的 809/809 干净构建是工具链验证证据；其 BIN 为 135,320 字节、SHA-256 `6cb31633705b63300e33875c19ace405fa6f28e092c39314ead8f5e103378cb2`。
- 用户已烧录课程附件固件，并从观察孔看到 LED 频闪。该现象是用户实板确认。

### 2.3 未解决/未验证

- 这次 `HIHOPE-HH-SLHSP104` 构建的完整构建日志未保留；现有证据为 BIN、清单、工具链记录和用户实板现象。
- 完整 MCU 型号、Flash 容量、选项字节与原固件可恢复备份未读取。
- 没有串口 `led on/off` 或启动日志。
- 课程附件声明 OpenHarmony 3.2，实际源码树为 4.1；跨 SoC 的 Hi3861 HUKS/mbedtls 路径、`AT32F403AxC_FLASH.ld` 文件名与 1000 KiB 注释差异仍未解决。
- 待办见 [task2 tasks.md](changes/complete-task2-openharmony-build-flash/tasks.md)。

## 3. task3：PC1 氛围灯单灯控制

### 3.1 链接

| 类别 | 路径 |
| --- | --- |
| 源码 | [led_demo 源码副本](<../exp_2/task3/course_build/source/vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo>) / [构建脚本](<../exp_2/task3/course_build/scripts>) |
| 固件清单 | [firmware/manifest.json](<../exp_2/task3/firmware/manifest.json>) / [firmware/SHA256SUMS](<../exp_2/task3/firmware/SHA256SUMS>) |
| 构建与堆修复 | [COURSE_LED_REBUILD.md](<../exp_2/task3/COURSE_LED_REBUILD.md>) / [COURSE_LED_HEAPFIX.md](<../exp_2/task3/COURSE_LED_HEAPFIX.md>) |
| 记录 | [proposal](changes/complete-task3-led-control/proposal.md) / [design](changes/complete-task3-led-control/design.md) / [tasks](changes/complete-task3-led-control/tasks.md) / [spec](changes/complete-task3-led-control/specs/course-task3-led-control/spec.md) |
| 证据摘要 | [evidence.md](changes/complete-task3-led-control/evidence.md) |

### 3.2 已确认事实

- 课程附件 `demo/led_demo` 实际已包含 `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn`；本次构建直接使用附件源码，未补写或修改课程 LED 源码。旧 proposal 中“附件缺 `main.c`”的判断已被实际文件推翻。
- 使用课程 `vendor/device` 在隔离树完成 `HIHOPE-HH-SLHSP104` 构建：835/835，退出码 0；静态检查 18/18。
- `course_led.bin` 148,780 字节，SHA-256 `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427`。
- 内存审计确认课程包固定 200 KiB 堆从 `__heap_start=0x20001cf0` 起算会越过 RAM 顶端 `0x20018000` 共 113,904 字节；该基础镜像禁止烧录。
- 最小堆修复把 `LOSCFG_SYS_HEAP_SIZE` 改为链接边界差值，`course_led_heapfix.bin` 148,956 字节，SHA-256 `8645ab9ac0b1371fa69f240f32e46da927b99e33e4dc4f86336a943b2f322574`；堆范围为 `0x20001cf0..0x20016000`，大小 82,704 字节。
- 用户已烧 `car_led.bin` 成功；该文件 135,320 字节，SHA-256 `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c`。
- 课程 LED 的 base、heapfix、串口版 BIN/ELF/HEX 均保留，未覆盖；基础 `course_led.bin` 因堆越界禁止烧录。

### 3.3 未解决/未验证

- 课程 LED 各产物（`course_led.bin`、`course_led_heapfix.bin`、串口版）的烧录、500 ms 交替和 `led on/off` 串口输出没有独立证据。
- 课程 BSP 的 `printf` 走 USART2 PD5/PD6，CH340 接 USART1 PA9/PA10；串口路径未改、未实板验证。
- 1024 字节线程栈、实际 tick 频率、LED 极性/亮度、掉电重启行为未实测。
- 完整 MCU 型号、Flash 容量、原固件备份未确认。
- 待办见 [task3 tasks.md](changes/complete-task3-led-control/tasks.md)。

## 4. task4：电机转动与编码器测速

### 4.1 链接

| 类别 | 路径 |
| --- | --- |
| 源码 | [src-course](<../exp_2/task4/src-course>) / [heapfix](<../exp_2/task4/heapfix>) / [runfix 说明](<../exp_2/task4/runfix/RUN_FIX_REPORT.md>) |
| 固件清单 | [firmware/manifest.json](<../exp_2/task4/firmware/manifest.json>) / [firmware/SHA256SUMS](<../exp_2/task4/firmware/SHA256SUMS>) |
| 构建/静态核验 | [COURSE_TASK4_REPORT.md](<../exp_2/task4/COURSE_TASK4_REPORT.md>) / [REPORT_CORRECTIONS.md](<../exp_2/task4/REPORT_CORRECTIONS.md>) / [RUN_FIX_REPORT.md](<../exp_2/task4/runfix/RUN_FIX_REPORT.md>) |
| 验证 JSON | [verify_motor_run.json](<../exp_2/task4/runfix/verify_motor_run.json>) / [verify_encoder_run.json](<../exp_2/task4/runfix/verify_encoder_run.json>) |
| 引脚/算法 | [PIN_MAPPING_AND_ALGORITHM.md](<../exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md>) |
| 记录 | [proposal](changes/complete-task4-motor-encoder/proposal.md) / [design](changes/complete-task4-motor-encoder/design.md) / [tasks](changes/complete-task4-motor-encoder/tasks.md) / [motor spec](changes/complete-task4-motor-encoder/specs/course-task4-motor-control/spec.md) / [encoder spec](changes/complete-task4-motor-encoder/specs/course-task4-encoder-measurement/spec.md) |
| 证据摘要 | [evidence.md](changes/complete-task4-motor-encoder/evidence.md) |

### 4.2 已确认事实

- 电机与编码器均从课程附件 `vendor/device` 构建，经历 base、heapfix、serial、run 四轮；run 版本构建退出码 0，静态检查 `all_checks_pass: true`。
- `course_motor_run.bin` 151,404 字节，SHA-256 `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d`。
- `course_encoder_run.bin` 154,276 字节，SHA-256 `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1`。
- 两个 run 镜像已实际烧录/运行并抓到串口。电机会话 `20261208_161243_COM9` 显示 `cmd=100..500`、每步约 50 tick。
- 用户观察：四轮中三轮转动、一轮停转。
- 编码器会话 `20261208_161632_COM9` 中，手转停转轮后出现 `rps_milli=0,-193,0,0`（08:19:34.842），即第二通道有响应；其余三个通道多为 0。
- OEN 预检是本次额外加入的错误阻断：对通用 TMR2/4/9 读 `BRK.OEN` 并拒绝启动，导致 `motor_init NG`。课程 PDF 也对通用 TMR2/4/9 调用 `tmr_output_enable`；现已删除该调用和 OEN 回读，改用 CCTRL 的有效通道使能位校验（旧映射历史实现：TMR2 `0x1111`、TMR4 `0x1100`、TMR9 `0x0011`；新映射见下一条）。
- 堆修复保留：run 版堆由 `__heap_start..__heap_end` 决定，不再使用固定 200 KiB。
- 2026-12-22 引脚修正：可工作 `iCar.bin` 分析确认四路通道为 TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1 CH2C/CH1 PE10–PE9；PB10/PB11 是普通 GPIO（车头大灯线索），旧源码把 PB10/PB11 当 M2 PWM 且未使用 TMR1。`src-course` 的 `motor.c`/`motor.h`/`motor_demo.c`、`PIN_MAPPING_AND_ALGORITHM.md` 及相关报告已更新；仅静态修正，未重编/未烧录。

### 4.3 未解决/未验证

- 停转轮根因已由 2026-12-22 iCar 通道分析定位为旧引脚映射错误（PB10/PB11 误作 M2 PWM、漏 TMR1/PE9/PE10）；修正源码尚未重编与实板逐轮复核。
- M2/M3 的 A/B 相接与原理图相反，会影响方向判断；方向、相序、1232 计数/圈仍需逐轮标定。
- 编码器只有第二通道有明确响应；其余通道、M1/M3/M4 的接线/中断/方向未逐项确认。
- 电机 PWM 实际频率（15 kHz 或 30 kHz）、死区、刹车/滑行、四轮机械负载、持续运行稳定性未测。
- 没有完整 MCU 型号、Flash 容量、原固件回读备份。
- 待办见 [task4 tasks.md](changes/complete-task4-motor-encoder/tasks.md)。

## 5. task6：光照、可燃气体、气压、PM2.5

### 5.1 链接

| 类别 | 路径 |
| --- | --- |
| 源码 | [src-course](<../exp_3/task6/src-course>) / [i2cfix 源码](<../exp_3/task6/i2cfix/i2c_application.c>) / [i2creadfix 源码](<../exp_3/task6/i2creadfix/i2c_application.c>) |
| 固件清单 | [firmware/manifest.json](<../exp_3/task6/firmware/manifest.json>) / [firmware/SHA256SUMS](<../exp_3/task6/firmware/SHA256SUMS>) |
| 构建/静态核验 | [README.md](<../exp_3/task6/README.md>) / [REPORT.md](<../exp_3/task6/REPORT.md>) |
| 硬件要求 | [HARDWARE_REQUIREMENTS.md](<../exp_3/task6/HARDWARE_REQUIREMENTS.md>) |
| 记录 | [proposal](changes/complete-task6-sensors/proposal.md) / [design](changes/complete-task6-sensors/design.md) / [tasks](changes/complete-task6-sensors/tasks.md) / [spec](changes/complete-task6-sensors/specs/course-task6-sensor-acquisition/spec.md) |
| 证据摘要 | [evidence.md](changes/complete-task6-sensors/evidence.md) |

### 5.2 已确认事实

- 四个独立产品均构建成功：`course_light` 149,172 B（33/33）、`course_gas` 149,180 B（33/33）、`course_bme280` 153,740 B（39/39）、`course_pm25` 149,412 B（35/35）。
- 四个产品共享 USART1 PA9/PA10、115200 8N1 日志路径和链接边界堆修复；不再使用固定 200 KiB 堆。
- MQ2 可燃气体：用户确认实板通过；会话 `20261208_163551_COM9` 可见 `gas_value:2%`/`3%` 连续输出。
- PM2.5：用户确认实板通过；会话 `20261208_164049_COM9` 可见 `pm25_value` 约 188–220 的连续输出。
- 光照：首条 `light:96%`，下一条 `light:100%` 并持续；遮挡无变化。会话 `20261208_163241_COM9` 的 UTC 08:32:47.930 为 `light:96%`，08:32:48.083 为 `light:100%`；另一会话 `20261208_163109_COM9` 从首条起即为 `light:100%`。
- 固件未改；`LDR_ADC1` 到 PA5 的实际连接未知；PA5/ADC2_IN5 是按课程文档落地。
- BME280 原 `course_bme280.bin` 在 `20261208_163849_COM9` 报 `write reg 0xE0 failed (5)` → `reset failed`；原因是旧 I2C 库用普通 `i2c_flag_clear(I2C_ADDR7F_FLAG)` 清只读的 ADDR7F 标志。
- `course_bme280_i2cfix.bin` 修掉 ADDR7F 清标志后，`20261208_164400_COM9` 能打印 `chip id 0x60`、`init done` 和部分有效值（如 1024.63 hPa / 32.41 °C）。
- 同一会话随后出现 `temperature:189.30 C`、`pressure:1271.44 hPa`，以及 `read reg 0xF7 failed (6)`、`(10)`、`(1)`（读 0xF7 阶段失败/忙等待）；另一次 `20261208_165151_COM9` 重新上电后又出现 `write reg 0xE0 failed (1)` → `reset failed`。

### 5.3 未解决/未验证

- 光照未通过：首条 96% 后恒 100%、遮挡无变化、LDR_ADC1→PA5 连接未知，且未再改固件。
- BME280 未稳定：189.30 °C 异常、failed 6/10/1、偶发 reset failed 1 均未定位。
- `course_bme280_i2c_run.bin` 二版已编译，包含短临界区、总线恢复和量程检查，持续实板稳定性未确认。
- 只读复核发现 N>2 读尾部的双 TDC 等待与 Bosch 手册图 11-7 不一致；仍需修改/验证。
- 气体/PM2.5 的“通过”是功能现象；ppm/lux/µg/m³ 标定、ADC 电压范围和 PA4–PA7/SPI1 复用仍需硬件确认。
- 待办见 [task6 tasks.md](changes/complete-task6-sensors/tasks.md)。

## 6. task8：多线程、信号量、消息队列等内核例程

### 6.1 链接

| 类别 | 路径 |
| --- | --- |
| 源码 | [task8 demo](<../exp_3/task8/src/vendor/hihope/HIHOPE-HH-SLHSP104/demo>) / [course_build/scripts](<../exp_3/task8/course_build/scripts>) |
| 固件清单 | [firmware/manifest.json](<../exp_3/task8/firmware/manifest.json>) / [firmware/SHA256SUMS](<../exp_3/task8/firmware/SHA256SUMS>) |
| 构建/静态核验 | [README.md](<../exp_3/task8/README.md>) / [SERIAL_EXPECTED.md](<../exp_3/task8/SERIAL_EXPECTED.md>) |
| 记录 | [proposal](changes/complete-task8-kernel-routines/proposal.md) / [design](changes/complete-task8-kernel-routines/design.md) / [tasks](changes/complete-task8-kernel-routines/tasks.md) / [spec](changes/complete-task8-kernel-routines/specs/course-task8-kernel-routines/spec.md) |
| 证据摘要 | [evidence.md](changes/complete-task8-kernel-routines/evidence.md) |

### 6.2 已确认事实

- 六个变体 `task8_delay`、`task8_thread`、`task8_mutex`、`task8_msgq`、`task8_semaphore`、`task8_chassis` 均构建成功，编译器 0 error、0 warning；静态检查 126/126（每变体 21 项）。
- 六个 BIN 的 SHA-256 互不相同；堆修复后各变体堆终点均在 `__heap_end=0x20016000` 内。
- `task8_msgq` 用户实板已运行：会话 `20261208_170356_COM9` 可见 3 个发送者、2 个接收者，消息 0..12 的 send/get，容量 3、消息大小 8、最终 count=0/space=3，`osMessageQueueDelete, status: 0`，随后 `message-queue demo done`。
- 同一会话在 `demo done` 之后立即出现 `[ERR][IdleCore000]OsMemFree check error!`，之后到 09:06:31 断开前没有新的正常输出。

### 6.3 未解决/未验证

- `OsMemFree check error` 的根因未定位；线程退出/对象删除后的回收路径仍待查。
- 其余五变体的实板行为、任务时序、信号量/互斥锁/综合调度未逐项验收。
- `osMessageQueueDelete` 返回 0 只证明删除调用成功；退出后的内核堆状态仍未验证。
- 完整 MCU 型号、Flash 容量、原固件备份未确认。
- 待办见 [task8 tasks.md](changes/complete-task8-kernel-routines/tasks.md)。

## 7. task7：GPS/北斗

- task7 只有报告示例/草稿预写；没有已实现固件、源码、构建日志、烧录或串口证据。
- 本次不新增代码、不新建 change、不勾完成。
- 报告中关于 UART7/NMEA 的内容是示例文本，不作为实现或实板证据。

## 8. 串口证据摘要

| 会话 | 任务 | 关键事实 |
| --- | --- | --- |
| `20261208_160257_COM9` | task4 | OEN 预检错误导致 `motor_init NG`；历史阻断证据，不是当前 run 镜像行为 |
| `20261208_161243_COM9` | task4 电机 | `cmd=100..500`，每步约 50 tick |
| `20261208_161632_COM9` | task4 编码器 | 手转后 `rps_milli=0,-193,0,0`（08:19:34.842），第二通道响应；其余通道多为 0 |
| `20261208_163109_COM9` | task6 光照 | 全程 `light:100%`，遮挡无变化 |
| `20261208_163241_COM9` | task6 光照 | 08:32:47.930 `light:96%`；08:32:48.083 `light:100%` |
| `20261208_163551_COM9` | task6 气体 | `gas_value:2%`/`3%` 连续输出，用户确认实板通过 |
| `20261208_164049_COM9` | task6 PM2.5 | `pm25_value` 约 188–220 连续输出，用户确认实板通过 |
| `20261208_163849_COM9` | task6 BME280 | 原 bin `reset failed`，`write reg 0xE0 failed (5)` |
| `20261208_164400_COM9` | task6 BME280 | i2cfix 初始化成功，出现 189.30 °C、failed 6/10/1 |
| `20261208_165151_COM9` | task6 BME280 | 再次上电 `write reg 0xE0 failed (1)` → `reset failed` |
| `20261208_170356_COM9` | task8 msgq | 收发/删除成功，`demo done` 后 `OsMemFree check error` |

## 9. 报告与 Feishu

- Feishu 报告文档：<https://miroakd8hk9.feishu.cn/docx/OLvZdbsfroWxTQx5RYLcdKlCnwh>。
- 报告 6、7、8 的正文已写入 Feishu；task7 仍是示例/预写内容。
- 报告 6~8 的图片 TODO 保留，本轮没有修改 Feishu、没有补图、没有改评论。

## 10. 固件入口

五个 firmware 目录共 85 个唯一产物（BIN/ELF/HEX/MAP），清单与哈希如下：

| 任务 | 产物清单 | 哈希清单 |
| --- | --- | --- |
| task2 | [firmware/manifest.json](<../exp_2/task2/firmware/manifest.json>) | [firmware/SHA256SUMS](<../exp_2/task2/firmware/SHA256SUMS>) |
| task3 | [firmware/manifest.json](<../exp_2/task3/firmware/manifest.json>) | [firmware/SHA256SUMS](<../exp_2/task3/firmware/SHA256SUMS>) |
| task4 | [firmware/manifest.json](<../exp_2/task4/firmware/manifest.json>) | [firmware/SHA256SUMS](<../exp_2/task4/firmware/SHA256SUMS>) |
| task6 | [firmware/manifest.json](<../exp_3/task6/firmware/manifest.json>) | [firmware/SHA256SUMS](<../exp_3/task6/firmware/SHA256SUMS>) |
| task8 | [firmware/manifest.json](<../exp_3/task8/firmware/manifest.json>) | [firmware/SHA256SUMS](<../exp_3/task8/firmware/SHA256SUMS>) |

## 11. 验证状态

- 已运行：`openspec validate --all --strict`，结果 **6 passed, 0 failed**（`spec/backups` + 5 个 change）。
- 各 change 的 tasks 中“运行 strict 校验”项已标记完成；未决的构建日志、串口、型号/备份、光照/BME280 稳定性、task8 回收异常等仍保持未勾选。
- 本次未编译、未烧录、未操作 COM、未修改 Feishu；未归档，`openspec/specs/backups/spec.md` 原样保留。
