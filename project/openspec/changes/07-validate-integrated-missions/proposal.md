# Proposal

## Why

01–06 分别交付控制器基础、轮运动、串口路线服务、折线任务执行、路点采样和 Python 路线窗口；项目需要把这些阶段汇入单一 `route_car` 固件和可复现交付包，并用主机测试与实板记录证明“绘制 → 保存 → 上传 → 2 秒倒计时 → 脱线执行 → 终点停车 → 接回读取结果、采样与轨迹”的完整闭环及尺量指标。

## What Changes

- 汇总 01–06 的源码与构建入口，生成单一 `route_car` 产品；保留课程源码与既有固件，输出 `dist/firmware/` 下的 BIN/ELF/HEX、清单、哈希与构建信息。
- 建立统一主机测试与构建检查：协议编解码/重试/断连、路线任务执行、采样与结果分页、窗口交互与模拟串口端到端；检查堆边界、USART1 PA9/PA10、中断向量、RAM 静态占用和镜像哈希。
- 提供版本化 `examples/` 路线与采样结果示例，按 `docs/contracts.md` 校验字段、单位、范围与 CRC。
- 按 `docs/acceptance.md` 执行实板综合验收：架空与低速标定、1 米直线与 90° 转角各五次测量、直线/L 形/方形路线自主运行与停车、MQ-2/PM2.5 路点采样、错误质量与容量边界、2 秒倒计时脱线执行、接回串口结果回读。
- 归集主机测试、交叉编译、实板测量、日志索引与现场条件到 `evidence/`，记录固件 hash、标定参数、地面与负载条件，形成可追溯交付记录。
- 核对 01–06 的接口、资源表和公共协议实现与 `docs/contracts.md` 一致；合同差异记录在验收证据中并向公共合同维护方提出修改意见。

## Capabilities

### New Capabilities

- `integrated-mission-delivery`: 综合固件构建与交付包清单、端到端验证、实板综合验收、尺量指标记录、证据归集与可追溯性。

### Modified Capabilities

- 无。

## Impact

- 依赖 01–06 全部 capability 与交付物，覆盖 `firmware/`、`tools/route_editor/`、`tests/`、`examples/`、`dist/firmware/`、`evidence/`。
- 综合验收在实板执行，记录与课程历史固件分离；课程目录和其他历史产物保持不变。
