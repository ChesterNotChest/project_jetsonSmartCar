# 绘图路线自主执行与定点采样

在 Windows Python 窗口的米制网格中绘制折线路线，选择采样点，点击“保存并执行”。AT32 确认接收完整任务后开始 2 秒倒计时；拔掉 USB，车辆依靠自身电池、编码器和 OpenHarmony LiteOS-M 完成转向、前进、停车与定点采样。重新接回串口后，可读取任务结果和估计轨迹。

当前交付为完整项目计划，七个 change 的实现任务均列在各自 `tasks.md`。固件、窗口程序与实板验收由这些 change 逐步交付。

## 使用流程

1. 车身摆在标记原点，车头朝网格 +Y，连接 USB 串口。
2. 在网格中逐点绘制路线；起点固定 `(0, 0)`，为任意点勾选采样。
3. “保存路线”生成本地 JSON；“保存并执行”先保存、再上传、确认、启动倒计时。
4. 确认窗口显示下位机已接受执行，倒计时期间拔线；小车逐段停车、转向、直行，到终点停车。
5. 接回串口，读取结果、采样和编码器估计轨迹，结合尺量结果评价偏差。

运行状态使用 GND 档。烧录使用课程规定的 VDD 档，烧录结束切回 GND 并复位。串口运行参数为 USART1 PA9/PA10、115200、8N1、无流控。

## 计划入口

- [阶段与依赖](ROADMAP.md)：七个 change、执行次序及完成条件。
- [公共接口与运行约定](docs/contracts.md)：坐标、串口、任务状态、路线与结果模型。
- [课程能力与证据入口](docs/source-map.md)：驱动复用位置、修正来源与板端待测项。
- [测试与实板验收](docs/acceptance.md)：软件检查、运动标定和脱线运行记录。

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
| `firmware/` | 独立课程适配产品、板级驱动、控制与任务代码、构建脚本 |
| `tools/route_editor/` | Tkinter + pyserial 窗口及使用说明 |
| `tests/` | 串口解析、任务执行、运动算法与窗口交互测试 |
| `examples/` | 版本化路线 JSON 与示例采样结果 |
| `dist/firmware/` | 综合固件 BIN/ELF/HEX、清单及构建信息 |
| `evidence/` | 主机测试、构建检查、实板测量及日志索引 |

串口日志分析遵循仓库 [Agent Log CLI 流程](../AGENTS.md)。窗口接管串口前释放 VS Code 监视器和烧录软件对该端口的占用。
