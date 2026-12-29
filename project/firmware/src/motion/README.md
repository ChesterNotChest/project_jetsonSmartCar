# 运动控制与标定模块（change 02）

本目录实现 `route_car` 的四轮电机、四路 EXINT 编码器、10 ms 实际 dt 闭环、编码器里程计、标定模型、`CALIBRATE` 动作核心和本地诊断入口。写入范围限定为 `project/firmware/src/motion/**` 与 `project/tests/motion/**`；`BUILD.gn`、`platform/`、`serial/` 和计划文件由对应代理接入。

## 1. 文件与接口

| 文件 | 职责 |
| --- | --- |
| `motor_driver.{h,c}` | iCar id0..id3 对应 TMR4/9/2/1 PWM、重映射、TMR1 主输出 OEN 与 CCTRL 校验、原始脉冲、`Motor_Stop(0)` 滑行与台架刹车 |
| `encoder.{h,c}` | 四路 EXINT 强向量、A/B 相解码、32 位带符号计数、短临界区读清、逻辑映射与符号应用 |
| `wheel_map.{h,c}` | FL/FR/RL/RR 到 M1..M4 的排列、`motor_sign`/`encoder_sign` 独立应用 |
| `motion_control.{h,c}` | 运动线程单周期控制、实际 dt、PI 速度环、里程计、500 ms 无计数、连续过载保护、标定测试状态机 |
| `calibration.{h,c}` | RAM 标定结构、字段与范围校验、`CALIBRATE` 全部动作、状态与故障、Flash 导入导出 |
| `calibration_diag.{h,c}` | 本地诊断入口：标准动作/DIAG 走协议 port 或动作核心，`SAVE/LOAD/DEFAULTS/DIAG` 在链接平台时走真实持久化入口，并格式化 `OK|CALIBRATE|...` / `ERR|CALIBRATE|...` |
| `route_car_motion_hooks.c` | 强符号 `route_car_motion_init`/`route_car_motion_step`，周期末尾调用弱 `mission_step(now_ms)` |

### 1.1 运动接口（供 04 和 03 使用）

头文件：`motion_control.h`。

- `int motion_control_init(void)`：清零标定状态、注册标定测试后端、初始化电机与编码器；任何外设初始化失败时四轮低速停车并返回 `-1`。
- `uint32_t motion_control_step(void)`：推进一个控制周期，返回当前单调时间毫秒。
- `void motion_cmd_straight(int32_t speed_mm_s, int32_t target_heading_mdeg)`：设置前进目标与目标朝向，按 `forward_scale_permille` 换算四轮目标，航向误差修正限幅为 `min(30% × 当前速度, 30 mm/s)`。
- `void motion_cmd_turn(int32_t turn_rate_mdeg_s)`：原地转向，正角速度为逆时针，左轮后退、右轮前进。
- `void motion_cmd_stop(void)`：清除运动目标并滑行停车。
- `void motion_get_pose(int32_t *x_mm, int32_t *y_mm, int32_t *heading_mdeg)`：估计位姿；朝向归一化到 `[0, 360000)` 毫度。
- `void motion_pose_reset(int32_t x_mm, int32_t y_mm, int32_t heading_mdeg)`：重置估计位姿并清零本 run 的最大控制间隔统计；`motion_reset_pose` 为等价别名。
- `void motion_get_wheel_state(motion_wheel_state_t out[4])`：每轮目标速度、估计速度、逻辑/物理 PWM、逻辑编码器增量、非零请求累计时间、映射通道和无计数/过载保护状态。
- `void motion_get_calibration_summary(motion_calibration_summary_t *out)`：`calibrated`、`calibration_version`、`verified_mask`、停稳阈值（`MOTION_SETTLE_SPEED_THRESHOLD_MM_S = 10 mm/s`）、`max_speed_mm_s`、前进比例、转向等效轨距与转向比例、`pwm_max`、锁存故障和电机就绪状态。
- `void motion_get_dt_stats(motion_dt_stats_t *out)` / `void motion_reset_dt_stats(void)`：最近 dt（ms/us）、最大控制间隔（us/ms）、连续过载计数、累计过载周期/事件、周期计数和过载锁存状态。
- 标定后端：`motion_calibration_submit()`、`motion_calibration_request_stop()`、`motion_calibration_test_active()` 由 `calibration.c` 调用；03 在标定测试受理或运行期间据 `motion_calibration_test_active()` 返回 `BUSY`。

