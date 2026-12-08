# Tasks

> 本清单是 2026-12-08 事后回填。已勾选项表示**真实发生并有文件/串口/用户事实支撑**，不是“原计划已完成”。

## 1. 输入与四产品构建

- [x] 1.1 以课程附件 `vendor/device` 798 个文件为基线，建立 `~/ohos-task6-course` 隔离树；验证方式：`README.md` 与 `evidence.md`
- [x] 1.2 建立 `src-course`：light_ill、gas、bme280、PM25、sensor_adc 与四个产品包装；验证方式：目录/文件存在
- [x] 1.3 构建 `course_light`，记录 149,172 B 与 SHA-256；验证方式：`firmware/manifest.json` 与 `README.md`
- [x] 1.4 构建 `course_gas`，记录 149,180 B 与 SHA-256；验证方式：`firmware/manifest.json` 与 `README.md`
- [x] 1.5 构建 `course_bme280`，记录 153,740 B 与 SHA-256；验证方式：`firmware/manifest.json` 与 `README.md`
- [x] 1.6 构建 `course_pm25`，记录 149,412 B 与 SHA-256；验证方式：`firmware/manifest.json` 与 `README.md`
- [x] 1.7 完成静态核验：33/33、33/33、39/39、35/35；验证方式：`README.md` 与 `evidence.md`
- [x] 1.8 将堆改为 `__heap_end - __heap_start`，确认四个产品堆终点在边界内；验证方式：各产品反汇编/符号
- [x] 1.9 将日志迁到 USART1 PA9/PA10、115200 8N1；验证方式：`uart_print_init`/`fputc` 反汇编

## 2. 模拟传感器

- [x] 2.1 核对 ADC 通道：光照 PA5/CH5、气体 PA4/CH4、PM2.5 PA6/CH6 + PC8；验证方式：源码与反汇编
- [x] 2.2 纠正气体文档的 PA4 初始化/CH5 读取矛盾，使用 CH4；验证方式：`gas.c` 与报告
- [x] 2.3 为 ADC 读取加超时哨兵与 `invalid` 输出；验证方式：源码与串口异常路径
- [x] 2.4 MQ2 用户确认实板通过，串口 `gas_value:2%/3%` 连续输出；验证方式：用户确认 + `20261208_163551_COM9`
- [x] 2.5 PM2.5 用户确认实板通过，串口 `pm25_value` 约 188–220 连续输出；验证方式：用户确认 + `20261208_164049_COM9`
- [x] 2.6 记录光照首条 96%、随后 100% 并持续、遮挡无变化、固件未改；验证方式：`20261208_163241_COM9` 的 08:32:47.930/08:32:48.083 与 `20261208_163109_COM9`
- [ ] 2.7 确认 `LDR_ADC1` 到 PA5 的实际连接、分压和 ADC 电压；验证方式：原理图/丝印/万用表（当前未知）
- [ ] 2.8 修复或解释光照首条 96%、随后 100% 并持续；验证方式：遮挡时 `light` 数值变化，且不是只改打印
- [ ] 2.9 确认 MQ2/PM2.5 输入电压 ≤3.3 V，必要时分压/钳位；验证方式：万用表/示波器
- [ ] 2.10 确认 PA4–PA7 的 SPI1 标注与 ADC 传感器走线不冲突；验证方式：底板原理图/丝印

## 3. BME280

- [x] 3.1 复现原 `course_bme280.bin` 的 `reset failed`；验证方式：`20261208_163849_COM9` 的 failed 5
- [x] 3.2 定位旧 I2C 库用普通函数清只读 ADDR7F 标志的问题；验证方式：`i2cfix/i2c_application.c.patch`
- [x] 3.3 构建 `course_bme280_i2cfix.bin`（153,772 B，SHA-256 `79e9b40d513a6146f938f06d760a6181eb6bcf3f2f3a32f67eea4e9d4408d557`）；验证方式：`firmware/manifest.json`
- [x] 3.4 确认 i2cfix 能打印 chip id/init done 和部分有效值；验证方式：`20261208_164400_COM9`
- [x] 3.5 记录 189.30 °C、failed 6/10/1 与再次 reset failed 1；验证方式：`20261208_164400_COM9`、`20261208_165151_COM9`
- [x] 3.6 构建二版 `course_bme280_i2c_run.bin`（154,812 B，SHA-256 `5b3589faed2166297e4590566a0423a389eccf51cb41b31c229cc695b22bc13b`）；验证方式：`firmware/manifest.json`
- [x] 3.7 二版加入短临界区、总线恢复、量程检查；验证方式：`i2creadfix/*.patch` 与源码
- [x] 3.8 只读复核 N>2 尾部双 TDC 与手册图 11-7 的差异；验证方式：`i2creadfix/i2c_application.c` 的 size==3 分支
- [ ] 3.9 按手册图 11-7 修正 N>2 尾部时序；验证方式：补丁 + 新构建 + 代码复核
- [ ] 3.10 对修正版做持续实板采集，确认不再出现 189.30 °C/failed 6/10/1；验证方式：≥10 分钟连续日志与数值范围
- [ ] 3.11 确认 BME280 供电、上拉、地址 0x76/0x77 与 PA8/PC9 接线；验证方式：原理图/万用表/示波器

## 4. 记录与集成

- [x] 4.1 报告 6 正文已写入 Feishu；验证方式：Feishu 文档
- [ ] 4.2 补齐报告 6 的传感器截图/图片；验证方式：Feishu 中不再保留图片 TODO（当前保留）
- [x] 4.3 在 `WORK_STATUS.md` 中按任务链接源码、固件、验证与待办；验证方式：task6 小节四类链接齐全
- [x] 4.4 保留光照/BME280 的短证据与串口会话 ID；验证方式：`evidence.md`
- [x] 4.5 运行 `openspec validate complete-task6-sensors --strict` 并通过；验证方式：退出码 0、无错误（2026-12-08 已通过）
## Workflow follow-up

- 光照和 BME280 持续采集未解决前，task6 保持“部分完成”。
- 报告 6 的图片 TODO 保留；本次不修改 Feishu。
