# 贡献署名

基础设施阶段的贡献署名为 **yggdts**（`yggdts2024@163.com`），对应 `origin/ls` 的原始提交 [`960261d`](https://github.com/ChesterNotChest/project_jetsonSmartCar/commit/960261d)。本次合并保留该提交的作者和完整父链。综合项目的基础层由双方并行实现，重复覆盖的基础工作在下表列为 yggdts 的贡献；当前接口的整合与后续功能由 chester 接续维护。

| 工作范围 | 贡献者 | 原始交付及当前对应位置 |
| --- | --- | --- |
| 独立 `route_car` 产品、应用入口、课程 HAL 配置接入 | **yggdts** | 原始提交中的 `firmware/product/route_car/`、`src/BUILD.gn`、`src/app/route_car_main.c`；当前产品继续对接综合应用 |
| 统一板级初始化、四轮启动停车、PC1 状态灯、PC8 启动高电平 | **yggdts** | `firmware/src/platform/board_init.{c,h}`；本次采用 PC8 提前初始化实现，并补充输出使能前预装高电平检查 |
| 链接符号堆边界、固定线程/队列/互斥量、资源冲突表 | **yggdts** | 原始 `0001-heap-from-linker.patch` 与 `route_car_resources.{c,h}`；当前版本扩展了链接断言、综合应用资源与栈预算 |
| USART1 双向通道、1024 字节 RX 环、错误计数、有界发送 | **yggdts** | 原始 `uart1_port.{c,h}` 与 `0002-usart1-bidirectional.patch`；当前接口采用 TX 环、发送完成计数及综合协议接入 |
| 隔离树准备、ARM 构建、ELF 核验、清单与哈希输出 | **yggdts** | 原始 `prepare_workspace.sh`、`build_route_car.sh`、`verify_foundation.py`、`make_manifest.py`；当前脚本统一了可复现构建、诊断版与历史归档 |
| 基础层主机桩、初始化/串口/资源测试、真实链接器 RAM 超限测试 | **yggdts** | 原始 `tests/foundation/`、`tests/build/`；本次将 `test_ram_overflow.sh` 接入统一验证，增加正常链接对照和证据输出 |
| 基础版固件及基础层硬件验收表 | **yggdts** | [原始固件归档](../dist/firmware/versions/origin-ls-960261d/)、[供电与 USB 验收表](../evidence/hardware/foundation/power_usb.md) |
| 运动闭环、四轮标定、路线任务、定点采样、串口协议、双页 Flash、Windows 图形窗口及综合验证 | **chester** | `firmware/src/motion/`、`mission/`、`sampling/`、`serial/route_service.c`、平台持久化模块与 `tools/route_editor/`；基于课程驱动接入综合工程 |
| 课程温湿度与 GPS 初始工程 | **yggdts** | 原始提交 `7c716db`（task5）、`28a7b34`（task7），已在此前合并中保留作者；后续修补见 `0789097` |

## 本次选择性合入

采用 PC8 的启动高电平处理、真实 ARM 链接器 RAM 超限测试及硬件验收表。基础版 BIN/ELF/HEX/MAP、原始清单和构建记录归档到 `dist/firmware/versions/origin-ls-960261d/`，每个文件的 SHA-256 收录在 `archive_info.json`。

综合版本沿用现有的协议、线程启动门控、编码器强中断、252 KiB 程序区与双页 Flash 分配、栈预算和可复现构建流程。基础版的单槽 TX、EXINT 空处理函数、旧接口主机桩及旧清单生成器保留在原始提交中，便于追溯基础阶段实现。PC1 极性沿用当前课程板实现，PC8 由采样服务在启动后接管。

## 上游来源

OpenHarmony、雅特力 SDK 及课程附件中的驱动、HAL 和模板保留各自原有来源说明。表中的产品和驱动接入贡献按实际适配工作署名。
