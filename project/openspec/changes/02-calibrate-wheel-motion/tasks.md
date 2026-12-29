# Tasks

## 1. 电机 OEN 修复与编码器软件

- [x] 1.1 在 `firmware/src/motion/motor_driver.{c,h}` 按 iCar id 顺序实现 M1=TMR4 CH3/4 PD14/15、M2=TMR9 CH1/2 PE5/6、M3=TMR2 CH1/2 PA0/1、M4=TMR1 CH1/CH2C PE9/10 初始化、CCTRL 掩码 `0x3300`/`0x0033`/`0x0033`/`0x00C3` 与 PR/DIV/TMREN 校验、`TMR4_MUX`/`TMR9_MUX`/`TMR1_MUX_11`、CRM TMR1 时钟、PWM mode B active low、TMR1 主输出 `tmr_output_enable(TMR1, TRUE)`/`BRK.OEN` 及 `Motor_Stop(0)` 停车；不再配置 PB10/PB11 或 `TMR2_MUX_10`，TMR2/4/9 不调用 `tmr_output_enable`；用 `tests/motion/test_motor_driver.c` 虚拟寄存器验证 TMR1 OEN/CCTRL 与 TMR2/4/9 无 OEN、通道掩码失败返回错误并停车，交叉编译反汇编核对校验掩码与初始化失败未创建驱动线程。
- [x] 1.2 在 `firmware/src/motion/motor_driver.{c,h}` 实现原始脉冲输出、换向先清零两路与停车接口，并让运行路径使用实测标定映射替代课程固定 2000 死区抬升；用主机测试验证正/负脉宽写入对应通道、换向序列先两路为零、`pwm_max` 饱和与停车时两输入低，并核对 iCar id 映射 M1=TMR4 CH3/4（PD14/15）、M2=TMR9 CH1/2（PE5/6）、M3=TMR2 CH1/2（PA0/1）、M4=TMR1 CH1/CH2C（PE9/10，CH2C 经 C2DT 驱动）。
- [x] 1.3 在 `firmware/src/motion/encoder.{c,h}` 按已知 `iCar.bin` id0..id3 通道对接入四路 EXINT 强向量：M1/id0=PB14/PB15 line14（`EXINT15_10_IRQHandler`）、M2/id1=PB8/PB9 line8（`EXINT9_5_IRQHandler`）、M3/id2=PA2/PA3 line2（`EXINT2_IRQHandler`）、M4/id3=PB0/PB1 line0（`EXINT0_IRQHandler`），移除旧 PB13/PB12 与旧 M1/M2 顺序；A/B 相计数 `A==B?+1:-1`、`int32_t` 累加与单一短临界区读清，并提供应用 `encoder_sign` 的有符号增量接口；用 `tests/motion/test_encoder.c` 虚拟 GPIO/EXINT 注入验证四路独立计数、清零、共享 IRQ 标志只清本线、旧引脚/旧 line 不再使用、符号独立与临界区外计算，交叉编译核对四个强向量符号与向量表项。
- [x] 1.4 编写 `firmware/src/motion/README.md` 的电机/编码器章节，记录 OEN 修复来源、通道与引脚、停止语义、符号字段与测试命令；按文档运行主机测试并核对与 `exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md`、`RUN_FIX_REPORT.md` 的差异记录一致。

## 2. 轮位映射、实际 dt 闭环与里程计软件

