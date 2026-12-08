# Task 8 patches

这些补丁只应用于任务 8 的隔离树 `~/ohos-task8-course`，不修改课程原附件或 `~/ohos`。
统一使用：

```bash
cd /home/chest/ohos-task8-course
patch -p1 --binary --no-backup-if-mismatch < <patch-file>
```

`--binary` 是必要的：课程 `device` 源码是 CRLF 行尾，补丁的上下文行也保留 CRLF；普通
`patch` 可能报 `different line endings`。

## 0001-heap-size-from-linker.patch

- 文件：`device/soc/artery/at32f4xx/liteos_m/include/target_config.h`
- 改动：1 行
- 原值：`200*1024`
- 新值：`((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))`
- 原文件 SHA-256：`a4e5e193bf2cad8b10ba3a8194c268c9b6300253db43d7b1e1709b467408ad0c`
- 新文件 SHA-256：`3de5c9765b079c838d699e962dd3fc355f7632067fd4231b2dedf085f24baa3a`

## 0002-usart1-pa9-pa10-serial.patch

- 文件：`at32f403a_407_board.h`、`at32f403a_407_board.c`，以及未链接的 `led_demo/main.c`
- 改动：USART2 PD5/PD6 + DMA 控制台改为 USART1 PA9/PA10、115200、轮询发送；移除 USART2 中断/DMA 代码。
- 新 `at32f403a_407_board.h` SHA-256：`357baf7079da69907100d9c9afe744d25b6a05cc5f00856b7952f66c2c0d14a1`
- 新 `at32f403a_407_board.c` SHA-256：`3efd468e70ef3b1183b6becf1bcbe00df995c84abeb49737b546d05499294318`
- 该补丁也带有 LED 示例的日志行修改；`01_prepare_tree.sh` 在应用后从原附件恢复
  `led_demo/main.c`（SHA-256 `16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1`），
  因为任务 8 不链接 LED 示例。

## 0003-usart1-tx-only-rx.patch

- 文件：`at32f403a_407_board.c`
- 改动：只把 PA9 配置为 MUX 推挽输出；PA10 保持复位后的输入状态，`usart_receiver_enable(..., FALSE)`。
- 最终 `at32f403a_407_board.c` SHA-256 与任务三串口版逐字节一致：
  `3efd468e70ef3b1183b6becf1bcbe00df995c84abeb49737b546d05499294318`

## 应用顺序

1. `0001-heap-size-from-linker.patch`
2. `0002-usart1-pa9-pa10-serial.patch`
3. `0003-usart1-tx-only-rx.patch`
4. 恢复未使用的 `led_demo/main.c`
5. 安装任务 8 示例源码与 `BUILD.gn`

以上步骤由 `scripts/01_prepare_tree.sh` 自动执行，并在 `logs/01_prepare_tree.log` 中记录原/最终哈希。
