# Spec Delta

## Purpose

定义课程任务 3 在新课程附件与真实 AT32 小车上完成 PC1 氛围灯单灯控制的能力，覆盖源码基线、PC1 输出、500 ms tick 换算、堆安全、产物保留和实板证据边界，并区分历史 `car_led` 与课程 LED 修复版的验收状态。

## ADDED Requirements

### Requirement: 任务 3 记录必须标注事后归类

任务 3 记录 SHALL 明确说明这是 2026-12-08 事后补记，并按构建、静态检查、用户实板事实、未决项分别标注；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅时能识别事后归类

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写有“事后归类/事后补记”，且关键结论标注来源

#### Scenario: 旧计划错误被显式纠正

- **WHEN** 文档提到旧 proposal 中“附件缺 `main.c`”的判断
- **THEN** 明确写出附件实际已有 `main.c`、本次未补写；旧判断按已纠正事实处理

### Requirement: 课程附件 led_demo 必须作为唯一源码基线

任务 3 MUST 使用 `vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo` 的 `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn` 作为源码基线；本次构建使用这些课程源码，旧 `thread_demo` 片段不用于本次构建。

#### Scenario: 附件文件齐全

- **WHEN** 检查任务 3 源码目录
- **THEN** `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn` 均存在，且 `demo/BUILD.gn` 引用 `led_demo:led_demo`

#### Scenario: 使用旧片段时被拒绝

- **WHEN** 以旧 `task3/src` 的 `thread_demo` 片段作为构建输入
- **THEN** 判定为不完整片段，不用于本次构建，也不冒充课程 LED 工程

### Requirement: PC1 输出极性与初始化必须明确

板载 LED MUST 连接 PC1，且 MUST 高电平点亮、低电平熄灭；初始化完成后 MUST 输出低电平，开灯/关灯 MUST 分别置位/复位 PC1。

#### Scenario: 初始化后熄灭

- **WHEN** `bsp_led_init()` 完成
- **THEN** GPIOC 的 PC1 被配置为推挽输出并输出低电平，LED 不亮

#### Scenario: 开灯与关灯极性正确

- **WHEN** 调用开灯接口后再调用关灯接口
- **THEN** `bsp_led_on()` 置位 PC1、`bsp_led_off()` 复位 PC1，反汇编中对应 `gpio_bits_set/gpio_bits_reset`

### Requirement: 500 ms 周期必须按真实 tick 换算

每个亮灭阶段 MUST 为 500 ms，完整周期 1 s；延时参数 MUST 由 `osKernelGetTickFreq()` 换算为 tick，MUST NOT 把 `osDelay(500)` 无条件当成 500 ms。

#### Scenario: tick 频率为 1000 Hz

- **WHEN** `target_config.h` 的 tick 频率为 1000 Hz
- **THEN** 每个阶段使用 500 tick；反汇编显示 `osDelay(500)` 与 `LED_Task` 循环

#### Scenario: 非 1000 Hz 配置

- **WHEN** tick 频率不是 1000 Hz
- **THEN** 按毫秒乘频率再除 1000 换算，并记录实际频率与 tick 数；500 tick 仅在 1000 Hz 时对应 500 ms

### Requirement: 固定 200 KiB 堆必须视为禁止烧录的越界风险

课程包 `LOSCFG_SYS_HEAP_SIZE=200*1024` MUST 被视为越过 96 KiB RAM/链接边界的风险；基础 `course_led.bin` MUST NOT 烧录，直到堆大小改为链接边界差值并复核。

#### Scenario: 基础镜像越界

- **WHEN** 审计 `course_led.bin`
- **THEN** 记录 `__heap_start=0x20001cf0`、堆终点约 `0x20033cf0`、越过 RAM 顶端 113,904 字节，并标记禁止烧录

#### Scenario: 修复版堆终点回到边界内

- **WHEN** 使用链接边界差值重建
- **THEN** `course_led_heapfix.bin` 的堆范围为 `0x20001cf0..0x20016000`、大小 82,704 字节，末尾节点在 `__heap_end` 内，且反汇编不再出现固定 `0x32000/204800`

### Requirement: 课程 LED 与历史 car_led 产物必须分开保留

课程 LED 的 BIN/ELF/HEX 与历史 `car_led.bin` MUST 全部保留；历史 `car_led` 归入其它构建来源，课程 LED 修复版单独记录。

#### Scenario: 产物全部保留

- **WHEN** 检查 `exp_2/task3/firmware`
- **THEN** `car_led.bin`、`course_led.*`、`course_led_heapfix.*`、串口版产物均存在，且哈希与清单一致

#### Scenario: 历史 car_led 被正确标注

- **WHEN** 文档引用 `car_led.bin`
- **THEN** 标注为历史 `openharmony-car` 产物，只证明用户曾烧录成功，不证明课程 LED 工程或堆修复版通过

### Requirement: 用户实板事实与课程 LED 验收必须分开

用户已烧 `car_led` 成功 MUST 记录为用户实板事实；课程 LED 各版本的上板、500 ms 观察和串口 `led on/off` MUST 保持未验收，直到有对应烧录与日志证据。

#### Scenario: car_led 烧录成功

- **WHEN** 记录用户实板操作
- **THEN** 写明用户已烧 `car_led` 成功；`course_led_heapfix.bin` 的烧录与验收状态另行记录为未完成

#### Scenario: 课程 LED 未验收

- **WHEN** 没有课程 LED 的烧录记录、串口日志或频闪测量
- **THEN** 课程 LED 结论停留在“构建/静态/堆修复完成”，实板状态记为未验收

### Requirement: 串口路径未确认前保持 led on/off 未验证

课程 BSP 的 `printf` 走 USART2 PD5/PD6，CH340 接 USART1 PA9/PA10；在该差异未解决前，MUST NOT 声称已从 CH340 捕获 `led on/off`。

#### Scenario: 串口路径不一致

- **WHEN** 文档描述 `led on/off` 验收
- **THEN** 明确写出 USART2/USART1 差异，并标记串口抓包为未验证

#### Scenario: 后续改路径

- **WHEN** 决定改 USART1 或从 USART2 引出
- **THEN** 先记录改动方案与回归影响，再单独验证；改动与本次构建结论分开记录
