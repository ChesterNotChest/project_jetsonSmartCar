# 任务四固件版本

| BIN | 内容与状态 |
| --- | --- |
| `course_motor_run.bin` | USART1 日志、堆边界修正、有效 PWM 通道预检；用户确认创建电机线程成功，三个轮子转动，一个轮子未转 |
| `course_encoder_run.bin` | 对应运行修正版；手转未转动的轮子时，第二编码器通道出现计数 |
| `course_motor_serial.bin`、`course_encoder_serial.bin` | 串口适配后的历史版本，包含后来修正的 OEN 预检阻断 |
| `course_motor_heapfix.bin`、`course_encoder_heapfix.bin` | 课程工程的堆边界修正版，保留用于对照 |
| `course_motor.bin`、`course_encoder.bin` | 初次课程工程构建产物，保留用于对照 |
| `car_motor.bin`、`car_encoder.bin` | 较早独立适配版本，原样保留 |

一次选择一个 BIN 烧录；电机和编码器镜像是独立实验。运行版日志使用 USART1，115200、8N1、无流控。

`course_encoder_run.bin` 当前用于手动转轮观察计数。每圈计数参数和整车轮位对应仍需实板标定。静态排查发现 M2/M3 的 A/B 顺序与原理图不同，影响方向；单轮停转的根因尚未确认。

课程系列已有 ELF、HEX、MAP 已统一收纳到本目录，与各自 BIN 同名。产物清单和校验值见 [manifest.json](manifest.json) 和 [SHA256SUMS](SHA256SUMS)。

- [课程源码](../src-course/)
- [堆边界修正](../heapfix/)
- [USART1 适配](../serialfix/SERIAL_FIX_REPORT.md)
- [OEN 预检修正](../runfix/RUN_FIX_REPORT.md)
- [OpenSpec 工作状态](../../../openspec/WORK_STATUS.md)
