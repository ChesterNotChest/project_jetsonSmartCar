# Tasks

> 本清单是 2026-12-08 事后回填。已勾选项表示**真实发生并有文件/用户事实支撑**，不是“原计划已完成”。原 60 项规划中大量“将来做”的条目已按实际结果替换。

## 1. 源码与输入

- [x] 1.1 盘点课程附件 798 个文件，确认 `device/soc/artery/at32f4xx` 与 `vendor/hihope/HIHOPE-HH-SLHSP104` 路径；验证方式：附件文件数与路径存在
- [x] 1.2 确认 `demo/led_demo` 实际包含 `main.c`、`bsp_led.c`、`bsp_led.h`、`BUILD.gn`；验证方式：逐文件存在且哈希与 `COURSE_LED_REBUILD.md` 一致
- [x] 1.3 纠正旧 proposal 的“缺 main.c”判断，记录本次未补写、未修改课程 LED 源码；验证方式：源码哈希与附件一致
- [x] 1.4 保留旧 `thread_demo` 片段作为对照并说明其不完整；验证方式：文档明确它未用于本次构建
- [x] 1.5 建立隔离工作树 `~/ohos-task3-course`，不写 `~/ohos`；验证方式：构建日志路径均在隔离树

## 2. 构建与静态检查

- [x] 2.1 使用课程 `vendor/device` 构建 `HIHOPE-HH-SLHSP104`；验证方式：835/835、退出码 0，结果见 `COURSE_LED_REBUILD.md`
- [x] 2.2 归档 `course_led.bin/.elf/.hex` 与构建结果；验证方式：文件存在且大小/哈希与 `firmware/SHA256SUMS` 一致
- [x] 2.3 记录 BIN 148,780 字节、SHA-256 `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427`；验证方式：`Get-FileHash`/`sha256sum`
- [x] 2.4 完成 18/18 静态检查：镜像头、初始 SP、复位向量、ARM 架构、PC1 符号、LED 任务、GN/链接、来源哈希；验证方式：`COURSE_LED_REBUILD.md` 的检查摘要与 `firmware/manifest.json`
- [x] 2.5 核对 `bsp_led_init/on/off`、`LED_Task`、`MainEntry` 反汇编；验证方式：`COURSE_LED_REBUILD.md` 的符号/反汇编摘要
- [x] 2.6 核对 tick 频率 1000 Hz、500 tick = 500 ms；验证方式：`target_config.h` 与反汇编
- [x] 2.7 核对 `board_guard` 未引入、`at32_board_init()` 未抢占 PC1；验证方式：源码/符号检查，旧 AT-START guard 未复用

## 3. 内存审计与堆修复

- [x] 3.1 审计基础镜像的 `__heap_start`、`__heap_end`、`__stack_limit`、`_estack`；验证方式：`course_led.memory-audit.json/log`
- [x] 3.2 确认固定 200 KiB 堆从 `0x20001cf0` 起算越过 RAM 顶端 113,904 字节；验证方式：审计日志中的地址差
- [x] 3.3 将 `LOSCFG_SYS_HEAP_SIZE` 改为链接边界差值，生成最小补丁；验证方式：`patches/0001-liteos-heap-size-from-linker.patch`
- [x] 3.4 重建 `course_led_heapfix.bin`（148,956 B，SHA-256 `8645ab9ac0b1371fa69f240f32e46da927b99e33e4dc4f86336a943b2f322574`）；验证方式：构建日志退出 0
- [x] 3.5 复核修复版堆范围 `0x20001cf0..0x20016000`、82,704 B，末尾节点在边界内；验证方式：`COURSE_LED_HEAPFIX.md` 与 `firmware/manifest.json`
- [x] 3.6 把基础 `course_led.bin` 标记为禁止烧录，修复版仍需实板验证；验证方式：`firmware/README.md` 与 `COURSE_LED_HEAPFIX.md` 的边界说明

## 4. 实板证据

- [x] 4.1 记录用户已烧 `car_led.bin` 成功；验证方式：用户明确确认（标为用户实板事实）
- [x] 4.2 确认 `car_led.bin` 为历史 `openharmony-car` 产物，不是课程 LED 修复版；验证方式：大小 135,320 B、SHA-256 `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c`
- [x] 4.3 保留 `car_led.bin`、`course_led.*`、`course_led_heapfix.*`、串口版产物，不覆盖；验证方式：`firmware/` 清单与 SHA256SUMS
- [ ] 4.4 烧录 `course_led_heapfix.bin` 并记录工具/端口/地址/完成状态；验证方式：烧录日志或工具截图（当前没有）
- [ ] 4.5 观察课程 LED 是否以约 500 ms 交替亮灭并记录照片/视频；验证方式：带时间戳的现场记录（当前没有课程 LED 记录）
- [ ] 4.6 从 CH340 串口捕获 `led on/off`；验证方式：Agent Log CLI 会话中含成对输出（当前没有）
- [ ] 4.7 解决 `printf` 的 USART2 PD5/PD6 与 CH340 USART1 PA9/PA10 路径差异；验证方式：明确改 USART1 或从 USART2 引出，并有回环/抓包证据

## 5. 烧录门禁与恢复

- [ ] 5.1 确认完整 MCU 型号、Flash/RAM 容量和选项字节；验证方式：芯片印字/Bootloader ID/选项字节记录
- [ ] 5.2 建立可恢复原固件备份并回读校验；验证方式：`backups/YYYY-MM-DD/...` 下固件、SHA-256 与回读记录
- [ ] 5.3 确认 1024 字节线程栈余量与堆/栈实际占用；验证方式：栈水位或运行时测量
- [ ] 5.4 记录实际 tick 频率、500 ms 误差和掉电重启行为；验证方式：串口/示波器/现场记录

## 6. 记录与集成

- [x] 6.1 更新 proposal/design，明确“附件实际有 main.c、未补写”的事后纠正；验证方式：本目录文档
- [x] 6.2 在 `WORK_STATUS.md` 中按任务链接源码、固件、验证与待办；验证方式：task3 小节四类链接齐全
- [x] 6.3 保留构建/堆修复短证据，不复制原始大日志；验证方式：`evidence.md` 与现有报告链接
- [x] 6.4 运行 `openspec validate complete-task3-led-control --strict` 并通过；验证方式：退出码 0、无错误（2026-12-08 已通过）
## Workflow follow-up

- 课程 LED 修复版上板、串口路径和 500 ms 实测完成前，task3 保持“部分完成”。
- 基础镜像禁止烧录的说明与未决硬件条件保留。
