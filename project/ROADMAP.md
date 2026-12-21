# 实施路线

目标闭环：单一综合固件集中烧录 → USB 接电脑打开 Windows 窗口 → 首次标定向导（轮/距离/角）→ `CALIBRATE SAVE` 写入双页 Flash 并启动自动加载 → 绘制路线并保存 → 上传提交 → MCU 2 秒倒计时 → 默认 USB 保持连接完成执行/采样/结果回读（脱线电池运行为可选验收）。

## Change 划分

| Change | 能力 / 交付 | 实现依赖 | 主要验收 |
| --- | --- | --- | --- |
| [01-establish-controller-foundation](openspec/changes/01-establish-controller-foundation/) | `controller-foundation`；独立产品、启动/堆/线程、资源表、252 KiB Flash 限制与保留页 | 起点 | 单镜像链接阻断重叠；复位待机与自动加载入口；供电与 USB 复位影响记录 |
| [02-calibrate-wheel-motion](openspec/changes/02-calibrate-wheel-motion/) | `wheel-motion`；四轮映射、速度环、里程计、标定、`SAVE/LOAD/DEFAULTS/DIAG` 与双页 Flash | 01 | 四轮逐一响应；1 米与 90° 各五次测量；保存后复位自动加载与失败保留旧页 |
| [03-add-serial-route-service](openspec/changes/03-add-serial-route-service/) | `serial-route-service`；收发、路线事务、状态、启动受理、标定持久化/DIAG 透传 | 01 | 分包/粘包/CRC/重试/断连；倒计时、重复执行与历史 USB 回归 |
| [04-execute-polyline-missions](openspec/changes/04-execute-polyline-missions/) | `polyline-missions`；停车转向直行、异常停车、轨迹 | 02、03 | 复位后自动加载标定可用；直线、L 形和方形自主运行并停车 |
| [05-sample-at-waypoints](openspec/changes/05-sample-at-waypoints/) | `waypoint-sampling`；MQ-2/PM2.5、共享 ADC、记录回读 | 03、04 | 停稳采样、错误质量标记、超时和记录容量测试 |
| [06-build-python-route-editor](openspec/changes/06-build-python-route-editor/) | `route-editor`；首次标定向导、启动/诊断面板、米制绘图、保存、上传执行、结果显示 | 03、04、05 的接口约定 | 模拟串口端到端；首次向导/启动/DIAG；按钮流程与断线重连 |
| [07-validate-integrated-missions](openspec/changes/07-validate-integrated-missions/) | `integrated-mission-delivery`；单次集中烧录与综合验收 | 01–06 | 软件主机测试/ARM 构建/DSH 复查后集中烧录；默认 USB 全流程、可选脱线、结果回读和尺量证据 |

## 推进方式

1. 01 建立单一可编译产品、资源表、252 KiB Flash 限制与末两页保留区。
2. 02 与 03 分工推进；03 先用模拟运动服务验证串口及 `CALIBRATE SAVE/LOAD/DEFAULTS/DIAG` 透传。
3. 公共协议固定后，06 用模拟下位机开发首次标定向导、启动/诊断、路线窗口与历史 USB 回归；04 和 05 接入实际控制与采样。
4. 全部软件实现、主机测试与 ARM 交叉构建先完成，经 DSH 复查后进入集中烧录；烧录只针对最终综合固件，不安排先烧基础镜像再烧综合镜像。
5. 07 在实板按验收文档集中完成首次标定保存、复位自动加载、路线执行、采样与结果回读；脱线运行作为可选验收执行并记录。

主机测试、交叉编译与实板运行分别记录；当前实板测量保留在未完成验收任务中，待集中烧录后填写实测数据。

## 完成条件

每阶段提交源码与测试、可复现命令和执行记录，按验证结果勾选任务；新增计划任务保持未勾选直至对应验证完成。已有课程固件保留历史文件；综合固件使用 `route_car` 产品和文件名前缀。Flash 持久化使用双页记录（schema/len/generation/CRC/最后 commit），仅显式 `CALIBRATE SAVE` 写入，仅待机停车可写，失败保留旧页。

七个 change 共享 [contracts.md](docs/contracts.md)，修改公共接口时同步对应 spec、模拟端、窗口和测试。各 capability 的新增规范由所属 change 持有，验收归档后进入本根 `openspec/specs/`。
