# 实施路线

目标闭环：绘制路线 → 本地保存 → 串口提交 → 下位机 2 秒倒计时 → 电池供电脱线执行 → 终点停车 → 接回读取结果。

## Change 划分

| Change | 能力 / 交付 | 实现依赖 | 主要验收 |
| --- | --- | --- | --- |
| [01-establish-controller-foundation](openspec/changes/01-establish-controller-foundation/) | `controller-foundation`；独立产品、启动/堆/线程、资源表 | 起点 | 单镜像链接；复位待机；供电与 USB 复位影响记录 |
| [02-calibrate-wheel-motion](openspec/changes/02-calibrate-wheel-motion/) | `wheel-motion`；四轮映射、速度环、编码器里程计和标定 | 01 | 四轮逐一响应；1 米与 90° 各五次测量 |
| [03-add-serial-route-service](openspec/changes/03-add-serial-route-service/) | `serial-route-service`；收发、路线事务、状态与启动受理 | 01 | 分包/粘包/CRC/重试/断连；倒计时和重复执行处理 |
| [04-execute-polyline-missions](openspec/changes/04-execute-polyline-missions/) | `polyline-missions`；停车转向直行、异常停车、轨迹 | 02、03 | 直线、L 形和方形自主运行并停车 |
| [05-sample-at-waypoints](openspec/changes/05-sample-at-waypoints/) | `waypoint-sampling`；MQ-2/PM2.5、共享 ADC、记录回读 | 03、04 | 停稳采样、错误质量标记、超时和记录容量测试 |
| [06-build-python-route-editor](openspec/changes/06-build-python-route-editor/) | `route-editor`；米制绘图、保存、上传执行、结果显示 | 03、04、05 的接口约定 | 仿真串口端到端；按钮流程与断线重连 |
| [07-validate-integrated-missions](openspec/changes/07-validate-integrated-missions/) | `integrated-mission-delivery`；统一构建包与综合验收 | 01–06 | 固件可追溯、脱线执行、结果回读和尺量证据 |

## 推进方式

1. 01 建立单一可编译产品，核对课程修正的应用顺序。
2. 02 与 03 可分工推进；03 先用模拟运动服务验证串口。
3. 公共协议固定后，06 可用模拟下位机开发窗口；04 和 05 依次接入实际控制与采样。
4. 软件实现、算法测试与交叉编译先完成；实板架空四轮、轮序/方向/比例标定集中安排。
5. 07 汇总前六阶段的证据，完成低速地面路线和脱线运行验收。

所有 change 当前为待实现。前置阶段的主机接口和测试可支持后续软件开发，地面运动验收需要四轮驱动和标定记录。

## 完成条件

每阶段提交源码与测试、可复现命令和执行记录，勾选对应任务。主机测试、交叉编译、实板运行分别记录结果。已有课程固件保留历史文件；综合固件使用 `route_car` 产品和文件名前缀。

七个 change 共享 [contracts.md](docs/contracts.md)，修改公共接口时同步对应 spec、模拟端、窗口和测试。各 capability 的新增规范由所属 change 持有，验收归档后进入本根 `openspec/specs/`。
