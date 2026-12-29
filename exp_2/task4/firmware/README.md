# 任务四固件版本

| BIN | 内容与状态 |
| --- | --- |
| `course_motor_ls.bin` | 四路电机依次对应左前、左后、右前、右后。启动后自动驱动四轮，每 50 ms 更新一次控制量。实车运行通过。 |
| `course_encoder_ls.bin` | 电机输出置零，手动转轮，串口每秒按相同顺序输出 raw 和 rps_milli。实车运行通过。 |
| `course_motor_run.bin` | USART1 日志、堆边界修正、有效 PWM 通道预检；用户确认创建电机线程成功，三个轮子转动，一个轮子未转 |
| `course_encoder_run.bin` | 对应运行修正版；手转未转动的轮子时，第二编码器通道出现计数 |
| `course_motor_serial.bin`、`course_encoder_serial.bin` | 串口适配后的历史版本，包含后来修正的 OEN 预检阻断 |
| `course_motor_heapfix.bin`、`course_encoder_heapfix.bin` | 课程工程的堆边界修正版，保留用于对照 |
| `course_motor.bin`、`course_encoder.bin` | 初次课程工程构建产物，保留用于对照 |
| `car_motor.bin`、`car_encoder.bin` | 较早独立适配版本，原样保留 |

一次选择一个 BIN 烧录；电机和编码器镜像是独立实验。运行版日志使用 USART1，115200、8N1、无流控。

修正版采用原车 iCar 的电机通道及综合项目的编码器引脚，沿用堆边界修正和 USART1 日志配置。2026-12-29 两份固件分别通过实车测试。烧录前架空四轮，电机程序的首个非零控制量对应 2001/4000 的脉冲宽度。手动转轮测速时，每圈理论计数为 1232。历史版本与当时的观测结果见上表。

课程系列已有 ELF、HEX、MAP 已统一收纳到本目录，与各自 BIN 同名。产物清单和校验值见 [manifest.json](manifest.json) 和 [SHA256SUMS](SHA256SUMS)。

- [课程源码](../src-course/)
- [堆边界修正](../heapfix/)
- [USART1 适配](../serialfix/SERIAL_FIX_REPORT.md)
- [OEN 预检修正](../runfix/RUN_FIX_REPORT.md)
- [OpenSpec 工作状态](../../../openspec/WORK_STATUS.md)
