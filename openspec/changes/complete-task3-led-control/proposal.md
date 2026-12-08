# 提案：任务 3 PC1 氛围灯单灯控制（事后归类）

## 为什么

课程任务 3 要求在 AT32 小车上通过 OpenHarmony 轻量系统控制 PC1 LED，以 500 ms 周期亮灭，并保留串口 `led on/off` 与报告证据。实际工作已经完成了课程附件 LED 工程构建、内存审计和堆修复，用户也成功烧录了历史 `car_led`；但课程 LED 修复版是否上板、500 ms 节奏和串口输出仍没有独立证据。

本 change 是 **2026-12-08 事后补记**：原始工作先有实现与构建，后补记录；旧 proposal/design 中“附件缺 `main.c`、需要补写”的判断已被实际文件推翻，本次按真实构建结果修正。

## 变更内容

- 以课程附件 `demo/led_demo` 的真实文件为准：`main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn` 均已在附件中存在，本次构建未修改课程源码。
- 记录课程产品构建 835/835、静态检查 18/18、`course_led.bin` 大小与 SHA-256。
- 记录内存审计：课程包固定 200 KiB 堆越过 96 KiB RAM/链接边界 113,904 字节，基础 `course_led.bin` 禁止烧录；最小修复版 `course_led_heapfix.bin` 已构建并复核堆终点。
- 记录用户已烧 `car_led` 成功；该固件属历史构建，课程 LED 修复版的验收未完成。
- 保留课程 LED 各原产物；串口路径（USART2→CH340 的 USART1）、500 ms 实测、课程 LED 烧录和完整 MCU/备份列为未决项。

## 能力

### 新增能力

- `course-task3-led-control`：规定任务 3 的课程附件源码基线、PC1 输出、500 ms tick 换算、堆安全、产物保留和实板证据边界。

### 修改能力

- 无。

## 影响

- 记录位于 `openspec/changes/complete-task3-led-control/`。
- `exp_2/task3/` 的源码、固件、日志和 `car_led`/`course_led*` 产物保持原样。
- 后续工作：先确认型号、容量与可恢复备份，再安排课程 LED 修复版的烧录和串口验收。
