# Task 8 logs

所有日志均为**主机侧构建/静态核验**日志；没有串口日志，没有硬件交互。

| 文件 | 内容 |
| --- | --- |
| `01_prepare_tree.log` | 隔离树创建、课程 `vendor/device` 安装、原/最终哈希校验、补丁应用、边界检查。 |
| `task8_<demo>.build.log` | 单个变体的完整 `build.py`/GN/ninja 输出，含 `BUILD_EXIT_CODE=0`、BIN/HEX/ELF 哈希、构建耗时。 |
| `task8_<demo>.verify.log` | 21 项静态检查的逐项 PASS/FAIL 与摘要。 |
| `task8_<demo>.check.json` | 机器可读检查报告：符号、串口配置、堆边界、BIN/ELF/HEX 哈希。 |
| `task8_<demo>.symbols.txt` | `arm-none-eabi-nm -n` 完整符号表。 |
| `task8_<demo>.disassembly.txt` | UART、`main`、`OsMemSystemInit` 及示例函数的反汇编。 |
| `task8_<demo>.size.txt` | `arm-none-eabi-size` 输出。 |
| `task8_<demo>.header.txt` | 向量表与 BIN/ELF/HEX 基本信息。 |
| `task8.check.json` | 六变体汇总（126 项检查、构建状态、堆大小、SHA）。 |
| `TASK8_CHECK_SUMMARY.txt` | 六变体表格摘要。 |
| `MANIFEST.json` | 交付固件清单（由打包脚本生成）。 |

## 说明

- 构建日志中的 `[OHOS INFO]`/`[OHOS WARNING]` 是课程构建系统的提示；编译器诊断统计为 0。
- `Cost time` 是当前变体增量构建的耗时；首次全量构建约 18 秒。
- 检查报告中的地址和堆边界只对本次构建的 ELF 有效；重新构建可能因构建元数据变化而不同。
- 未执行 `sha256sum -c SHA256SUMS` 以外的运行时验证。
