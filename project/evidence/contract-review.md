# 合同与实现核对

公共接口来自 `docs/contracts.md`。本表将条款对应到实际实现、OpenSpec 和可复跑的软件验证；统一命令为 `project/verify.ps1`。

| 合同条款 | 实现与 change | 验证入口 | 证据 |
| --- | --- | --- | --- |
| 1：毫米/毫度坐标、起点、朝向与停止后转向再直行 | `motion/motion_control.c`、`mission/polyline_mission.c`，02/04 | `tests/motion/test_odometry.c`、`tests/missions/test_geometry.c`、`test_mission.c` | `host/motion/result.json`、`host/routes/result.json`、`host/missions/result.json` |
| 2：版本化路线、2–32 点、边界、50 mm 最小段长、采样/dwell/策略 | `mission/route_store.c`、`tools/route_editor/route_model.py`，03/06 | `test_route_store.c`、`tests/editor/test_route_model.py`、`test_route_examples.py` | `host/missions/result.json`、`host/editor/result.json` |
| 3：v1 行帧、CRC16、分包、错误恢复、最长帧、115200 8N1 | `serial/uart1_port.c`、`protocol_codec.c`、`route_service.c`、Python `serial_client.py`，01/03/06 | foundation UART、protocol codec/service、`test_protocol_retry.py`、共享固定向量 | `host/foundation/result.json`、`host/protocol/result.json`、`host/routes/result.json` |
| 3：CALIBRATE 全动作、响应字段与错误码 | `motion/calibration.c`、`calibration_diag.c`、`platform/calibration_persist.c`、`serial/protocol_port.c`，02/03/06 | motion、storage、协议适配器、`tests/editor/test_calibration_editor.py`、真实 C 互操作 | `host/motion/result.json`、`host/storage/result.json`、`host/interop/result.json`、`host/editor_c/result.json` |
| 3：CAL1 126 字节、Flash 24 字节头、CRC32、双页与 commit 最后写入 | `platform/flash_store.c`、`flash_store_at32.c`，01/02 | 中断写入/损坏回退/相同载荷幂等、AT32 后端边界和重新上锁、C/Python 固定向量 | `host/storage/result.json`、`host/flash_backend/result.json`、`host/routes/result.json` |
| 3：252 KiB 程序区、两页 2 KiB 保留、启动自动加载 | `0003-calibration-flash-reservation.patch`、`route_car_hooks.c`、`calibration_persist.c`，01/02/07 | ELF 负向检查、启动门顺序与故障注入、真实 C 进程重启恢复 | `build/foundation_check.json`、`host/foundation/result.json`、`host/editor_c/result.json` |
| 4：会话、请求高水位、完整输入缓存、staging/active 原子提交 | `route_service.c`、`route_store.c`、Python `controller.py/run_state.py`，03/06 | 高水位、异 token、冲突/重试/暂存过期、首次连接和重连真实 C 测试 | `host/protocol/result.json`、`host/interop/result.json`、`host/editor_c/result.json` |
| 4：ACK 发完后 2000 ms 倒计时、STOP、run_id 去重及复位 | `polyline_mission.c`、`route_service.c`，03/04 | 1999/2000 ms、ACK 丢失、TX 超时/拥塞、STOP 与更大 run_id 重启 | `host/protocol/result.json`、`host/missions/result.json`、`host/editor/result.json` |
| 5：10 ms 初值/实际 dt、单运动线程、电机 OEN/CCTRL、四 EXINT、96 KiB RAM | motion、platform、01/02 | 电机寄存器/映射/变 dt/无计数保护、启动资源预算、ELF/MAP | `host/motion/result.json`、`host/foundation/result.json`、`build/resource_table.json`、`build/foundation_check.json` |
| 6：共享 ADC2 CH4/6、TMR3 倍频、PC8 时序、1000 ms 预算、质量字段 | `sampling/`、`mission/mission_hal.c`，04/05 | ADC 锁竞争和定时器停滞、280/23/9680 us 事件、传感器公式、48 字节队列适配 | `host/sampling/result.json`、`host/protocol/result.json` |
| 6：SUMMARY/SAMPLES/TRACE、128 采样/256 轨迹、分页、版本替换与故障 | `result_store.c`、`route_service.c`、Python controller/UI，04/05/06 | 129 条容量、600 点压缩、flags 布局、分页 1–8、RESULT_CHANGED、固定向量 | `host/routes/result.json`、`host/sampling/result.json`、`host/editor/result.json` |
| 7：1 米/90° 连续五次精度与真实 USB/传感器波形 | 02/04/05/06/07 实板任务 | `docs/acceptance.md` 的首次标定与测量流程 | `hardware/` 首次实板验收填写 |

## 实现布局对齐

- CALIBRATE 分发位于 `serial/route_service.c`、`serial/protocol_port.c` 与 `platform/calibration_persist.c`；动作模型位于 `motion/calibration.c`。
- OEN/CCTRL 修正直接落实在独立 `motion/motor_driver.c`，课程驱动由综合产品入口替换；第三个 BSP 补丁用于 Flash 保留区。
- 标定 JSON 验证位于 `tests/editor/test_calibration_editor.py`、`test_first_run_wizard.py` 和 `test_route_examples.py`；持久化核心测试位于 `tests/storage/`。
- 首轮跨组件审查发现的首次握手、高水位隔离、损坏双页错误码、DIAG 参数校验和持久化并发问题，已纳入 `tests/integration/test_contract_defects.py` 与真实 C 控制器回归。

最新构建、通过状态与源文件哈希统一见 `index.json`。软件验证完成后，实板测量继续按对应任务填写。
