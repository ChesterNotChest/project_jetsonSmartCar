# 提案：任务 2 OpenHarmony 课程附件构建与烧录（事后归类）

## 为什么

课程任务 2 要求搭建 OpenHarmony 轻量系统环境、使用课程附件 `vendor/device` 构建 `HIHOPE-HH-SLHSP104` 固件并完成烧录；用户已实际烧录，并从观察孔看到 LED 频闪。此前该 change 只有附件对比证据，缺少 proposal、design、tasks 与 spec，无法说明“构建了什么、烧了什么、哪些只是用户观察、哪些仍未解决”。

本 change 是 **2026-12-08 事后补记**：先有真实构建、烧录和观察，再补齐 OpenSpec 记录；以下按构建、烧录、观察的顺序陈述。

## 变更内容

- 记录课程附件 798 个文件、旧 ZIP 447 个文件、路径交集为 0，以及按职责映射的 96 对差异；路径差异与内容差异分别记录。
- 记录课程附件产品 `HIHOPE-HH-SLHSP104`、工具链和固件 `HIHOPE-HH-SLHSP104.bin` 的大小与 SHA-256；官方 `at32f403a_demo` 809/809 构建单列为工具链证据。
- 把“用户已烧录、观察孔看到 LED 频闪”标为 **用户实板确认**；串口日志未保存。
- 完整 MCU 型号、Flash 容量、选项字节、原固件回读备份均为未决项；恢复条件未满足。
- 记录 task2 与 task3/task4 的产物边界：历史 `car_*`、课程 LED/电机产物归入其它任务。

## 能力

### 新增能力

- `course-task2-openharmony-build-flash`：规定任务 2 的课程附件输入、构建产物、用户烧录观察、证据分类和未决硬件条件。

### 修改能力

- 无。

## 影响

- 记录与证据摘要位于 `openspec/changes/complete-task2-openharmony-build-flash/`。
- 课程附件、`exp_2/task2/firmware`、工具链和构建产物保持原样。
- 后续工作：补齐串口、型号与备份证据。
