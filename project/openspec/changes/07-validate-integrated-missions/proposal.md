# Proposal

## Why

01–06 分别交付控制器基础、轮运动、串口路线服务、折线任务执行、路点采样和 Python 路线窗口；项目需要把这些阶段汇入单一 `route_car` 综合固件和可复现交付包。软件全部实现并通过主机测试、ARM 构建与 DSH 复查后集中烧录一次；烧录后 USB 接电脑打开 Windows 窗口，完成首次标定向导、显式 `SAVE` 与重启自动加载、绘制保存路线、上传执行、路点采样和结果回读。默认保持 USB 连接完成全流程，脱线电池运行为可选验收；实板测量保留为待验收任务并按验收文档填写真实数据。

## What Changes

- 汇总 01–06 的源码与构建入口，生成单一 `route_car` 综合产品；保留课程源码与既有固件，输出 `dist/firmware/` 下的 BIN/ELF/HEX、清单、哈希与构建信息；程序镜像限制在 252 KiB，保留末两个 2 KiB 页用于标定双页 Flash。
- 建立统一主机测试与构建检查：协议编解码/重试/断连、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG`、双页 Flash 失败保留旧页与启动自动加载、路线任务执行、采样与结果分页、窗口首次向导/启动/诊断/历史 USB 回归与模拟串口端到端；检查堆边界、USART1 PA9/PA10、中断向量、RAM 静态占用、Flash 252 KiB 上限/保留页和镜像哈希。
- 提供版本化 `examples/` 路线、标定与采样结果示例，按 `docs/contracts.md` 校验字段、单位、范围、CRC、CAL1 载荷与 Flash 记录 schema。
- 软件全部验证并经 DSH 复查后集中烧录最终综合镜像一次；按 `docs/acceptance.md` 执行实板综合验收：首次标定向导（轮/距离/角）、显式 `SAVE` 与复位自动加载、1 米直线与 90° 转角各五次测量、直线/L 形/方形路线、MQ-2/PM2.5 路点采样、错误质量与容量边界、默认 USB 保持连接的结果回读，以及可选脱线执行。
- 归集主机测试、交叉编译、实板待验收任务、日志索引与现场条件到 `evidence/`，记录固件 hash、标定参数、Flash generation、地面与负载条件，形成可追溯交付记录。
- 核对 01–06 的接口、资源表和公共协议实现与 `docs/contracts.md`（含 DIAG/持久化扩展）一致；合同差异记录在验收证据中并向公共合同维护方提出修改意见。

## Capabilities

### New Capabilities

- `integrated-mission-delivery`: 综合固件构建与交付包清单、单次集中烧录、首次标向导与 Flash 自动加载、端到端验证、默认 USB 与可选脱线实板验收、尺量指标记录、证据归集与可追溯性。

### Modified Capabilities

- 无。

## Impact

- 依赖 01–06 全部 capability 与交付物，覆盖 `firmware/`、`tools/route_editor/`、`tests/`、`examples/`、`dist/firmware/`、`evidence/`；Flash 双页后端由父代理软件实现并在本 change 集中构建与验收。
- 软件验证与实板验收分开记录：主机测试/ARM 构建/DSH 复查通过后集中烧录最终综合镜像一次；实板测量任务保持未勾选，待执行后填写真实数据，记录与课程历史固件分离，课程目录和其他历史产物保持不变。