- [x] 2.1 实现逻辑轮位 `0=FL,1=FR,2=RL,3=RR` 到 M1..M4 的映射与独立 `motor_sign`/`encoder_sign` 应用层，支持标定更新后立即生效；用 `tests/motion/test_wheel_map.c` 覆盖默认映射、排列组合、符号反转、输出 PWM 与编码器增量符号独立，以及历史停轮映射替换测试。
- [x] 2.2 在 `firmware/src/motion/motion_control.{c,h}` 建立 10 ms 初值周期运动线程接口、单调时间回绕处理、先按 `tick_hz` 将 tick 差值换算为毫秒的实际 dt、最大控制间隔与连续 3 周期 >20 ms 的 `CONTROL_OVERRUN` 状态；用 `tests/motion/test_motion_dt.c` 注入 8/15/25 ms 周期、非 1000 Hz tick、tick 回绕与连续过载验证 dt 换算、最大间隔、故障状态与四轮目标清零。
- [x] 2.3 实现四轮定点速度环（Q12 PI、积分限幅、速度死区、`pwm_start` 单次最小值映射与 `0..pwm_max` 饱和，`pwm_deadzone` 用于测量/校验/诊断不重复叠加）及 `motion_cmd_straight(speed_mm_s,target_heading_mdeg)` 限幅航向误差修正与原地转向目标接口，反馈按 `delta_counts*1000000/(counts_per_m*dt_ms)` 并保留余数或采用浮点累计；用 `tests/motion/test_speed_loop.c` 虚拟时钟与虚拟编码器验证阶跃响应、目标饱和、零目标停车、航向误差修正限幅、小增量/变 dt 累计精度及与 04 约定的接口行为，并核对控制周期边界未调用动态分配。
- [x] 2.4 实现编码器里程计与麦轮等效几何换算（`forward_scale_permille`、`turn_effective_track_mm`、`turn_scale_permille`、PI 定点常量、朝向归一化 `[0,360000)`、左右轮差速与 64 位中间量）；用 `tests/motion/test_odometry.c` 覆盖直行、左右转、90°/180° 回绕、负坐标与长时间积分，对照双精度参考验证给定标定下位置误差 ≤1 mm、朝向误差 ≤1 mdeg。
- [x] 2.5 编写 `firmware/src/motion/README.md` 的运动闭环/里程计章节，记录线程周期、tick 到毫秒换算、实际 dt、反馈单位与余数/浮点策略、目标朝向接口、标定参数公式与测试命令；按文档运行主机测试并核对 `motion_cmd_straight(speed_mm_s,target_heading_mdeg)`、`motion_get_pose`、`motion_get_calibration_summary`、`motion_get_dt_stats` 返回字段与 04 design 一致。

## 3. 标定测试、故障保护与 CALIBRATE 服务软件

