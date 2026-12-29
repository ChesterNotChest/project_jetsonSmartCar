# 软件交付验收摘要

路线控制、标定持久化、采样、串口协议与 Windows 窗口已完成软件验证。

- WSL 核心验证：12 类全部通过。
- Windows UI：144 项，退出码 0。
- 真实 C 进程与 Python 控制器的首次连接、Flash 恢复、执行和分页结果回读已纳入核心验证。
- 诊断镜像与发布镜像分别经过 ARM 构建和 ELF 校验。
- 发布 BIN SHA-256：`9fed68f5a54ba0e81799dd2ea82183b6d02cfb9c462a8a95017b59735255eb2b`。

## 使用入口

烧录 `dist/firmware/route_car.bin`，切回 GND 并复位，释放监视器/烧录软件的串口连接，双击 `start_ui.cmd`。首次使用在窗口完成轮位、方向、距离及转角标定，CHECK 后显式 SAVE；后续上电自动加载。

## 实板记录

集中烧录、四轮物理映射、距离/角度精度、USB 线路行为和传感器时序由首次实板验收填写。记录入口为 `docs/acceptance.md` 与 `evidence/hardware/`，对应 OpenSpec 实板任务保持待验收。

软件命令、日志哈希、固件清单与审查入口见 `evidence/index.json`。
