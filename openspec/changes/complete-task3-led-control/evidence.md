# 证据摘要：task3

## 1. 构建与静态

| 项目 | 结果 |
| --- | --- |
| 产品 | `HIHOPE-HH-SLHSP104` |
| 构建 | 835/835，退出码 0，耗时约 13 s |
| 静态检查 | 18/18 |
| 基础 BIN | `course_led.bin`，148,780 B，SHA-256 `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427` |
| 基础镜像状态 | 固定 200 KiB 堆越界，禁止烧录 |
| 堆修复版 | `course_led_heapfix.bin`，148,956 B，SHA-256 `8645ab9ac0b1371fa69f240f32e46da927b99e33e4dc4f86336a943b2f322574` |
| 修复后堆 | `0x20001cf0..0x20016000`，82,704 B |

关键来源：`COURSE_LED_REBUILD.md`、`COURSE_LED_HEAPFIX.md`、`firmware/manifest.json`、`firmware/SHA256SUMS`。

## 2. 源码事实

- 课程附件 `demo/led_demo` 已有 `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn`。
- 本次构建未修改课程 LED 源码；旧 proposal 的“缺 main.c”判断已纠正。
- `LED_Task` 为 `bsp_led_on → printf("led on") → osDelay(500) → bsp_led_off → printf("led off") → osDelay(500)` 循环；tick 1000 Hz 时为 500 ms。
- PC1 高电平点亮、低电平熄灭；初始化后输出低电平。

## 3. 用户实板事实

- 用户已烧 `car_led.bin` 成功；该文件 135,320 B，SHA-256 `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c`。
- `car_led.bin` 是历史 `openharmony-car` 产物，不是 `course_led_heapfix.bin`。
- 没有课程 LED 修复版的烧录、频闪测量或串口 `led on/off` 记录。

## 4. 未决项

- 课程 LED 修复版是否烧录/运行、是否 500 ms 交替。
- CH340 USART1 PA9/PA10 与课程 BSP USART2 PD5/PD6 的路径差异。
- 完整 MCU 型号、Flash 容量、原固件备份、选项字节。
- 1024 字节线程栈余量、实际 tick 误差、掉电重启行为。
