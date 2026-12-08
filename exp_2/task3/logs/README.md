# 构建与核验日志

| 文件 | 内容 |
| --- | --- |
| `course_full_build.log` | 完整构建输出（已去除 ANSI 颜色，保留全部行） |
| `course_led.build-summary.txt` | 构建结果、固件哈希、18 项检查摘要 |
| `course_led.check.json` | 机器可读检查报告；18 项构建/链接检查通过，但 `overall_status=BUILD_PASS_FLASH_BLOCKED`，含内存审计阻断项 |
| `course_led.memory-audit.log` | 堆大小与链接器 RAM 布局的完整只读审计输出（源码、符号、反汇编、算术） |
| `course_led.memory-audit.json` | 内存审计的机器可读摘要 |
| `course_led.memory-audit-summary.txt` | 内存阻断项的人读摘要 |
| `course_led.header.txt` | `file`、`readelf -h`、镜像头前 16 字节、`strings` |
| `course_led.symbols.txt` | 未剥离 ELF 的 `nm -n` 符号表 |
| `course_led.disassembly.txt` | `led_gpio_config`、`LED_Task`、`MainEntry`、`bsp_led_init/on/off` 反汇编 |
| `course_led.size.txt` | `arm-none-eabi-size` 输出 |
| `build_environment.txt` | 隔离路径、命令、工具链、结果和告警/错误计数 |

本次没有串口、烧录、复位或上板日志，因为明确没有执行硬件操作。18 项构建/链接检查通过不代表固件可烧录；内存审计发现阻断性越界，修复前禁止烧录。