### 1.2 集成 hook 与 04 交接

`route_car_motion_hooks.c` 提供强符号：

```c
int route_car_motion_init(void);      /* 调用 motion_control_init() */
void route_car_motion_step(void);     /* motion_control_step() 后调用 mission_step(now_ms) */
__attribute__((weak)) void mission_step(uint32_t now_ms);
```

04 在自己的源文件中定义强符号 `void mission_step(uint32_t now_ms)` 即可在同一运动线程周期内推进路线任务；未覆盖时弱默认实现为空。该模式与 `docs/contracts.md` 的单运动线程、周期边界推进要求一致。`route_car_motion_init` 的返回值直接接入平台启动门禁，初始化失败时平台不会打开线程启动门。

### 1.3 标定模型与持久化接口（供父代理 Flash 与 03）

头文件：`calibration.h`。

- 完整结构：`calibration_state_t`，固定字段布局且无指针，包含 `version`、`wheel_map[4]`、`encoder_sign[4]`、`motor_sign[4]`、每轮 `counts_per_m`/`pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s`、`forward_scale_permille`、`turn_effective_track_mm`、`turn_scale_permille`、`max_speed_mm_s`、`pwm_max`、`complete`、`verified_mask`、`calibrated`、`fault` 和最近一次 `test` 记录。
- 快照/持久化：`calibration_get_state()`、`calibration_export_state()`、`calibration_import_state()`、`calibration_params_valid()`。
- 便携小端 blob（含魔数 `CAL1`、格式版本、长度与 CRC32）：`calibration_blob_size()`（126 字节）、`calibration_export_blob()`、`calibration_import_blob()`。导入先完整校验字段、映射排列、符号、交叉约束与状态一致性，再原子替换 RAM 状态；运行中的测试记录会清洗为 `IDLE`。
- 初始化：`calibration_init()` 复位 RAM 标定和测试记录，但保留已注册的运动后端；`motion_control_init()` 在调用后注册真实后端。
- 默认值：`version=0`、默认映射 `FL->M1, FR->M2, RL->M3, RR->M4`、符号全 `+1`、`counts_per_m=5000`、`pwm_start=200`、`pwm_deadzone=0`、`speed_deadzone_mm_s=0`、`forward=1000`、`turn_track=200`、`turn_scale=1000`、`max_speed=200`、`pwm_max=4000`、`complete=0`、`calibrated=0`、`fault=NONE`。

### 1.4 `CALIBRATE` 动作核心

`calibration_command(action_name, args, arg_count, calibration_result_t *result)` 返回 0 成功或 -1 错误。参数解析、范围校验和响应格式化在短临界区外完成；临界区内只做状态检查、复制/更新和测试请求投递，`GET` 使用短临界区复制出的 `calibration_state_t` 快照格式化。成功时 `result->action_name` 为动作名，`result->payload` 是动作名之后的字段串；完整响应为：

```text
OK|CALIBRATE|<action>|<payload>
ERR|CALIBRATE|<error_code>
```

`GET` 的 `payload` 以分节名开头，例如 `GET STATUS` 的完整字段为 `OK|CALIBRATE|GET|STATUS|cal_ver|complete|calibrated|verified_mask|fault`。`calibration_diag_execute()` 和 `tests/motion/calibration_diag.py` 使用同一格式。

动作核心覆盖：`RESET`、`SET_VERSION`、`SET_MAP`、`SET_SIGNS`、`SET_WHEEL`、`SET_TURN`、`SET_LIMITS`、`GET`（`STATUS/MAP/SIGNS/WHEEL/TURN/LIMITS/TEST`）、`CHECK`、`RAW`、`WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE`、`STOP`、`CLEAR_FAULT`。错误码为 `BAD_ACTION`、`BAD_FRAME`、`RANGE`、`INCOMPLETE`、`BUSY`、`FAULT`。

本地诊断 `calibration_diag_execute()` 还支持持久化动作 `SAVE`、`LOAD`、`DEFAULTS`、`DIAG`（均要求零个参数，附加字段返回 `BAD_FRAME`）：

