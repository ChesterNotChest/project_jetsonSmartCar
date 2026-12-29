# 绘图路线自主执行与定点采样

基础设施贡献：**yggdts**；综合集成与 Windows 图形窗口：**chester**。分项署名、原始提交与本次采用内容见 [贡献记录](docs/contributions.md)。

最终交付为单一综合固件 `route_car`。软件全部完成并通过主机测试、ARM 交叉构建与 DSH 复查后集中烧录一次；烧录后 USB 接电脑，打开 Windows Python 窗口，在同一会话中完成首次标定向导、绘制路线、上传执行、路点采样与结果回读。标定参数经显式 `CALIBRATE SAVE` 写入双页 Flash，之后上电自动加载，已保存配置开机即可执行路线。默认保持 USB 连接完成全流程，脱线电池运行作为可选验收。

七个 change 的计划、实现任务与验收任务均列在各自 `tasks.md`；实板测量任务保持未勾选，待集中烧录后按 `docs/acceptance.md` 逐项填写真实数据。

Windows 双击 **`start_ui.cmd`** 打开操作窗口，也可运行 `powershell -ExecutionPolicy Bypass -File .\start_ui.ps1`。当前电脑已准备 `project/.venv`（Python、Tk、pyserial）；在其他电脑先用 Windows Python 运行 `powershell -ExecutionPolicy Bypass -File .\setup_ui.ps1`，自动创建虚拟环境并安装固定依赖。实车路线实验使用 [R3 固件](dist/firmware-r3/route_car.bin)。

本车实测采用 680 mm 等效轮距。R3 镜像和当前控制台的首次标定默认值为 200 mm，固件源码已将默认值更新为 680 mm。标定后先查看“板上等效轮距”。若显示 200 mm，在待机状态下输入 680，点击“试用轮距”，复测转角后再点“保存到 Flash”。

完整软件验证入口为 `powershell -ExecutionPolicy Bypass -File .\verify.ps1`，依次执行 WSL 核心回归、Windows UI 回归、隔离树准备、诊断与发布构建，并生成证据索引。验证结果见 [evidence/acceptance-summary.md](evidence/acceptance-summary.md)。

## 使用流程

1. 软件验证完成后集中烧录最终综合固件：VDD 档烧录，结束切回 GND 档并复位。
2. 连接 USB 串口，打开 Windows 窗口。首次使用按向导完成四轮映射/方向、起动 PWM、直线距离与转向角测量，发送 `CALIBRATE` 动作，`CHECK` 通过后点击“保存标定”执行 `CALIBRATE SAVE`。
3. 复位或重新上电后固件自动加载最新有效标定（`STATUS` 报告 `calibrated=1`），窗口也可用 `CALIBRATE LOAD` 重新加载、`CALIBRATE DEFAULTS` 恢复 RAM 默认值、`CALIBRATE DIAG` 查看保存页、schema、长度、generation、CRC 与故障状态；标定 JSON 作为记录、备份和可选导入恢复路径。
4. 在米制网格中逐点绘制路线；起点固定 `(0, 0)`，为任意点勾选采样并设置 `dwell_ms`。“保存路线”生成本地 JSON；“保存并执行”先保存、再上传、提交并进入 MCU 2 秒倒计时。
5. 默认保持 USB 连接，确认窗口显示已受理 `run_id` 与倒计时；小车逐段停车、转向、直行、到点采样，到终点停车。若开展脱线可选验收，可在 2 秒倒计时内拔线，车辆由电池完成，重连读取同一 `run_id` 结果。
6. 在窗口中读取摘要、采样和编码器估计轨迹，对照尺量/角标记录评价偏差；证据关联 `run_id`、路线 JSON、标定 JSON、固件 hash 与日志 session。

运行状态使用 GND 档。烧录使用课程规定的 VDD 档，烧录结束切回 GND 并复位。串口运行参数为 USART1 PA9/PA10、115200、8N1、无流控。程序 Flash 限制 252 KiB（`0x08000000..0x0803F000`），末两个 2 KiB 页 `0x0803F000`/`0x0803F800` 保留给标定持久化，链接与构建检查阻断镜像越界或重叠。

## 计划入口

- [阶段与依赖](ROADMAP.md)：七个 change、执行次序及完成条件。
- [公共接口与运行约定](docs/contracts.md)：坐标、串口、任务状态、路线与结果模型、`CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 响应、Flash 记录与 CAL1 载荷 schema。
- [课程能力与证据入口](docs/source-map.md)：驱动复用位置、修正来源与板端待测项。
- [测试与实板验收](docs/acceptance.md)：软件检查、集中烧录、首次标定向导、Flash 自动加载、默认 USB 连接与可选脱线验收。

规划选用四轮麦克纳姆底盘，以停车转向后前进的方式执行折线；首轮场地约 2 × 2 米，优先解决四轮驱动一致性与运动精度。MQ-2 和 PM2.5 为基础采样对象。

## OpenSpec

`project/` 是独立的 OpenSpec 根，采用 `spec-driven`。在本目录运行：

```powershell
cd E:\project_jetsonSmartCar\project
openspec list
openspec status --change 01-establish-controller-foundation
openspec validate --all --strict
```

每个 change 含 `proposal.md`、`design.md`、`tasks.md` 与 `specs/<capability>/spec.md`。`openspec/specs/` 随已验收 change 的归档逐步形成基线。

## 交付目录约定

| 路径 | 随阶段交付的内容 |
| --- | --- |
| `firmware/` | 独立课程适配产品、板级驱动、Flash 双页存储、控制/任务/采样代码与构建脚本 |
| `tools/route_editor/` | Tkinter + pyserial 窗口、首次标定向导、持久化/诊断面板及使用说明 |
| `tests/` | 串口解析、Flash 持久化、任务执行、运动算法、窗口交互与历史 USB 回归测试 |
| `examples/` | 版本化路线 JSON、标定 JSON 与示例采样结果 |
| `dist/firmware/` | 综合固件 BIN/ELF/HEX、清单及构建信息 |
| `evidence/` | 主机测试、构建检查、实板测量及日志索引（实板项待验收填写） |

串口日志分析遵循仓库 [Agent Log CLI 流程](../AGENTS.md)。窗口接管串口前释放 VS Code 监视器和烧录软件对该端口的占用。
