# Tasks

> 本清单是 2026-12-08 事后回填。已勾选项表示**真实发生并有文件/用户事实支撑**，不是“计划已完成”。

## 1. 输入与附件核对

- [x] 1.1 盘点课程附件，确认 `vendor/` 603 个、`device/` 195 个、合计 798 个文件；验证方式：与 `evidence/attachment-comparison.json` 的 `new_attachment.file_count` 一致
- [x] 1.2 盘点旧 ZIP 447 个文件并确认两边规范化路径交集为 0；验证方式：附件对比 JSON 的 inventory/comparison 字段
- [x] 1.3 按职责映射 96 对，记录 1 对字节相同、9 对仅换行差异、86 对内容不同；验证方式：附件对比 JSON 的 `key_differences` 与映射统计
- [x] 1.4 记录新附件产品名 `HIHOPE-HH-SLHSP104`、SoC `artery/at32f4xx`、板级 `hihope/slhsp104`；验证方式：产品 `config.json` 与板级 `config.gni`

## 2. 构建与产物

- [x] 2.1 使用课程附件 `vendor/device` 构建课程产品，保留 `HIHOPE-HH-SLHSP104.bin`；验证方式：文件存在且大小为 148,780 字节
- [x] 2.2 计算并记录课程产品 BIN 的 SHA-256；验证方式：`d045636706ae3630bdbcce5c8e414d93a966b61a2fdee5fbec847432f4326e75`
- [ ] 2.3 补齐这次课程产品构建的完整构建日志、构建命令和退出码；验证方式：日志包含 `HIHOPE-HH-SLHSP104 build success` 与真实工作树路径（当前任务目录未保留）
- [x] 2.4 记录官方 `at32f403a_demo` 的 809/809 干净构建作为工具链证据，并与课程产品分开；验证方式：`TOOLCHAIN_AUDIT.md` 与 135,320 字节 BIN 的 SHA-256
- [ ] 2.5 对课程产品 BIN 做可复现的镜像头/向量/符号复核并保存报告；验证方式：初始 SP、复位向量、ELF 架构、关键符号均有机器可读结果（当前只有 BIN 与工具链证据）

## 3. 烧录与观察

- [x] 3.1 记录用户已烧录课程附件固件；验证方式：用户明确确认（本记录标为用户实板事实）
- [x] 3.2 记录用户从观察孔看到 LED 频闪；验证方式：用户明确观察，文档标注“非串口日志”
- [ ] 3.3 记录烧录工具、端口、写入地址、完成状态与回读/等价校验；验证方式：烧录日志或工具截图（当前未保存）
- [ ] 3.4 抓取一次应用串口启动日志与 `led on/off` 输出；验证方式：Agent Log CLI 会话中含启动行和成对 LED 行（当前没有）
- [ ] 3.5 记录频闪周期、持续时间和观察照片/视频；验证方式：带时间戳的照片/视频与现场记录（当前只有用户口述现象）

## 4. 未决硬件条件

- [ ] 4.1 读取完整 MCU 型号、Flash/RAM 容量和选项字节；验证方式：芯片印字/Bootloader ID/选项字节读取记录
- [ ] 4.2 建立可恢复的原固件回读备份并做 SHA-256/回读校验；验证方式：`backups/YYYY-MM-DD/...` 下的固件、哈希与回读记录
- [ ] 4.3 确认 ROM ISP 的 115200 8E1 参数与访问保护状态；验证方式：Bootloader 识别会话或工具记录
- [ ] 4.4 在完整型号、容量和备份满足后，重新评估 task2 的烧录门禁；验证方式：门禁清单逐项有证据，未满足项保持关闭

## 5. 记录与集成

- [x] 5.1 写明 task2 与 task3/task4 的产物隔离，避免历史 `car_*` 冒充本次构建；验证方式：proposal/design/WORK_STATUS 均有隔离说明
- [x] 5.2 在 `WORK_STATUS.md` 中按任务链接源码、固件、验证与待办；验证方式：task2 小节四类链接齐全
- [x] 5.3 保留附件对比 JSON 与短证据摘要；验证方式：`evidence/attachment-comparison.json` 与 `evidence.md` 存在
- [x] 5.4 运行 `openspec validate complete-task2-openharmony-build-flash --strict` 并通过；验证方式：退出码 0、无错误（2026-12-08 已通过）
## Workflow follow-up

- 待补齐构建日志、串口日志和硬件型号/备份后，再评估是否把本 change 从“事后记录”推进到“验收完成”。
