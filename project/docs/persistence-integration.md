# 综合集成接口

父代理维护此文件与 `platform/flash_store*`、`platform/calibration_persist*`。

- 状态校准：沿用 `motion/calibration.h` 的 `calibration_command()` 和 `calibration_result_t`。
- 持久化：`platform/calibration_persist.h` 的 `calibration_persist_command(action, result)` 接收 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG`。协议校验参数数为零，写入类操作经任务空闲检查后由运动线程执行，整个操作持有标定互斥锁。响应 fields 为 `CALIBRATE|SAVE或LOAD|generation|calibrated`，恢复默认返回 `CALIBRATE|DEFAULTS|0`，`DIAG` 返回契约中的完整 Flash 与 RAM 状态字段。
- SAVE 要求 CHECK 后 calibrated、有完整有效参数、无故障、无标定动作和运动输出、轮速在停稳阈值内；调用者仍须保证整个操作期间停止。LOAD 与 DEFAULTS 同样在停车时执行。
- 错误：`BUSY`、`NOT_CALIBRATED`、`PERSIST_EMPTY`、`PERSIST_IO`、`RANGE`、`BAD_ACTION`。
- 开机：`route_car_calibration_restore()` 在 motion 初始化后、启动门打开前调用；未保存或校验失败保持未校准状态。当前有效参数由 STATUS 的 calibrated 和 CALIBRATE GET 返回。
- 存储：程序容量 252 KiB，0x0803F000/0x0803F800 为 2 KiB 双页。记录格式含长度、版本、代次、CRC，提交字最后写，覆盖写入失败保留上一份有效记录。相同内容 SAVE 省去擦写。
- 运动：motion 代理实现 `route_car_motion_step()`，每周期末尾调用 `mission_step(now_ms)`；mission 提供该 strong hook。所有标定动作和任务目标在这条线程执行。
- 采样：`sampling/sampling.h` 为实际采样队列消息来源；mission_hal 须按字段转换，禁止直接把不同布局结构强转复制。
- UI 默认 USB 保持连接，显式选择脱线时才提示拔线。上电自动加载板上有效标定，连接不会自动发 RESET/DEFAULTS/EXECUTE。

证据：软件回归、交叉编译与实板测量分别记录；物理轮序、实际距离/转角和USB线路影响由首次实板确认。
