# 证据摘要：task2

> 只保留可复核的短事实；原始串口 logs、反汇编/符号转储和重复产物不进入公开链接。

## 1. 课程附件与旧 ZIP

| 项目 | 新课程附件 | 旧 ZIP |
| --- | ---: | ---: |
| 文件数 | 798（vendor 603 / device 195） | 447 |
| 路径交集 | 0 | 0 |
| 职责映射 | 96 对 | 96 对 |
| 字节完全相同 | 1 对 | — |
| 仅换行差异 | 9 对 | — |
| 内容不同 | 86 对 | — |

来源：`evidence/attachment-comparison.json`（2026-12-01 只读审计）。该 JSON 还记录了产品重命名、OpenHarmony 3.2/4.1 声明混用、Hi3861 HUKS/mbedtls 跨 SoC 路径、`AT32F403AxC_FLASH.ld` 名称/容量差异、默认 demo 是 `led_demo` 而非 Hello World 等未决项。

## 2. 构建与工具链

| 证据 | 结果 |
| --- | --- |
| 官方 `at32f403a_demo` 干净构建 | 809/809，退出 0；BIN 135,320 B；SHA-256 `6cb31633705b63300e33875c19ace405fa6f28e092c39314ead8f5e103378cb2` |
| 课程产品 BIN | `exp_2/task2/firmware/HIHOPE-HH-SLHSP104.bin`，148,780 B；SHA-256 `d045636706ae3630bdbcce5c8e414d93a966b61a2fdee5fbec847432f4326e75` |
| 工具链 | Ubuntu 24.04 WSL2、ARM GCC 10.3-2021.10、Clang 15.0.4、GN 20240115、Ninja 1.11.0、Python 3.10 |
| 课程产品完整构建日志 | 未保留在任务目录（证据缺口） |

## 3. 用户实板事实

- 用户已烧录课程附件 `HIHOPE-HH-SLHSP104.bin`。
- 用户从观察孔看到 LED 频闪。
- 该次烧录的验收范围限于用户观察；串口 `led on/off` 和 500 ms 测量未记录。

## 4. 未决项

- 完整 MCU 型号、Flash/RAM 容量、选项字节。
- 原固件可恢复备份与回读校验。
- ROM ISP 8E1 参数、访问保护状态。
- 观察孔 LED 与 PC1 的电气对应关系。
- 课程产品完整构建日志、串口启动日志。
