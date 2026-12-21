# Tasks

## 1. 串口收发与协议软件

- [x] 1.1 在 `firmware/src/serial/` 读取 01 的 uart1_port 环形缓冲和溢出计数，接入协议解析线程；用逐字节输入测试及超长帧后恢复测试验证。
- [x] 1.2 实现 v1 帧编码、CRC、字段边界和 CRLF 兼容；C/Python 共用固定向量验证分包、粘包、坏 CRC、负数和整数溢出。
- [x] 1.3 改造 TX 有界队列及 ACK 发送完成通知，缩短旧 printf 关中断路径；测试 500 ms 发送超时、遥测丢弃计数与 STOP 优先路径。
- [x] 1.4 补齐所有响应、分页记录和错误码的固定字段表与测试向量到 `tests/protocol/fixtures/`；检查最长合法帧 ≤256 字节，窗口模拟端解析通过。
- [x] 1.5 为 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 增加请求编码与响应字段固定向量（含 `SAVE|generation|calibrated`、`LOAD|generation|calibrated`、`DEFAULTS|0`、`DIAG` 的 `crc32` 8 位大写十六进制与无有效页 `slot=-1`/`length=0`/`generation=0`、字段顺序、错误码 `NO_SAVED`/`FLASH_IO`/`INCOMPLETE`/`FAULT`/`BUSY`/`RANGE`/`BAD_ACTION`），用 C/Python 共用测试核对最长帧 ≤256 字节与字段逐项一致；结果保存到 `evidence/host/protocol/`。

## 2. 路线与会话软件

- [x] 2.1 实现 staging/active 双缓冲和点位 bitset；验证乱序点、重传、缺点、冲突点、30 秒暂存过期及失败保留旧路线。
- [x] 2.2 实现规范 little-endian 路线 CRC 和原子 COMMIT；测试 C/Python CRC 一致、提交重试及运行中 BUSY。
- [x] 2.3 实现会话绑定、请求完整输入缓存与高水位；测试同请求同内容、异内容冲突、超出缓存过期及复位重新绑定。
- [x] 2.4 实现 route_id/run_id 高水位和同次执行去重；测试 ACK 丢失重试、终态重试、新 run_id 执行和旧 ID 重放。
- [x] 2.5 编写串口 API 使用说明和模拟下位机入口；用文档示例完成上传、提交和状态查询。

## 3. 启动、停止与回读软件

- [x] 3.1 在运动线程接入受理、ACK 发送完成及 2000 ms 截止时间；使用虚拟时钟验证 1999/2000 ms、tick 回绕、重复请求和 ACK 失败停车。
- [x] 3.2 接入 STOP 原子通道和倒计时取消；在满命令队列、满 TX 队列及 pending_ack 状态验证下一控制周期停车。
- [x] 3.3 实现 STATUS 和 RESULT 分页快照；测试空结果、越界页、同 run_id 重连、结果版本变化和容量上限。
- [x] 3.4 连接 02 的 CALIBRATE 处理（含 `SAVE/LOAD/DEFAULTS/DIAG` 响应与请求缓存）和 04/05 的任务/结果接口；用模拟服务验证所有命令、重试幂等、待机停车约束、`SAVE` 的 `INCOMPLETE`/`FAULT` 与 `LOAD` 的 `NO_SAVED`/`FLASH_IO` 错误归一化及忙状态，保存 `evidence/host/protocol/` 报告。
- [x] 3.5 编写历史 USB 与默认连接回归测试：模拟默认 USB 保持连接完成 OPEN/STATUS/标定/路线/结果，以及可选脱线分支、端口打开 DTR/RTS、USB 插拔、同/异/空 token 重连与 MCU 复位；验证复位后路线清空、Flash 标定自动加载使 `calibrated=1`、窗口无需重传标定且同 run_id 结果可读，保存日志到 `evidence/host/protocol/`。

## 4. 交叉编译与实板

- [x] 4.1 在 01 独立产品编译协议模块；检查 ELF 的 USART1 接收 ISR、环形缓冲、静态队列及堆/栈边界，保存构建证据。
- [ ] 4.2 在 GND 档双向串口测试 OPEN/STATUS、错帧、提交与重复 EXECUTE；日志关联请求号和 run_id。
- [ ] 4.3 实板量测串口压力下控制周期与编码器计数，核对最大周期、溢出计数及 STOP 响应，记录 `evidence/hardware/serial/`。
- [ ] 4.4 在集中烧录后的实板默认保持 USB 连接检查 2 秒倒计时、执行与结果回读，并在可选脱线验收中检查电池供电拔线继续、接回同 run_id 回读与复位待机；保存窗口回执、Agent Log CLI session 索引和测量记录。
- [ ] 4.5 在实板通过串口/窗口验证 `CALIBRATE SAVE` 响应（`SAVE|generation|calibrated`）与 `DIAG` 字段、写失败模拟返回 `FLASH_IO` 且保留旧页、无记录 `LOAD` 返回 `NO_SAVED`、`LOAD`/`DEFAULTS` 语义、复位后自动加载 `calibrated=1` 与历史 USB 回归（DTR/RTS、插拔、重开端口）；保存请求响应日志与 session 索引到 `evidence/hardware/serial/`。
