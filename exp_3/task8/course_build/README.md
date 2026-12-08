# Task 8 course build scripts

这些脚本只操作任务 8 自己的隔离树和交付目录，不写入 `~/ohos`、其他任务树或课程原附件。

## 文件

| 文件 | 作用 |
| --- | --- |
| `scripts/01_prepare_tree.sh` | 从 `~/ohos` 复制基础源码（排除 `out/.repo/vendor/device`），安装 `exp_2/task2/附件` 的课程 `vendor/device`，校验原文件哈希，应用 3 个补丁，安装任务 8 示例源码。目标树已存在时拒绝覆盖（退出码 3）。 |
| `scripts/02_build_variant.sh <variant> [log]` | 用 `--gn-args task8_demo="<variant>"` 构建一个变体，复制 BIN/ELF/HEX 到 `~/task8-artifacts/<variant>/`，并追加构建摘要到日志。 |
| `scripts/04_build_all.sh` | 依次构建 6 个变体。 |
| `scripts/03_verify_firmware.py` | 对单个 BIN/ELF/HEX 做 21 项静态核验，写 `logs/<variant>.check.json`、`.verify.log`、`.symbols.txt`、`.disassembly.txt`、`.size.txt`、`.header.txt`。 |
| `scripts/05_verify_all.sh` | 对 6 个变体运行核验，然后调用汇总脚本。 |
| `scripts/05_aggregate_checks.py` | 生成 `logs/task8.check.json` 和 `logs/TASK8_CHECK_SUMMARY.txt`。 |
| `scripts/06_package.py` | 复制固件/源码快照，生成每 BIN 的 `.sha256`、`firmware/README.md`、`logs/MANIFEST.json` 和顶层 `SHA256SUMS`。 |
| `patches/0001-heap-size-from-linker.patch` | 单行堆边界修复；CRLF 补丁，使用 `patch -p1 --binary`。 |
| `patches/0002-usart1-pa9-pa10-serial.patch` | USART1 PA9/PA10、115200、轮询发送；移除 USART2/DMA 控制台。该补丁还包含未链接的 `led_demo/main.c` 日志行修改，`01_prepare_tree.sh` 在应用后会从原附件恢复该文件。 |
| `patches/0003-usart1-tx-only-rx.patch` | 仅配置 PA9 为 MUX，PA10 保持输入，关闭接收器。 |

## 环境

- WSL Ubuntu，`~/ohos`、`~/ohos-tools`、Conda `jetson` 已就绪；
- `arm-none-eabi-gcc 10.3.1 20210824`；
- Python 3.10；
- 课程附件位于 `/mnt/e/project_jetsonSmartCar/exp_2/task2/附件`。

## 快速复现

```bash
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/01_prepare_tree.sh
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/04_build_all.sh
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/05_verify_all.sh
/home/chest/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/06_package.py
```

## 边界

- 不连接硬件，不烧录，不打开串口。
- 核验是主机侧静态检查，不代表实板运行结果。
- `01_prepare_tree.sh` 不会覆盖已存在的 `~/ohos-task8-course`；重建前需人工确认并只删除该任务自己的树。
- BIN 含构建元数据，重新构建可能产生不同 SHA-256；以本次交付的 `SHA256SUMS` 为准。