- 生产镜像中，标准动作和 `DIAG` 通过弱符号 `route_port_calibration_dispatch()` 进入既有协议 port 与标定互斥；`SAVE/LOAD/DEFAULTS` 通过弱符号 `mission_hal_persist_execute()` 进入既有运动线程持久化通道，再调用 `platform/calibration_persist_command()`，复用停车前提、Flash 双页存储和平台错误码（`BUSY`、`NOT_CALIBRATED`、`PERSIST_EMPTY`、`PERSIST_IO`、`RANGE`、`BAD_ACTION`）。
- 若链接了 `calibration_persist_command()` 但未链接协议 port/任务 arm，本地诊断使用同一 `route_car_calibration_mutex()` 加锁后直接调用平台入口；仅链接 motion 主机测试源时，标准动作回退到 `calibration_command()`，持久化动作在未注册 dispatcher 时返回 `BAD_ACTION`。
- 可选 `calibration_diag_set_dispatcher()` 用于主机/嵌入方覆盖全部动作解析；`calibration_diag_execute()` 函数签名和文本格式保持兼容。
- 本地诊断格式示例：`OK|CALIBRATE|SAVE|<generation>|<calibrated>`、`OK|CALIBRATE|LOAD|<generation>|<calibrated>`、`OK|CALIBRATE|DEFAULTS|0`、`OK|CALIBRATE|DIAG|schema|length|generation|slot|crc32|slot0_valid|slot1_valid|cal_ver|complete|calibrated|verified_mask|fault`；失败为 `ERR|CALIBRATE|<error_code>`。

测试动作校验 `complete=1`、参数有效、无锁存故障；受理后立即返回 `ACCEPTED|<duration_ms 或 timeout_ms>`，`GET TEST` 查询状态。闭环动作超时为 `max(3000 ms, 3 × ceil(目标量 × 1000 / 速率))`，例如 `STRAIGHT_DISTANCE 1000 100` 为 `30000 ms`，`TURN_ANGLE 90000 20000` 为 `13500 ms`。

## 2. 电机与编码器

### 2.1 电机、iCar 通道映射与 OEN 修复口径

- 映射按 iCar 固件 id0..id3 顺序固定：M1/id0=TMR4 CH3/CH4（PD14/PD15）、M2/id1=TMR9 CH1/CH2（PE5/PE6）、M3/id2=TMR2 CH1/CH2（PA0/PA1）、M4/id3=TMR1 CH1 主输出 + CH2C 互补输出（PE9/PE10，PE10 为 `TMR1_CH2C`，由 `TMR1_CCR2/C2DT` 驱动）。逻辑轮位 `FL/FR/RL/RR -> M1..M4` 的 `wheel_map` 语义保持不变。
- 重映射：`TMR1_MUX_11`（PE9/PE10）、`TMR4_MUX`（PD14/PD15）、`TMR9_MUX`（PE5/PE6）；TMR2 使用默认 PA0/PA1 映射，不启用 `TMR2_MUX_10`，不占用 PB10/PB11。
- PWM：mode B、active low，`PR=3999`、`DIV=1`，PWM 周期 4000 计数；TMR1 CH1 与 CH2C 均使用 active-low 极性，CH2C 通过互补输出使能并关闭 CH2 主输出。
- 初始化校验 `PR`、`DIV`、`TMREN` 和 `CCTRL` 通道使能/极性位：TMR4 掩码 `0x3300`（CH3/CH4 使能 0x1100 + active-low 极性 0x2200）、TMR9 掩码 `0x0033`（CH1/CH2 使能 0x0011 + 极性 0x0022）、TMR2 掩码 `0x0033`、TMR1 掩码 `0x00C3`（CH1 主输出使能/极性 0x03 + CH2C 互补使能/极性 0xC0）。高级定时器 TMR1 调用 `tmr_output_enable(TMR1, TRUE)` 并校验 `BRK.OEN=1`；通用定时器 TMR2/4/9 不调用 `tmr_output_enable`，不读取 OEN。
- 初始化失败时调用 `motor_driver_stop(false)`，四轮输入拉低，`motor_driver_ready()` 为 false，后续脉冲写入被忽略。
- 换向先写两路 0 再写有效通道；`motor_driver_stop(false)` 为两路低（滑行），`motor_driver_stop(true)` 为两路高（台架刹车，运行路径不启用）。原始脉冲幅值饱和到 `±4000`。