- [x] 3.1 在 `firmware/src/motion/calibration.{c,h}` 实现 RAM 标定模型、未完成默认值、`complete`/`verified_mask`/`calibrated`/`fault` 状态与 `SET_*` 清验证掩码/`calibrated` 规则，`CHECK` 以完整有效参数决定 `calibrated`、`verified_mask` 作为台架诊断证据，按 design 字段表校验全部范围、映射排列、符号与交叉约束；用 `tests/motion/test_calibration.c` 覆盖每字段边界、非法动作/字段数量、`RANGE`/`INCOMPLETE`/`BAD_ACTION`、`SET_*` 后 `calibrated=0`、`CHECK` 恢复、已验收文件上传 `verified_mask=0` 时 `CHECK` 仍返回 `calibrated=1`、无有效保存记录时默认未完成与 `LOAD`/`DEFAULTS` 默认语义。
- [x] 3.2 在运动线程内实现 `RAW`/`WHEEL`/`STRAIGHT`/`TURN` 台架短测试（50–2000 ms）与 `STRAIGHT_DISTANCE distance_mm=50..1000`、`TURN_ANGLE angle_mdeg=±3000..±180000` 闭环标定动作，使用有界速度/转向速率与 `max(3000, theory×3)` 派生超时、`ACCEPTED|timeout_ms` 受理、`GET TEST` 结果记录、`STOP` 原子取消与完成/中止后 `verified_mask` 诊断更新；用 `tests/motion/test_calib_motion.c` 虚拟时钟与编码器验证异步受理、派生超时、距离/角度到点容差、`TEST_TIMEOUT`、`WHEEL_NO_COUNT`、`CONTROL_OVERRUN`、重复请求幂等与测试期间路线事务 `BUSY`。
- [x] 3.3 实现每轮 500 ms 非零请求无计数故障保护、标定故障锁存/清除与 `CONTROL_OVERRUN` 标定故障路径，测量值 `pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s` 接入闭环单一映射输出；用 `tests/motion/test_no_count.c` 注入零计数、交替计数、短时低于死区、故障锁存与 `CLEAR_FAULT`/重新 `CHECK` 验证立即停车、fault=`WHEEL_NO_COUNT`、`calibrated=0` 与恢复流程。
- [x] 3.4 在 `firmware/src/serial/{route_service,protocol_port}.{c,h}` 实现 `CALIBRATE` 动作分发、`OK|CALIBRATE|<action>|...` 与 `ERR|CALIBRATE|<error>` 响应、`GET` 全部分节与 03 请求缓存/忙状态衔接，并在 `firmware/src/motion/calibration_diag.{c,h}` 与 `tests/motion/calibration_diag.py` 提供本地诊断入口，输出动作字段向量到 `tests/protocol/fixtures/`；用 C/Python 共用测试与本地诊断运行验证所有动作字段（含 `STRAIGHT_DISTANCE`/`TURN_ANGLE`）、范围错误、读回字段顺序、最长帧 ≤256 字节与 02/06 两端解析一致，03 串口集成后回归同一核心。
- [x] 3.5 编写 `firmware/src/motion/README.md` 的标定协议与台架测试章节，列出 `CALIBRATE` 全部动作（含 `SAVE/LOAD/DEFAULTS/DIAG`）、字段范围、响应、错误码、本地诊断入口与测试序列；按文档在模拟服务/本地诊断上执行上传、逐节读回、初次四轮实测、`CHECK`、显式 `SAVE`、复位自动加载、`LOAD`/`DEFAULTS`/`DIAG` 与闭环距离/角度动作，核对响应与 `02-calibrate-wheel-motion/design.md` 字段表及 `docs/contracts.md` 扩展节一致。
- [x] 3.6 实现 CAL1 v1 导出/导入与 Flash 双页持久化动作：`calibration_export_blob`/`calibration_import_blob` 按 contract 固定小端布局与 payload CRC32 序列化 114 字节状态（总 126 字节），`route_service`/`protocol_port`/`calibration_persist_command` 处理 `SAVE`/`LOAD`/`DEFAULTS`/`DIAG`，校验任务空闲、四轮停车、轮速停稳、`complete`/`calibrated`/故障前置条件并返回约定字段；用 `tests/storage/test_calibration_persist.c` 配置模拟双页 Flash 验证首次写入 slot0、二次写入 slot1、generation 递增、相同载荷不擦写、CRC/commit/schema/len 校验、写失败保留旧页、`SAVE` 未停车/未校准返回 `BUSY`/`NOT_CALIBRATED`（串口层归一化为 `INCOMPLETE`/`FAULT`）、`LOAD` 无记录 `NO_SAVED`、读取/校验失败 `FLASH_IO`、`DEFAULTS` 不写 Flash 与 `DIAG` 全字段。
- [x] 3.7 实现启动自动加载与 CAL1 导入归一化：启动流程在 Flash 后端初始化后读取最新有效页并原子导入 RAM，无有效记录保持默认未校准，`RUNNING` 测试归一化为 `IDLE`，锁存轮/控制故障仅在 `calibrated=0` 时保留，自动加载不写 Flash；用主机桩与模拟 Flash 测试覆盖有效页加载后 `STATUS`/`DIAG`、两页一有效一损坏、全空、CRC 失败、载荷字段越界、测试中断恢复与再次保存 generation 延续。

## 4. 标定 JSON、主机验证与交叉编译

