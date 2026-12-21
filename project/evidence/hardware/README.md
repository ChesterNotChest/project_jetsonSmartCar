# 首次实板验收入口

按 `../../docs/acceptance.md` 依次记录：

1. `foundation/`：固件 SHA-256、MCU 料号、VDD 烧录/GND 运行、USB 供电/复位与 DTR/RTS 行为。
2. `calibration/`：四轮物理映射、方向、阈值、counts_per_m、距离/转角测量、CHECK/SAVE 和复位 DIAG。
3. `motion/`：连续五次 1 米/90° 测量、无计数保护与控制周期。
4. `serial/`：命令/响应、STOP、重连及串口压力下的周期和溢出计数。
5. `missions/`：直线/L/方形路线、run_id、任务终态、轨迹与连续任务记录。
6. `sampling/`：传感器原始值/换算值/质量、PC8 波形及故障策略。
7. `editor/`：首次向导、路线绘制/上传/执行、结果表与叠图截图。

每条实测记录关联固件 hash、标定版本与 Flash generation、路线 JSON、run_id、日志 session 和图片路径。串口日志通过仓库 AGENTS.md 中的 Agent Log CLI 读取，窗口、烧录软件与监视器切换时先释放端口。