### 2.2 编码器

- 映射按 `下位机刷机/iCar.bin` 的 id0..id3 编码器通道对固定：M1/id0=PB14/PB15（line 14，`EXINT15_10_IRQHandler`）、M2/id1=PB8/PB9（line 8，`EXINT9_5_IRQHandler`）、M3/id2=PA2/PA3（line 2，`EXINT2_IRQHandler`）、M4/id3=PB0/PB1（line 0，`EXINT0_IRQHandler`）；旧 PB13/PB12 与旧 M1/M2 顺序不再使用。
- 只对 A 相双边沿触发，ISR 内读 B 相，`A == B ? +1 : -1` 累加到 `int32_t` 物理 M 通道计数；每个中断只清除本线标志，共享 `EXINT15_10`/`EXINT9_5` 只检查并处理 line 14/8，不误清其他线。
- `encoder_read_and_clear()` 在一个 `LOS_IntLock()`/`LOS_IntRestore()` 段内完成四路拷贝与清零；`encoder_read_logical()` 在临界区外应用 `wheel_map` 和 `encoder_sign`。
- 不调用 `LOS_HwiCreate()`；NVIC 优先级为 1。

## 3. 控制周期、PI 与里程计

### 3.1 实际 dt 与过载

`motion_control_step()` 每周期读取 `osKernelGetTickCount()` 和无符号 tick 差值，按 `osKernelGetTickFreq()` 用 64 位换算为微秒并保留 tick 余数；tick 回绕按无符号差值处理。`dt_ms` 由微秒向下取整得到，控制阈值使用微秒判断：

- 单周期 `dt_us > 20000` 计为过载周期；
- 连续 3 个周期过载触发 `CONTROL_OVERRUN`，四轮目标清零并输出停车，标定故障锁存、`calibrated=0`、`verified_mask=0`；
- 正常周期将连续过载计数清零；最大控制间隔与最近 dt 记录在 `motion_dt_stats_t`。

### 3.2 四轮 PI 与输出映射

- 反馈速度：`delta_counts × 1,000,000 / (counts_per_m × dt_ms)`，内部用微秒和 Q12 定点计算。
- 位置式 PI：误差 Q12，比例系数 20 pulse/(mm/s)，积分按实际 `dt_us` 累加，积分限幅由 `pwm_max` 决定。
- 速度死区：目标幅值低于 `speed_deadzone_mm_s` 时按 0 请求处理并清零积分与无计数计时。
- 单次 `pwm_start` 最小值映射：`pwm_abs = clamp(pwm_start + u_pi, pwm_start, pwm_max)`；`pwm_deadzone` 只用于标定记录、范围校验 `<= pwm_start` 与诊断，不再次叠加。
- 转向轮速：`|turn_rate_mdeg_s| × PI × track × scale / (360000 × 1000)`，内部用 `PI=314159/100000` 的 64 位定点计算。

### 3.3 里程计

- 每轮 `counts_per_m` 换算保留余数，内部位置单位为 `1e-6 mm`，朝向单位为 `1e-3 mdeg`。
- `left=(FL+RL)/2`、`right=(FR+RR)/2`，`dheading_mdeg = (right-left) × 180000 / (PI × track × scale / 1000)`，朝向累加使用余数并归一化到 `[0,360000)`。
- 位置按平均朝向（`heading + dheading/2`）积分；三角函数使用 30 次迭代的整数 CORDIC（Q30），无浮点数学库依赖。
- 主机测试以双精度参考核对：1 m 直行、90°/180° 左右转、朝向跨 360000 回绕、负坐标和 5000 周期长积分，位置误差 ≤1 mm、朝向误差 ≤1 mdeg。

### 3.4 500 ms 无计数停车

