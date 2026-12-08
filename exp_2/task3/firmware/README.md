# 任务三固件版本

| BIN | 内容与已有验证 |
| --- | --- |
| `course_led_heapfix.bin` | 课程 LED 工程，堆大小改为链接器边界之差，已完成构建与静态核查 |
| `course_led_serial.bin` | 在课程工程及堆边界修正基础上适配 USART1 日志，已完成构建 |
| `course_led.bin` | 最初按课程附件构建的版本，保留固定 200 KiB 堆配置，作为历史产物保存 |
| `car_led.bin` | 较早的独立适配版本；用户确认烧录后 LED 工作 |

课程 LED 为 PC1，高电平点亮，亮灭各约 500 ms。原始版本的堆边界问题及修正依据见 [COURSE_LED_HEAPFIX.md](../COURSE_LED_HEAPFIX.md)。

BIN、已有 ELF 和 HEX 均保留在本目录，旧文件没有被新版本覆盖。[manifest.json](manifest.json) 与 [SHA256SUMS](SHA256SUMS) 校验这些产物。

[构建脚本](../course_build/) 从独立 OpenHarmony 工作树及课程附件准备工程；完整课程附件单独提供。[OpenSpec 状态](../../../openspec/WORK_STATUS.md) 记录已完成工作与实板证据。
