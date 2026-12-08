# 设计：任务 3 PC1 LED 控制的事后证据链

## 背景

见 `proposal.md`。本设计解释已经完成的任务 3 工作，以及为什么只能得出“构建/堆修复完成、历史 `car_led` 已烧录、课程 LED 未实板验收”的结论。

关键事实：

- 课程附件 `vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo` 实际包含 `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn`。旧 proposal/design 中“附件缺 `main.c`、需补写”的判断不成立；实际构建直接使用附件源码，未修改课程 LED 源码。
- 隔离树构建结果：835/835，退出码 0，耗时约 13 s；静态检查 18/18。
- `course_led.bin` 148,780 字节，SHA-256 `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427`。
- 内存审计：`LOSCFG_SYS_HEAP_SIZE=200*1024`，从 `__heap_start=0x20001cf0` 起算到 `0x20033cf0`，越过 `__heap_end=0x20016000`、栈区和 RAM 顶端 `0x20018000`；越过 RAM 顶端 113,904 字节。基础镜像禁止烧录。
- 堆修复：`LOSCFG_SYS_HEAP_SIZE = &__heap_end - &__heap_start`；`course_led_heapfix.bin` 148,956 字节，SHA-256 `8645ab9ac0b1371fa69f240f32e46da927b99e33e4dc4f86336a943b2f322574`；堆范围 `0x20001cf0..0x20016000`，82,704 字节。
- 用户已烧 `car_led.bin` 成功；`car_led.bin` 135,320 字节，SHA-256 `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c`。它是历史 `openharmony-car` 产物，不是课程 LED 修复版。
- 课程 BSP 的 `printf` 走 USART2 PD5/PD6；CH340 接 USART1 PA9/PA10。串口路径未改、未抓包。

## 目标与非目标

**目标：**

- 按真实源码/产物记录任务 3 的构建、静态检查、堆审计和堆修复。
- 把“用户烧 `car_led` 成功”和“课程 LED 修复版未实板验收”分开。
- 保留 PC1 极性、500 ms tick 换算、堆边界和串口路径的可复核证据。

**非目标：**

- 不重新编译、不烧录、不打开 COM、不改课程源码。
- `car_led` 烧录成功归入历史固件；`course_led_heapfix.bin` 的验收状态为未完成。
- 编译/静态通过只覆盖构建；LED 500 ms 实测和串口 `led on/off` 的验收状态为未完成。

## 决策

### 决策 1：以附件真实文件为准，撤销“补写 main.c”的旧计划

事后核对确认附件 `led_demo` 是完整工程。实际构建使用附件源码，未补写、未改 `bsp_led.c`、未改 `main.c`。因此旧 design 中“缺 `main.c` 先补写”的决策只保留为历史教训，不再作为事实。文档必须写明这一纠正，避免把计划文本冒充实现过程。

### 决策 2：PC1 行为以实际反汇编/符号为准

- `bsp_led_init()` 配置 GPIOC 时钟、`GPIO_PINS_1`（PC1）、推挽输出，初始化后输出低电平。
- `bsp_led_on()` 调 `gpio_bits_set(GPIOC, GPIO_PINS_1)`，`bsp_led_off()` 调 `gpio_bits_reset`。
- `LED_Task` 顺序为 `bsp_led_on → printf("led on") → osDelay(500) → bsp_led_off → printf("led off") → osDelay(500)`。
- `target_config.h` 的 tick 频率为 1000 Hz，因此 500 tick = 500 ms；这是静态/反汇编结论，不是实板计时。

### 决策 3：先做内存审计，再允许讨论烧录

课程包固定 200 KiB 堆与 96 KiB RAM 冲突；堆越界风险优先于 LED 逻辑。处理顺序固定为：

1. 审计基础镜像的 `__heap_start`、`__heap_end`、`__stack_limit`、`_estack` 和 `OsMemSystemInit` 常量。
2. 把基础镜像标为禁止烧录。
3. 只改隔离树中的 `LOSCFG_SYS_HEAP_SIZE`，用链接边界差值重建。
4. 复核新堆终点、末尾节点、`__heap_lenth`，确认不再出现 `0x32000/204800`。
5. 保留基础镜像和修复镜像两套产物，不覆盖。

结果是基础 `course_led.bin` 保留但禁用；`course_led_heapfix.bin` 为可讨论的修复版，但仍未烧录。

### 决策 4：历史 `car_led` 与课程 LED 修复版分开

用户已烧 `car_led` 成功；该文件来自历史 `openharmony-car` 构建。它的证据范围仅覆盖这次历史固件烧录：

- 课程附件 LED 工程的烧录状态：未记录；
- 堆修复版的运行状态：未记录；
- 500 ms 节奏与串口输出：未记录。

因此文档把 `car_led` 标为“历史固件、用户烧录成功”，把课程 LED 各版本标为“构建/静态完成、实板未验收”。

### 决策 5：串口路径保持未解决

课程包 `printf` 默认走 USART2 PD5/PD6；CH340 在 USART1 PA9/PA10。当前未改 BSP、未抓包，`led on/off` 的串口观测状态为未验证。后续若需要串口验收，应先决定：改 USART1、还是从 PD5/PD6 引出，再单独验证。

### 决策 6：产物保留与证据分类

- 保留 `car_led.bin`、`course_led.bin`、`course_led.elf`、`course_led.hex`、`course_led_heapfix.*` 和串口版产物；不覆盖。
- 构建/静态结论只引用 `COURSE_LED_REBUILD.md`、`COURSE_LED_HEAPFIX.md` 和 `firmware/manifest.json`。
- 用户实板结论只写 `car_led` 烧录成功；没有课程 LED 的串口/LED 实测记录。
- 本文只保留短摘要。

## 风险与取舍

- 基础镜像堆越界 → 明确禁止烧录；修复版仍需实板验证后再放行。
- 修复版未烧录 → 课程 LED 实板状态为未验收；`car_led` 作为历史固件单独记录。
- USART2/USART1 路径不一致 → 串口验收可能看不到输出；先解决路径，再谈 `led on/off`。
- 1024 字节线程栈、tick 抖动、LED 极性/亮度 → 只有反汇编/配置证据，没有实板测量。
- 完整 MCU 型号/Flash/备份缺失 → 烧录门禁不满足；恢复条件未成立。
- 旧 proposal/design 的事实错误 → 本次明确纠正，不静默覆盖历史；避免读者继续按“缺 main.c”复现。

## 迁移与回退

本 change 不迁移代码。若记录有误，只回退 `openspec/changes/complete-task3-led-control/` 下的文档。固件回退方面：基础 `course_led.bin` 禁止烧录；`course_led_heapfix.bin` 未烧录，因此当前不存在“从课程 LED 修复版回退”的实板状态。历史 `car_led` 的恢复仍受完整型号/备份缺失限制。

## 开放问题

- 课程 LED 修复版是否已在某次未留存的烧录中运行？当前没有证据，按未验收记录。
- 观察到的 LED 行为来自 `car_led` 还是课程 LED？当前只有 `car_led` 烧录成功这一条用户事实；课程 LED 的行为归属未定。
- CH340 串口到底接 USART1 还是可通过其他路径观察 USART2？需要原理图/飞线/示波器确认。