- 每轮在请求非零（非零速度目标或非零 RAW 脉冲）且本周期带符号编码器增量为零时累加实际 `dt_us`；计数非零或请求归零清零累计。
- 累计达到 500 ms 时立即停车，锁存 `WHEEL_NO_COUNT`，清除 `verified_mask` 与 `calibrated`，正在进行或已受理的标定测试置 `FAULT`。
- `CALIBRATE CLEAR_FAULT` 清除锁存故障但保持 `calibrated=0`，随后 `CHECK` 依据完整有效参数恢复 `calibrated=1`。

## 4. 标定测试状态机

- 台架短测试：`RAW`、`WHEEL`、`STRAIGHT`、`TURN`，时长 50–2000 ms；`RAW` 幅值 200..`pwm_max` 或 0；`WHEEL` 带符号速度；`TURN` 带符号角速度。
- 闭环标定：`STRAIGHT_DISTANCE`（50–1000 mm，速度 50..`max_speed`）以起始朝向为目标直行，估计距离达到目标后停车；`TURN_ANGLE`（±3000..±180000 mdeg，角速度幅值 5000–30000）按最短方向转向，越过/达到目标后停车。两者使用派生超时，超时置 `TEST_TIMEOUT`，不锁存标定故障。
- 测试累计四轮逻辑计数、估计距离或朝向变化，并在 `GET TEST` 返回；`verified_mask` 在完成时更新：RAW/WHEEL 对应轮非零计数置位，STRAIGHT/STRAIGHT_DISTANCE 四轮正向非零计数置 `0x0F`，TURN/TURN_ANGLE 左右两侧符号与转向方向一致且非零置 `0x0F`；超时清空本次涉及的验证位。
- `CALIBRATE STOP` 置原子停止标志，运动线程下一周期停止四轮输出，测试状态置 `ABORTED`、测试 fault=`STOPPED`；任务 STOP 与标定 STOP 分离。

## 5. 主机测试与本地诊断

测试目录：`project/tests/motion/`。运行：

```bash
# Windows / Linux / WSL 均可，gcc 可用时
python project/tests/motion/run_tests.py
# 或
bash project/tests/motion/run_tests.sh
```

测试内容：

- `test_motor_driver.c`：iCar id0..id3 通道映射、TMR1_MUX_11/TMR4_MUX/TMR9_MUX 与无 `TMR2_MUX_10`、CCTRL 使能/极性掩码、PR/DIV/TMREN、TMR1 OEN=1 且 TMR2/4/9 OEN=0、初始化失败停车（含 TMR1 OEN 校验失败）、正反脉冲、换向先零序、四通道换向、饱和与滑行/刹车停车；静态检查确认仅 TMR1 调用 `tmr_output_enable` 并校验 `BRK.OEN`，源码不含 PB10/PB11 与旧重映射。
- `test_encoder.c`：四路 EXINT 配置、强向量、单线标志隔离、读清单临界区、符号与映射、临界区外计算。
- `test_wheel_map.c`：合法排列、独立符号、物理通道映射、历史停轮轮位替换、非法映射停车。
- `test_calibration.c`：默认值、全部字段边界、错误码、`SET_*` 清验证/校准、`CHECK` 恢复、导入导出状态与 blob、CRC/魔数拒绝、后端保留、命令单层临界区纪律和诊断格式。
- `test_motion_dt.c`：8/15/25 ms 变周期、非 1000 Hz tick、tick 回绕、最大间隔、连续 3 周期过载停车与故障锁存。
- `test_speed_loop.c`：速度/目标饱和、原地转向几何、航向修正限幅与回绕、速度死区、闭环阶跃响应、小增量变 dt 反馈、停车滑行速度与停稳阈值。
- `test_odometry.c`：1 m 直行、90°/180° 左右转、回绕、负坐标、5000 周期长积分，以及 `counts_per_m=1232` 下单计数小数毫米余数累计，对照双精度参考。
- `test_no_count.c`：精确 500 ms 无计数、交替计数不误触发、速度死区清零计时、RAW 零脉冲与故障锁存/清除/CHECK 恢复。
- `test_calib_motion.c`：RAW/WHEEL/STRAIGHT/TURN 台架动作、`STRAIGHT_DISTANCE`/`TURN_ANGLE` 到点与超时、`GET TEST`、`verified_mask`、STOP 与测试中过载。
- `test_motion_hooks.c`：强 `route_car_motion_init`/`route_car_motion_step` 与强 `mission_step` 覆盖。
- `test_calibration_diag.py`：本地诊断全部动作字段顺序、派生超时、错误向量、响应长度 ≤256 字节，以及链接真实 `platform/calibration_persist.c` + `platform/flash_store.c`（主机内存 Flash 后端）后的 `LOAD` 空 Flash、`SAVE`、`DIAG`、`DEFAULTS`、`LOAD` 恢复、未校准 `NOT_CALIBRATED` 和四动作多参数 `BAD_FRAME` 向量。
- `tests/storage/test_calibration_diag_persist.c`：真实链接 `motion/calibration_diag.c`、`motion/calibration.c`、`platform/calibration_persist.c`、`platform/flash_store.c`、`serial/protocol_port.c`、`mission/mission_hal.c`，验证生产弱分发链经共享标定互斥执行标准动作/DIAG/SAVE/LOAD/DEFAULTS、轮输出与活动测试停车前提 `BUSY`、互斥失败 `BUSY`、真实 Flash 保存/幂等/恢复/损坏 `PERSIST_IO` 和当前 RAM 保留。
- `run_tests.py`：编译真实 `motor_driver.c`、`encoder.c`、`wheel_map.c`、`calibration.c`、`calibration_diag.c`、`motion_control.c`、`route_car_motion_hooks.c` 以及 `tests/storage/test_calibration_diag_persist.c` 的真实平台/协议适配链，只以主机 stub 替换硬件寄存器与 OS tick/中断锁；执行静态检查、全部 C/Python 测试和持久化诊断适配测试。