- [x] 4.1 实现 `tools/route_editor/calibration.py` 的标定 JSON 严格校验、规范化、上传动作序列生成、`GET` 读回比对、`CHECK` 校准恢复判定与缺失字段报告，并提供首次向导参数生成、`SAVE`/`LOAD`/`DEFAULTS`/`DIAG` 动作与响应解析、CAL1 持久化字段校验、闭环标定动作参数/本地诊断序列生成，在 `examples/calibration/calibration.example.json` 提供合法示例；用 `tests/editor/test_calibration_editor.py` 覆盖合法/越界/重复映射/符号/`pwm_max<pwm_start`/固件 hash/日期错误、动作序列顺序、已验收文件上传 `verified_mask=0` 时 `CHECK` 仍可恢复校准、读回差异报告、`SAVE/LOAD/DEFAULTS/DIAG` 字段顺序与 `docs/contracts.md` 扩展节一致进行验证。
- [x] 4.2 运行 `tests/motion/` 完整主机测试，核对 iCar id0..id3 电机与编码器通道对映射（含 PB14/PB15、PB8/PB9、PA2/PA3、PB0/PB1 与 EXINT14/8/2/0）与 TMR1 OEN/CCTRL、映射/符号、tick 换算变 dt、速度环余数/浮点累计与航向修正、里程计、标定模型、台架与闭环动作异步/派生超时、500 ms 故障、本地诊断入口、JSON 与固定向量用例全部通过且可重复；保存命令、退出码、用例计数与日志到 `evidence/host/motion/`。
- [x] 4.3 将 `firmware/src/motion/`、`route_service`/`protocol_port`、`calibration_diag` 与 `0003` 补丁接入 `route_car` 构建入口和资源表，执行交叉编译并检查 ELF 含电机/编码器/标定入口、TMR1 OEN 与通道极性/使能校验掩码、四个 EXINT 强向量、MAP 静态占用与堆边界；核对构建退出码 0 与资源表更新，保存报告到 `evidence/build/`。
- [x] 4.4 编写 `firmware/src/motion/README.md` 的标定 JSON/证据章节，记录示例路径、首次向导与 `SAVE/LOAD/DEFAULTS/DIAG` 流程、本地诊断与 03 串口回归边界、测量模板与回退方式；按文档验证 `calibration.py` 生成的序列与固件 `test_calibration.c` 预期一致，并核对 `examples/calibration/` 可被 06 导入校验。
- [x] 4.5 编写持久化与启动自动加载的主机串口回归：模拟 USB 重连、DTR/RTS 变化与 MCU 复位，发送 `CALIBRATE GET STATUS`/`DIAG`/`LOAD`，验证初始无记录未校准、显式 `SAVE` 后复位自动 `calibrated=1`、`verified_mask` 与 generation 恢复、写失败旧页仍可加载、`FLASH_IO`/`NO_SAVED` 错误码、默认 USB 保持连接完成流程以及可选脱线分支；保存日志到 `evidence/host/motion/`。

## 5. 实板标定与测量

- [ ] 5.1 在架空、限流与 GND 档运行的实板上完成四轮编码器手转核对与逐轮原始 PWM 200 脉冲测试，记录 FL/FR/RL/RR 与 M1..M4 映射、`motor_sign`、`encoder_sign`、通道与接线检查、历史停轮根因及修复结果；用串口日志与测量表验证四轮均转动并产生非零编码器计数，保存到 `evidence/hardware/calibration/`。
- [ ] 5.2 逐轮记录起动阈值与死区并设置 `pwm_start`、`pwm_deadzone`、`speed_deadzone_mm_s`、`counts_per_m` 与 `pwm_max`，模拟或实际触发 500 ms 无计数故障核对立即停车、`WHEEL_NO_COUNT`、`CLEAR_FAULT` 与恢复；将原始 PWM 阶梯、计数、故障日志与照片引用保存到 `evidence/hardware/motion/`。
- [ ] 5.3 在集中烧录后的实板通过窗口首次向导或 03 命令接口完成四轮、距离与角实测，`CHECK` 通过后显式 `CALIBRATE SAVE`；保存验收标定 JSON（含 `calibration_version`、固件 hash、日期、地面、负载）并记录 `SAVE`/`LOAD`/`DEFAULTS`/`DIAG` 响应（`generation/calibrated`、`DEFAULTS|0`、schema/len/generation/slot/CRC）；复位或重新上电核对启动自动加载 `calibrated=1`、参数读回一致与 `EXECUTE` 可用，补测 `LOAD`、`DEFAULTS` 不写 Flash、模拟写失败返回 `FLASH_IO` 保留旧页与可选 JSON 导入；读回日志、Flash 诊断与证据索引保存到 `evidence/hardware/calibration/`。
- [ ] 5.4 同一固件、标定、地面与负载下连续五次直行 1 米并尺量纵向距离与横向误差，连续五次原地 90° 并用角标量测角度；参数迭代使用本地诊断入口或 03 串口的 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 闭环动作，最终基准使用 04 完整任务路线复测，记录每轮纵向/横向/实测角、编码器估计、耗时与固件/标定版本；验证每项误差界限并保存原始测量表、超标重测记录与日志到 `evidence/hardware/motion/`。
- [ ] 5.5 按 `docs/acceptance.md` 第 2 节完成连续 10 次标定/测试稳定性记录，核对线程、队列、堆余量与 PC1/串口日志无 `OsMemFree`、watchdog、panic 或异常复位；用 Agent Log CLI 检索异常并保存 session/关键行索引到 `evidence/hardware/motion/`。
