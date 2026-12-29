# Proposal

## Why

课程 task4 的电机与编码器驱动分散在演示中，OEN 预检错误已定位但未进入综合产品，四轮映射、方向、停轮根因与速度比例尚未标定；04 的折线任务执行需要按实际 dt 运行的四轮闭环、编码器里程计，以及可在设备上标定、经显式 `CALIBRATE SAVE` 持久化到双页 Flash 并在上电自动加载的标定参数。

## What Changes

- 将 `motor_oen_fix.patch` 的通用定时器 CCTRL 通道校验与 OEN 修正落入 `route_car` 电机驱动，并按 `iCar.bin` MMIO 分析把物理通道按 iCar id0..id3 修正为 TMR4/PD14-15、TMR9/PE5-6、TMR2/PA0-1、TMR1/CH1+CH2C PE9-10；TMR1 高级定时器启用并校验主输出 OEN，TMR2/4/9 不加 OEN，移除 PB10/PB11 与 `TMR2_MUX_10`，初始化失败保持四轮停车且不创建驱动线程。
- 建立 FL/FR/RL/RR 到 M1..M4 的映射表、独立 `motor_sign` 与 `encoder_sign`，复用四路 EXINT 强向量与 32 位带符号增量短临界区读清，逐轮排查历史停轮并验证四轮响应。
- 在 01 的运动线程中实现 10 ms 初值周期的四轮速度闭环与编码器里程计，按 MCU 单调时间先按 tick 频率换算毫秒再计算实际 dt；`motion_cmd_straight` 接收目标朝向并加入限幅航向误差修正，PI 反馈使用正确单位并保留余数或采用浮点累计，暴露最大控制间隔与过载状态。
- 实现麦轮前进与原地转向等效几何标定：逐轮 `counts_per_m`、前进比例、转向等效轨距与转向比例系数；按尺量和角标完成 1 米直线与 90° 转角各五次实测，最终基准采用 04 任务路线，参数迭代使用 02 闭环距离/角度标定动作。
- 实现原始 PWM 台架起步测试：从满量程 5% 的 200 脉冲起步、上限由 `pwm_max` 配置、单次测试最长 2 秒；量测起动阈值与死区，闭环输出采用单一 `pwm_start` 映射并避免与 `pwm_deadzone` 重复叠加；非零轮速请求连续 500 ms 无编码器计数立即停车并报告 `WHEEL_NO_COUNT`。
- 实现 RAM 标定模型、完整性校验与 `CALIBRATE` 全部动作：`RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`、`SET_TURN`、`SET_LIMITS`、`GET`、`CHECK`、`RAW`、`WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE`、`STOP`、`CLEAR_FAULT`，并在同一 `CALIBRATE` 动作集合内新增 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG`；补充 `STRAIGHT_DISTANCE distance_mm=50..1000` 与 `TURN_ANGLE angle_mdeg=±3000..±180000` 闭环标定动作，使用有界速度/转向速率与 `max(3000, theory×3)` 派生超时，异步 `ACCEPTED` + `GET TEST` 返回结果；动作核心提供本地诊断入口，`calibrated` 由完整有效参数与 `CHECK` 决定，`verified_mask` 记录台架验证证据，首次标定经窗口向导完成四轮、距离与角测量后显式 `SAVE`。
- 实现版本化双页 Flash 持久化与启动自动加载：保留页为 256 KiB Flash 末两个 2 KiB 页 `0x0803F000`/`0x0803F800`，记录含 schema、长度、generation、CRC 与最后编程的 commit 字；只有显式 `SAVE` 写入，仅待机停车可写，写失败保留旧页；CAL1 v1 标定载荷（126 字节）含完整参数与诊断证据，启动自动加载最新有效页，`LOAD` 重新加载、`DEFAULTS` 仅在 RAM 恢复默认且不写 Flash；`DIAG` 返回两页有效标志、最新记录 schema/len/generation/slot/CRC 与当前 RAM 校准状态。
- 定义标定 JSON 文件模型、示例与主机校验，作为记录、备份与可选导入恢复路径；窗口首次标定向导通过 `CALIBRATE` 动作测轮/距离/角并显式保存，已保存配置开机即可用，不再要求每次上电上传标定文件。

## Capabilities

### New Capabilities

- `wheel-motion`: 四轮电机与编码器适配、独立符号与映射、10 ms 实际 dt 速度闭环与里程计、麦轮前进/转向等效几何标定、原始 PWM 起动/死区/无计数保护、`CALIBRATE` 标定动作与双页 Flash 持久化/启动自动加载。

### Modified Capabilities

无。

## Impact

- 依赖 01 `controller-foundation` 的单一产品、静态运动线程/队列、USART1、资源表、Flash 保留页/程序上限与 `flash_store` 平台接口；02 核心通过本地诊断入口完成主机与台架验证，03 串口集成后复用同一动作核心回归，04 任务路线作为 1 米/90° 最终验收基准。
- 为 03 提供 `CALIBRATE` 处理接口（含 `SAVE/LOAD/DEFAULTS/DIAG`）与 `STATUS` 标定状态，为 04 提供四轮目标速度/目标朝向接口、估计位姿与故障状态，为 06 提供首次标定向导动作、标定 JSON、持久化/诊断响应定义。
- 源码：`firmware/src/motion/`、`firmware/src/serial/{route_service,protocol_port}.*`、`firmware/src/platform/flash_store*`、`tools/route_editor/calibration.py`；测试：`tests/motion/`；示例：`examples/calibration/`；证据：`evidence/host/motion/`、`evidence/hardware/calibration/`、`evidence/hardware/motion/`。课程源码和历史固件保持原样。
