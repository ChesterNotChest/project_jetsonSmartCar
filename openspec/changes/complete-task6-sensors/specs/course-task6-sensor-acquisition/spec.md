# Spec Delta

## Purpose

定义课程任务 6 在真实 AT32 小车上完成光照、可燃气体、气压、PM2.5 四类数据采集的能力，覆盖四产品独立构建、ADC/I2C 路径、invalid 处理、用户实板通过边界，以及光照和 BME280 未解决异常的记录方式。

## ADDED Requirements

### Requirement: 任务 6 记录必须标注事后归类

任务 6 记录 SHALL 明确说明这是 2026-12-08 事后补记，并把构建、静态、串口实测、用户实板确认、未解决项分别标注；MUST NOT 把事后补记写成先计划后实现。

#### Scenario: 审阅时能识别来源

- **WHEN** 审阅 proposal、design 或 tasks
- **THEN** 文档明确写有“事后归类/事后补记”，且 MQ2/PM2.5 的“通过”标为用户实板确认

#### Scenario: 构建成功不被扩大

- **WHEN** 四个产品均构建成功
- **THEN** 只记录构建/静态完成，不自动推导四个传感器实板通过

### Requirement: 四类传感器必须独立构建

任务 6 MUST 为 `course_light`、`course_gas`、`course_bme280`、`course_pm25` 分别构建独立产品，每个产品只链接自己的 demo，MUST NOT 把四个 `APP_FEATURE_INIT` 同时链入一个镜像。

#### Scenario: 四个固件存在

- **WHEN** 检查任务 6 固件
- **THEN** 四个 BIN 均存在，大小分别为 149,172、149,180、153,740、149,412 字节，且 SHA-256 与交付清单一致

#### Scenario: 静态检查通过

- **WHEN** 读取 `README.md` 与 `evidence.md`
- **THEN** `course_light` 33/33、`course_gas` 33/33、`course_bme280` 39/39、`course_pm25` 35/35 通过

### Requirement: ADC 通道与 invalid 处理必须明确

三个模拟传感器 MUST 共用 ADC2 读取路径：光照 PA5/ADC2_IN5、气体 PA4/ADC2_IN4、PM2.5 PA6/ADC2_IN6；读取超时 MUST 返回哨兵并打印 `invalid`，MUST NOT 输出伪造数据。

#### Scenario: 气体通道纠正

- **WHEN** 课程代码把 PA4 配成模拟输入却读 CH5
- **THEN** 以初始化引脚 PA4 为准使用 ADC2_IN4，并在文档中记录该矛盾

#### Scenario: 读取失败可见

- **WHEN** ADC 转换超时
- **THEN** 上层打印 `light:invalid`、`gas_value:invalid` 或 `pm25_value:invalid`；0xFFFF 仅作为 invalid 哨兵

### Requirement: MQ2 与 PM2.5 实板通过必须有用户确认和串口依据

MQ2 与 PM2.5 MUST 同时有用户实板确认和串口连续输出，才能记录为“实板通过”；MUST NOT 把 ADC 百分比或课程公式写成已标定的 ppm/lux/µg/m³。

#### Scenario: MQ2 通过

- **WHEN** 用户确认 MQ2 实板通过并读取 `20261208_163551_COM9`
- **THEN** 可见 `gas_value:2%`/`3%` 连续输出；记录为功能通过，ppm 标定未完成

#### Scenario: PM2.5 通过

- **WHEN** 用户确认 PM2.5 实板通过并读取 `20261208_164049_COM9`
- **THEN** 可见 `pm25_value` 约 188–220 连续输出；记录为功能通过，现场标定未完成

### Requirement: 光照异常必须保持未解决

光照 MUST 记录为未通过：首条 `light:96%`、随后 `light:100%` 并持续、遮挡无变化、固件未改、`LDR_ADC1` 到 PA5 的实际连接未知。

#### Scenario: 首条 96% 随后 100%

- **WHEN** 读取 `20261208_163241_COM9` 与 `20261208_163109_COM9`
- **THEN** 163241 会话的 UTC 08:32:47.930 为 `light:96%`、08:32:48.083 为 `light:100%`；163109 会话从首条起为 `light:100%`；遮挡无变化

#### Scenario: 连接未知

- **WHEN** 文档描述 PA5/ADC2_IN5
- **THEN** 标注这是课程文档/代码映射，LDR_ADC1 到 PA5 的实物连接尚未确认

### Requirement: BME280 初始化失败与 i2cfix 部分成功必须分开

BME280 原 bin 的 `reset failed` MUST 记录为旧 I2C 库清 ADDR7F 标志导致；i2cfix 后能初始化并输出部分数值 MUST 记录为部分成功，MUST NOT 写成持续采集通过。

#### Scenario: 原 bin 失败

- **WHEN** 读取 `20261208_163849_COM9`
- **THEN** 可见 `write reg 0xE0 failed (5)` → `reset failed`，并标注 ADDR7F 清标志原因

#### Scenario: i2cfix 部分成功

- **WHEN** 读取 `20261208_164400_COM9`
- **THEN** 可见 `chip id 0x60`、`init done` 和部分有效值，但同一会话仍有 189.30 °C 与 failed 6/10/1

### Requirement: BME280 二版与 N>2 双 TDC 差异必须保留为未决

`course_bme280_i2c_run.bin` 二版 MUST 记录为已编译并含短临界区/总线恢复/量程检查；N>2 读尾部双 TDC 与 Bosch 手册图 11-7 的差异 MUST 保留为待修/待验，MUST NOT 标注持续采集通过。

#### Scenario: 二版已编译

- **WHEN** 检查 `i2creadfix`
- **THEN** `course_bme280_i2c_run.bin`、ELF/HEX 与构建结果存在，源码含 `__disable_irq`、`bme280_bus_recover` 和量程检查

#### Scenario: 双 TDC 未验证

- **WHEN** 只读复核 N>2 读尾部
- **THEN** 记录尾部两次 TDC 等待与手册图 11-7 不一致，持续实板稳定性未确认

### Requirement: 堆、串口与报告边界必须明确

四个产品 MUST 使用链接边界堆和 USART1 PA9/PA10 日志；报告 6 已写入 Feishu 的事实 MUST 与图片 TODO 分开，MUST NOT 把报告完成度当作实板完成度。

#### Scenario: 堆与串口

- **WHEN** 检查四产品 ELF
- **THEN** 堆大小由 `__heap_end - __heap_start` 决定，日志使用 USART1 PA9 TX/PA10 输入、115200 8N1

#### Scenario: 图片 TODO 保留

- **WHEN** 文档引用 Feishu 报告 6
- **THEN** 写明正文已写入、配图仍 TODO，本次未修改 Feishu