软件证据与实板测量的边界：以上测试仅证明主机侧代码逻辑、状态机与编译；实板四轮响应、PWM 频率、PWM 起动阈值/死区、500 ms 无计数、1 m 直线与 90° 转角误差需在实板架空/地面测量后记录到 `evidence/hardware/`，不能由主机测试替代。

## 6. 残余风险与实板待测项

- 校准并发：`calibration.c` 用短中断临界区和状态快照保护 RAM 字段；串口服务保持单命令线程分发、运动线程独占电机输出。Flash `LOAD` 在启动门打开前调用，运行期 `SAVE/LOAD` 由上层保证停车且无活动任务。
- 低速显示：`motion_wheel_state_t.speed_mm_s` 为整数四舍五入，低于 0.5 mm/s 时显示为 0；PI 使用 Q12 反馈，里程计使用 `1e-6 mm` 单位与计数余数，内部低速累计不截断。停稳判定使用的 `settle_speed_threshold_mm_s=10 mm/s` 为默认值，需按实板滑行与地面条件复核。
- 换向：每个 PWM 周期写入前先将对应两路桥输入拉低再写有效通道，换向必然经过零输出，存在一次控制周期的短滑行窗口；实板需示波器核对 AM2857 波形和电流冲击。
- 实板测量：PWM 频率（15 kHz / 30 kHz 假设）、四轮 `wheel_map`/符号、`pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s`、500 ms 无计数、1 m 直线与 90° 转角误差、滑行制动距离和停稳时间均需在架空/地面实测后写入 `evidence/hardware/`；本目录主机测试只覆盖软件逻辑与编译。

## 7. 集成清单（交父代理）

- 将以下源文件加入 `firmware/src/BUILD.gn` 的 `route_car_app` 静态库和 include 路径 `motion`：
  `motion/motor_driver.c`、`motion/encoder.c`、`motion/wheel_map.c`、`motion/calibration.c`、`motion/calibration_diag.c`、`motion/motion_control.c`、`motion/route_car_motion_hooks.c`。
- `route_car_motion_hooks.c` 以强符号覆盖平台 `route_car_hooks.c` 的弱默认 hook；无需修改 `platform/`。
- 03 串口服务调用 `calibration_command()` 并按其 `action_name` 与 `payload` 组帧；`GET` 的 `payload` 含分节名。`CALIBRATE` 动作核心不依赖串口帧层。
- 父代理 Flash 持久化直接使用 `calibration_state_t` 或 `calibration_export_blob/import_blob`；导入后如采用上电重新校验流程，可设置 `calibrated=0` 后调用 `CHECK` 动作，或直接导入完整状态。
