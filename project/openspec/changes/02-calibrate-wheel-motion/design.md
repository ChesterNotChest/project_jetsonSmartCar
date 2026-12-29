# Design

## Context

本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md`、`ROADMAP.md` 与 `01-establish-controller-foundation/design.md` 为输入。项目路径相对 `project/`，课程来源路径相对仓库根。

- 依赖 01：单一 `route_car` 产品、启动创建并持续复用的运动线程与队列、资源表、USART1 双向底层通道、链接堆边界、96 KiB RAM 预算、256 KiB Flash 末两页 `0x0803F000`/`0x0803F800` 保留区与 `flash_store` 平台接口。
- 课程来源：`exp_2/task4/runfix/motor_oen_fix.patch` 与 `RUN_FIX_REPORT.md` 修正 TMR2/4/9 的 OEN 误用并改用 CCTRL 通道使能校验；`exp_2/task4/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.{c,h}` 提供 PWM 通道、CH2C 互补配置与 AM2857 真值表；`下位机刷机/iCar.bin` Unicorn MMIO 分析确认实车 id0..id3=TMR4/PD14-15、TMR9/PE5-6、TMR2/PA0-1、TMR1/CH1+CH2C PE9-10，且未配置 PB10/PB11 与 `TMR2_MUX_10`；`exp_2/task4/src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/` 提供四路 EXINT 强向量与 32 位带符号增量；`PIN_MAPPING_AND_ALGORITHM.md` 记录 M2/M3 A/B 相反、EXINT13 修正与 1232 counts/output-rev 理论值。
- 实板历史：task4 曾观察到三轮转动一轮停转，编码器第二通道有手转响应；停转根因、其余通道接线/方向、PWM 频率、1232 比例与死区均列入台架核对。
- 协作边界：03 解析 `CALIBRATE` 帧并转发到本 change 的标定服务（含 `SAVE/LOAD/DEFAULTS/DIAG`）；04 在运动线程内读取运动目标接口、估计位姿、轮速请求与故障状态；06 通过 03 发送 `CALIBRATE` 动作，首次向导引导测轮/距离/角并显式 `SAVE`，启动后读取 `STATUS`/`DIAG` 确认自动加载状态。02 动作核心提供本地诊断入口供主机与台架独立验证，03 串口集成后同一核心回归；1 米/90° 最终验收基准使用 04 完整任务路线，参数迭代使用本 change 的闭环距离/角度标定动作。

## Goals / Non-Goals

**Goals:**

- 把 OEN 修复、四轮映射、独立电机/编码器符号、10 ms 实际 dt 速度闭环、编码器里程计与故障保护接入 `route_car`。
- 用台架原始 PWM 起步测试、死区和 500 ms 无计数故障保护确认四轮均能响应，解决历史停轮问题并记录测量数据。
- 标定每轮 `counts_per_m`、`pwm_start`、`pwm_deadzone`、`speed_deadzone_mm_s` 和麦轮前进/转向等效几何；提供 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 闭环标定动作与本地诊断入口，参数迭代不依赖 03/04，最终 1 米/90° 基准使用 04 任务路线评价。
- 实现完整标定模型与 `CALIBRATE` 协议动作（含 `SAVE/LOAD/DEFAULTS/DIAG`），定义字段、范围、错误、读回、双页 Flash 记录与 CAL1 载荷 schema；`calibrated` 由完整有效参数与 `CHECK` 决定，`verified_mask` 作为台架诊断证据并随显式 `SAVE` 持久化；启动自动加载最新有效记录，首次标定经向导完成四轮、距离与角测量后显式保存，已保存配置开机即可用；仅显式 `SAVE` 写入，仅待机停车可写，失败保留旧页。
- 定义标定 JSON、主机校验与动作序列生成，支撑窗口记录、可选导入恢复与证据归档；标定 JSON 不再要求每次上电上传。

**Non-Goals:**

- 范围归属：行帧、CRC、会话、请求去重、路线事务与结果分页由 03 负责；任务状态机、轨迹和摘要由 04 负责；ADC2 采样与结果采样记录由 05 负责；Tkinter 窗口主界面由 06 负责。
- 首版采用 A 相双边沿 EXINT 与 B 相采样，麦轮运动采用前进与原地转向等效几何并覆盖前进/转向标定；横移运动由后续版本承载。
- 标定快照持久化到 01 保留的末两页 Flash 并由启动自动加载；路线与结果驻 RAM；课程源码和历史固件保持原样，运行停车采用 `Motor_Stop(0)` 滑行，`Motor_Stop(1)` 刹车保留在台架诊断代码中。

## Decisions

### 1. 电机驱动与 OEN 修复

- `firmware/src/motion/motor_driver.{c,h}` 基于课程 `motor.c`、`motor_oen_fix.patch` 与已完成的 `iCar.bin` Unicorn MMIO 分析形成独立产品驱动，在该驱动直接落实 CCTRL 校验和 OEN 修正；来源与通道差异记录在驱动 README。
- TMR2/4/9 为通用定时器，不调用 `tmr_output_enable()`、不读取 `brk_bit.oen`；TMR1 为高级定时器，在配置 TMR1_MUX_11、CRM TMR1 时钟、CH1 主输出与 CH2C 互补输出后调用 `tmr_output_enable(TMR1, TRUE)` 并校验 `BRK.OEN=1`。`motor_init()` 初始化时钟、GPIO、TMR1_MUX_11、TMR4_MUX、TMR9_MUX、PWM mode B/active low 通道和计数器后，按 `TMR4=0x3300`、`TMR9=0x0033`、`TMR2=0x0033`、`TMR1=0x00C3` 校验 CCTRL 通道使能/极性位、PR、DIV、TMREN 与 TMR1 OEN；不启用 `TMR2_MUX_10`，不占用 PB10/PB11。初始化失败时调用 `Motor_Stop(0)` 并保持 `ready=0`，启动流程不创建运动输出许可。
- 物理映射按 iCar id0..id3 顺序固定为 M1=TMR4 CH3/CH4（PD14/PD15）、M2=TMR9 CH1/CH2（PE5/PE6）、M3=TMR2 CH1/CH2（PA0/PA1）、M4=TMR1 CH1+CH2C（PE9/PE10，PE10 为互补输出，由 C2DT 驱动）。逻辑轮位 `FL/FR/RL/RR -> M1..M4` 的 `wheel_map` 语义保持不变。驱动接口提供原始脉冲 `pulse ∈ [-pwm_max, +pwm_max]` 与统一停车 `Motor_Stop(0)`（两输入低，AM2857 滑行）；`Motor_Set_Pulse` 写通道前先将两路输出清零再写有效通道，换向经过零输出。课程 `Motor_Command_To_Pulse` 的固定 2000 死区抬升由本 change 的实测标定映射替代。
- 所有到点、标定结束、STOP 与故障停车路径输出 `Motor_Stop(0)`；`Motor_Stop(1)` 刹车保留在台架诊断代码中，默认运行路径不启用。

### 2. 轮位映射、符号与编码器

- `firmware/src/motion/encoder.{c,h}` 按已知 `下位机刷机/iCar.bin` 的 id0..id3 电机与编码器通道对修正物理映射：M1/id0 PB14/PB15 EXINT14（共享 `EXINT15_10_IRQHandler` 只处理 line14）、M2/id1 PB8/PB9 EXINT8（共享 `EXINT9_5_IRQHandler` 只处理 line8）、M3/id2 PA2/PA3 EXINT2（`EXINT2_IRQHandler`）、M4/id3 PB0/PB1 EXINT0（`EXINT0_IRQHandler`）；不再使用旧 M1=PA2/PA3、M2=PB0/PB1、M3=PB13/PB12、M4=PB9/PB8 顺序。根因是前次只把电机重映射到 iCar id0..id3 而未同步编码器物理通道：M1/id0 实际编码器在 PB14/PB15，旧代码未配置该对，故 FL WHEEL 物理转动时四路逻辑计数仍为 0 并在 500 ms 锁存 `WHEEL_NO_COUNT`。Flash 向量强符号覆盖弱向量，不调用 `LOS_HwiCreate`；每个中断只检查并清除本线标志，读取 A/B 相 `A == B ? +1 : -1` 累加到 `int32_t` 计数。
- `encoder_read_signed(int32_t out[4])` 在单一 `LOS_IntLock()/LOS_IntRestore()` 内完成四路拷贝与清零，随后在临界区外应用 `encoder_sign` 并计算速度/里程计；NVIC 优先级分组保持课程 `main()` 的 GROUP_2，EXINT 优先级 1，USART1 与 TMR3 低于 EXINT。
- 逻辑轮位顺序 `0=FL, 1=FR, 2=RL, 3=RR`；`wheel_map[0..3]` 为 1..4 的排列，默认 `FL→M1, FR→M2, RL→M3, RR→M4`，实板按安装方向确认后写入标定 JSON。`motor_sign[4]` 在电机输出前应用，`encoder_sign[4]` 在编码器增量输出前应用，两者独立取 `+1/-1`；方向修正通过字段完成，速度与里程计公式按标定符号计算。
- `counts_per_m` 逐轮把编码器计数换算为地面行程，初始参考值按课程 1232 counts/output-rev 与实测轮径计算，最终值以尺量标定为准。历史停轮通过逐轮手转、原始 PWM 200 脉冲起步、通道/接线/焊点与 EXINT 计数核对定位；每次测试记录轮位、逻辑映射、物理 M 通道、PWM 与计数到 `evidence/hardware/motion/`。

### 3. 10 ms 运动线程、实际 dt 与闭环

- `firmware/src/motion/motion_control.{c,h}` 运行在 01 的 `motion` 线程中，使用 `osDelayUntil` 按 `osKernelGetTickFreq()` 换算 10 ms 周期。每周期读取 `tick_now = osKernelGetTickCount()` 与 `tick_hz = osKernelGetTickFreq()`，以无符号差值 `delta_ticks` 先换算为毫秒 `dt_ms = delta_ticks * 1000 / tick_hz`（保留 tick 余数或使用 64 位计算，支持 DWT 微秒校准时再细分），得到实际 `dt`；控制积分、微分与里程计均使用该实际时间，不假定 tick 为 1 ms。
- 每个周期顺序：读取并清零四轮编码器增量 → 计算实际 `dt_ms` 与最大控制间隔 → 记录控制周期是否超过 20 ms 与连续超限计数 → 更新速度环输出与 PWM → 更新编码器里程计 → 推进标定测试或向 04 暴露周期接口。连续 3 个周期 `dt > 20 ms` 时置 `CONTROL_OVERRUN`，将四轮目标清零并输出停车；正常周期把连续计数清零。最大控制间隔以 us/ms 记录并供 04 摘要读取。
- 四轮速度环采用整数定点实现（Q12 误差与积分、64 位中间量）：输入为每轮目标线速度 `v_target_mm_s`，反馈按正确单位 `delta_counts * 1000000 / (counts_per_m * dt_ms)` 计算；为避免每 tick 截断为整数毫米/秒导致低速积分损失，使用 64 位余数保留到下一周期或浮点累计实现，主机测试覆盖 1 计数小增量与变 dt 的累计精度。PI 输出经速度死区与 `0..pwm_max` 饱和后写入物理通道；`pwm_start` 与 `pwm_deadzone` 不重复叠加：闭环非零目标只应用一次 `pwm_start` 最小值映射 `pwm_abs = clamp(pwm_start + u_pi, pwm_start, pwm_max)`，`pwm_deadzone` 记录低于起转阈值的无位移区间并用于死区测量、校验（`pwm_deadzone <= pwm_start`）与诊断，`speed_deadzone_mm_s` 负责低速目标归零；积分器限幅防止饱和累积。
- 运动接口由 `motion_control` 暴露给 04：`motion_cmd_straight(speed_mm_s, target_heading_mdeg)`、`motion_cmd_turn(turn_rate_mdeg_s)`、`motion_cmd_stop()`、`motion_get_pose(x,y,heading_mdeg)`、`motion_get_wheel_state()`（目标速度、PWM、编码器增量、无计数标志）、`motion_get_calibration_summary()`（`calibrated`、`calibration_version`、停稳阈值、最大轮速、转向系数）与 `motion_get_dt_stats()`。`motion_cmd_straight` 计算回绕后的航向误差 `err = wrap(target_heading_mdeg - heading_mdeg)`，按限幅系数生成左右轮速差修正（修正幅值上限为当前速度的 30% 或 30 mm/s 中较小者），04 用该接口在直行段保持目标朝向；任务模块通过这些接口设定目标，不直接写 PWM 寄存器。

### 4. 编码器里程计与麦轮等效几何

- 四轮带符号增量先按 `encoder_sign` 转为逻辑前进计数，再按各轮 `counts_per_m` 转为毫米行程 `d_fl/d_fr/d_rl/d_rr`。前进时四轮目标轮速等于 `speed_mm_s * forward_scale_permille / 1000`；原地转向时令左右两侧反向：逆时针（朝向增大）右轮前进、左轮后退，顺时针相反。
- 转向轮速幅值换算：`v_turn_mm_s = |turn_rate_mdeg_s| * PI * turn_effective_track_mm * turn_scale_permille / (360000 * 1000)`，内部用 `PI ≈ 314159/100000` 的 64 位定点运算并四舍五入；`turn_effective_track_mm` 与 `turn_scale_permille` 吸收麦轮滚子侧滑、轮距与减速比差异，标定后按实际地面旋转角修正。
- 里程计每周期：前进位移取左右两侧平均（`left=(d_fl+d_rl)/2`、`right=(d_fr+d_rr)/2`，支持各轮权重平均作为备用），朝向变化 `dheading_mdeg = round((right-left) * 180000 / (PI * turn_effective_track_mm * turn_scale_permille / 1000))`；按平均朝向积分 `x_mm/y_mm`，`heading_mdeg` 归一化到 `[0,360000)`；使用 64 位中间量避免累积溢出。标定测试用同一公式估计直行距离与转向角，供 `GET TEST` 回读并与尺量/角标比较。
- 1 米直线与 90° 转角标定顺序：台架确定 `wheel_map`、符号与 `counts_per_m` 初值 → 地面直行 1 米五次记录纵向与横向误差，参数迭代使用 `STRAIGHT_DISTANCE` 闭环动作（本地诊断入口或 03 串口）或 04 任务路线，调整各轮 `counts_per_m` 与 `forward_scale_permille` → 地面 90° 左右转五次记录实测角与估计角，参数迭代使用 `TURN_ANGLE` 闭环动作或 04 任务路线，调整 `turn_effective_track_mm` 与 `turn_scale_permille` → 以同一固件、标定、地面和负载重新完成各五次记录；最终验收基准路线使用 04 完整任务路线，02 核心与台架标定通过本地诊断入口和闭环动作独立推进，03/04 实板集成后回归。超标数据保留并重做完整五次。

### 5. 原始 PWM 起步、死区与 500 ms 无计数

- 标定测试由运动线程内的测试状态机执行，台架短测试类型 `RAW`、`WHEEL`、`STRAIGHT`、`TURN`（时长 `50..2000 ms`），闭环距离/角度标定类型 `STRAIGHT_DISTANCE`、`TURN_ANGLE`（派生超时 `max(3000 ms, 理论时长×3)`），状态 `IDLE/RUNNING/COMPLETED/ABORTED/FAULT`。`RAW` 直接写目标轮原始脉冲（符号决定方向），允许的非零幅值从 5% 满量程 `200` 到 `pwm_max`；测试从 200 起步逐级增加，运动线程在达到 `duration_ms`/目标距离/目标角度、派生超时或收到 `STOP` 原子标志的下一周期停止全部输出。
- 闭环测试 `WHEEL`、`STRAIGHT`、`TURN`、`STRAIGHT_DISTANCE`、`TURN_ANGLE` 使用第 3 节速度环与航向修正：`STRAIGHT_DISTANCE` 以当前朝向为目标朝向直行到估计距离达到 `distance_mm`（容差 20 mm）或超时；`TURN_ANGLE` 以当前朝向按最短方向转向到估计角度达到带符号 `angle_mdeg`（容差 3000 mdeg）或超时；所有测试期间四轮输出由运动线程独占驱动，03 的路线事务在标定测试进行期间返回 `BUSY`。
- `pwm_start` 为车轮开始持续转动的原始脉冲阈值，`pwm_deadzone` 为起转前无位移的脉冲区间上界，`speed_deadzone_mm_s` 为闭环低速死区；三个值分别量测。闭环输出使用单一公式 `pwm_abs = clamp(pwm_start + u_pi, pwm_start, pwm_max)`，`pwm_start` 作为最小值映射应用一次，`pwm_deadzone` 用于记录死区测量、校验 `pwm_deadzone <= pwm_start` 与诊断，并与 `pwm_start` 保持单次映射、避免重复叠加；速度接近零时按 `speed_deadzone_mm_s` 归零。
- 无计数保护：运动线程为每个车轮维护 `nonzero_request_ms`；当该轮目标速度或原始脉冲非零且本周期带符号编码器增量（应用 `encoder_sign` 后）为零时累加实际 `dt`，计数非零或请求归零时清零。连续累计达到 500 ms 时，立即停止四轮输出、置标定故障 `WHEEL_NO_COUNT`、清除 `verified_mask` 与 `calibrated`、测试状态置 `FAULT`，后续标定运动请求在 `CLEAR_FAULT` 或 `RESET` 前返回 `FAULT`。04 任务执行使用同一保护状态，故障转任务 `fault=WHEEL_NO_COUNT`。
- 标定测试请求采用受理与结果分离：03 收到合法 `RAW/WHEEL/STRAIGHT/TURN/STRAIGHT_DISTANCE/TURN_ANGLE` 后校验参数与前置条件，投递到运动线程并立即返回 `ACCEPTED`（台架动作附 `duration_ms`，距离/角度动作附派生 `timeout_ms`）；结果通过 `CALIBRATE GET TEST` 查询，同一请求重试由 03 请求缓存返回原受理响应。02 核心同时提供本地诊断入口 `firmware/src/motion/calibration_diag.{c,h}`（直接调用同一动作核心并格式化响应）与主机诊断运行器 `tests/motion/calibration_diag.py`，使 02 主机测试与台架操作可先于 03/04 验证；03 串口集成后通过协议回归同一动作。

### 6. RAM 标定模型、Flash 持久化与 `CALIBRATE` 动作完整定义

- `firmware/src/motion/calibration.{c,h}` 保存静态标定结构与运行状态，字段包括：`version`、`wheel_map[4]`、`encoder_sign[4]`、`motor_sign[4]`、每轮 `counts_per_m`/`pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s`、`forward_scale_permille`、`turn_effective_track_mm`、`turn_scale_permille`、`max_speed_mm_s`、`pwm_max`、`complete`（各节已设置且范围有效）、`verified_mask`（bit0..3 对应 FL/FR/RL/RR 的台架诊断掩码）、`calibrated`、`fault`（`NONE`/`WHEEL_NO_COUNT`/`CONTROL_OVERRUN`）及最近一次测试记录。
- 启动自动加载与默认值：启动初始化先调用 `flash_store_at32_init()` 再读取最新有效页并导入 RAM；有效记录恢复参数、`version`、`complete`、`calibrated`、`verified_mask` 与故障状态（`RUNNING` 测试归一化为 `IDLE`，锁存轮/控制故障仅在 `calibrated=0` 时保留）。无有效记录时全部字段为未完成默认值（参数为安全默认、`complete=0`、`verified_mask=0`、`calibrated=0`、`fault=NONE`、测试状态 `IDLE`）。`RESET`/`DEFAULTS` 仅将 RAM 恢复未完成默认值且不写 Flash，`LOAD` 从最新有效页重新加载；任何 `SET_*` 动作成功后清除 `verified_mask` 与 `calibrated`，随后由 `CHECK` 重新判定。`calibrated=1` 由完整有效参数与 `CHECK` 决定：`complete=1`、范围有效、`pwm_max >= max(pwm_start)` 且最近一次 `CHECK` 通过即成立；`verified_mask` 记录初次标定或重测时四轮非零计数响应的台架证据并随显式 `SAVE` 保存，自动加载/`LOAD` 恢复该证据；初次标定由窗口向导完成四轮、距离与角测量后保存验收 JSON 并显式 `SAVE`，后续上电自动加载即可使用，无需重复架空测试或上传 JSON。
- Flash 持久化与记录布局：`firmware/src/platform/flash_store.{c,h}` 管理页 0 `0x0803F000`、页 1 `0x0803F800`（每页 2048 字节），`flash_store_at32.c` 提供 AT32 Flash 读写擦除与保留区边界校验。每页头部 24 字节小端：`magic u32=0x52434346`、`schema u32=1`、`length u32`、`generation u32`、`crc u32`、`commit u32=0xC011CA1B`；`crc` 为 CRC-32（反射多项式 `0xEDB88320`、初值 `0xFFFFFFFF`、结果异或 `0xFFFFFFFF`），覆盖头部前 16 字节与载荷；`commit` 最后编程。多页有效时取 generation 按有符号 32 位差值更新者，相等取页 0。写入仅针对非当前页：擦除、写头部前 20 字节与载荷（尾部 `0xFF` 补齐 4 字节）、校验后最后写 `commit`，任意失败保持旧页有效；载荷与最新有效记录相同则返回原 generation 且不擦写。只有显式 `CALIBRATE SAVE` 触发写入，且仅待机停车（任务 `idle`/`ready`、无 countdown/running、无活动标定测试、四轮目标 0 且输出停车）可写。
- CAL1 载荷与导出/导入：Flash 记录载荷总长 126 字节小端：`magic u32=0x314C4143`、`format_version u16=1`、`payload_len u16=114`、114 字节 `calibration_state_t` 固定布局（字段与偏移见 `docs/contracts.md` 扩展节，含无填充的 `reserved0` 与 `test` 记录）、尾部 `crc32 u32` 覆盖 114 字节载荷。`calibration_export_blob`/`calibration_import_blob` 负责序列化、CRC 与原子导入；导入校验 magic/版本/长度/CRC/范围/映射排列/符号与 `complete`/`calibrated`/`fault` 组合，`test.state=RUNNING` 归一化为 `IDLE`，`reserved0` 清零，锁存轮/控制故障仅在 `calibrated=0` 时保留；失败保持 RAM 原状态。
- `firmware/src/serial/{route_service,protocol_port}.{c,h}` 由 03 调用：在串口命令上下文校验字段与范围，RAM 设置/查询在短互斥锁内复制快照，测试动作投递到运动线程，`STOP` 置原子标志，`CLEAR_FAULT`/`RESET`/`DEFAULTS` 在无活动任务/测试时清除状态；`SAVE`/`LOAD` 由 `platform/calibration_persist.{c,h}` 的 `calibration_persist_command` 在运动线程执行，检查任务空闲、四轮目标与输出停车、轮速处于停稳阈值内且无活动标定测试，SAVE 全程保持停车，写失败返回 `FLASH_IO`；`DIAG` 汇总两页有效标志、最新页头信息与 RAM 标定状态。`firmware/src/motion/calibration_diag.{c,h}` 提供本地诊断入口，直接调用同一动作核心并格式化响应，`tests/motion/calibration_diag.py` 作为主机诊断运行器；03 串口集成后通过协议回归同一动作核心。
- 协议字段：`CALIBRATE` 报文为 `@1|<session>|<request>|CALIBRATE|<action>|<args...>|<crc>\n`。成功响应 `OK|CALIBRATE|<action>|<payload...>`；失败响应 `ERR|CALIBRATE|<error_code>`。错误码：`BAD_ACTION`（未知动作或 GET 节名）、`BAD_FRAME`（字段数量或格式错误）、`RANGE`（数值/范围/唯一性非法或 SAVE 序列化范围错误）、`INCOMPLETE`（前置字段未设置或 `SAVE` 前参数不完整/未通过 `CHECK`）、`BUSY`（活动任务、非待机停车、运动未停稳或已有测试）、`FAULT`（存在锁存任务/标定故障）、`NO_SAVED`（`LOAD` 无有效保存记录）、`FLASH_IO`（Flash 读取/校验/擦写失败）。平台内部错误 `NOT_CALIBRATED`/`PERSIST_EMPTY`/`PERSIST_IO` 由串口层归一化为 `INCOMPLETE`/`FAULT`、`NO_SAVED`、`FLASH_IO`。所有数字为十进制整数，动作与 GET 节名为固定 ASCII 大写标识符，`DIAG` 的 `crc32` 为 8 位大写十六进制。

| 动作 | 请求字段（action 之后） | 范围与校验 | 成功响应字段（`OK|CALIBRATE` 之后） | 行为 |
| --- | --- | --- | --- | --- |
| `RESET` | 无 | 无活动测试时执行 | `RESET|0` | 参数回到未完成默认值，`complete=0`、`verified_mask=0`、`calibrated=0`、`fault=NONE`、测试状态 `IDLE` |
| `SET_VERSION` | `cal_ver` | uint32 `1..4294967295` | `SET_VERSION|cal_ver|0` | 写版本并清除验证掩码与 `calibrated` |
| `SET_MAP` | `map_fl|map_fr|map_rl|map_rr` | 每项 `1..4`，四项互不重复 | `SET_MAP|fl|fr|rl|rr|0` | 设置 FL/FR/RL/RR 到 M1..M4 映射，清除验证掩码与 `calibrated` |
| `SET_SIGNS` | `enc_fl|enc_fr|enc_rl|enc_rr|mot_fl|mot_fr|mot_rl|mot_rr` | 每项 `-1` 或 `1` | `SET_SIGNS|enc_fl|enc_fr|enc_rl|enc_rr|mot_fl|mot_fr|mot_rl|mot_rr|0` | 独立设置编码器与电机符号，清除验证掩码与 `calibrated` |
| `SET_WHEEL` | `wheel|counts_per_m|pwm_start|pwm_deadzone|speed_deadzone_mm_s` | `wheel 0..3`；`counts_per_m 100..200000`；`pwm_start 200..4000`；`pwm_deadzone 0..pwm_start`；`speed_deadzone_mm_s 0..50`；若 `pwm_max` 已设置须满足 `pwm_start<=pwm_max` | `SET_WHEEL|wheel|counts_per_m|pwm_start|pwm_deadzone|speed_deadzone_mm_s|0` | 写单轮参数，清除验证掩码与 `calibrated` |
| `SET_TURN` | `forward_scale_permille|turn_effective_track_mm|turn_scale_permille` | `800..1200`；`50..1000`；`500..1500` | `SET_TURN|forward_scale_permille|turn_effective_track_mm|turn_scale_permille|0` | 写前进与转向等效几何参数，清除验证掩码与 `calibrated` |
| `SET_LIMITS` | `max_speed_mm_s|pwm_max` | `max_speed_mm_s 50..200`；`pwm_max 200..4000`；须满足 `pwm_max>=max(pwm_start)` | `SET_LIMITS|max_speed_mm_s|pwm_max|0` | 写运行上限，清除验证掩码与 `calibrated` |
| `GET` | `section`（`WHEEL` 后接 `wheel`） | `section` 取 `STATUS`/`MAP`/`SIGNS`/`WHEEL`/`TURN`/`LIMITS`/`TEST`；`WHEEL` 的 `wheel 0..3` | 见下方分节定义 | 读取快照，保持标定与验证状态不变 |
| `CHECK` | 无 | `complete=1` 且范围有效 | `CHECK|1|calibrated|verified_mask` | 依据完整有效参数计算并返回 `calibrated`（满足 `complete`、范围与 `pwm_max>=max(pwm_start)` 时为 1），`verified_mask` 原样作为诊断证据返回；不修改参数 |
| `RAW` | `wheel|pulse|duration_ms` | `wheel 0..3`；`pulse` 为 `0` 或幅值 `200..pwm_max` 的带符号整数；`duration_ms 50..2000` | `RAW|ACCEPTED|duration_ms` | 校验完整性与无故障后启动原始 PWM 台架测试，结果由 `GET TEST` 返回 |
| `WHEEL` | `wheel|speed_mm_s|duration_ms` | `wheel 0..3`；`speed_mm_s` 绝对 `50..max_speed_mm_s` 的带符号整数；`duration_ms 50..2000` | `WHEEL|ACCEPTED|duration_ms` | 启动单轮闭环测试，结果由 `GET TEST` 返回 |
| `STRAIGHT` | `speed_mm_s|duration_ms` | `speed_mm_s 50..max_speed_mm_s`；`duration_ms 50..2000` | `STRAIGHT|ACCEPTED|duration_ms` | 启动四轮前进台架测试，结果由 `GET TEST` 返回 |
| `TURN` | `turn_rate_mdeg_s|duration_ms` | `turn_rate_mdeg_s` 绝对 `5000..30000` 的带符号整数；`duration_ms 50..2000` | `TURN|ACCEPTED|duration_ms` | 启动原地转向台架测试，结果由 `GET TEST` 返回 |
| `STRAIGHT_DISTANCE` | `distance_mm|speed_mm_s` | `distance_mm 50..1000`；`speed_mm_s 50..max_speed_mm_s`；派生 `timeout_ms=max(3000, 3*ceil(distance_mm*1000/speed_mm_s))` | `STRAIGHT_DISTANCE|ACCEPTED|timeout_ms` | 以当前朝向为目标朝向闭环直行到估计距离，20 mm 容差停车；超时 `TEST_TIMEOUT`、500 ms 无计数或过载立即停车，结果由 `GET TEST` 返回 |
| `TURN_ANGLE` | `angle_mdeg|turn_rate_mdeg_s` | `angle_mdeg` 为带符号 `±3000..±180000` 非零整数；`turn_rate_mdeg_s 5000..30000` 幅值；派生 `timeout_ms=max(3000, 3*ceil(abs(angle_mdeg)*1000/turn_rate_mdeg_s))` | `TURN_ANGLE|ACCEPTED|timeout_ms` | 按最短方向闭环转向到带符号目标角，3000 mdeg 容差停车；超时 `TEST_TIMEOUT`、500 ms 无计数或过载立即停车，结果由 `GET TEST` 返回 |
| `STOP` | 无 | 任意时刻可执行 | `STOP|1` | 清除活动标定测试、立即输出四轮停车，测试状态置 `ABORTED`、fault=`STOPPED`；不影响任务 STOP |
| `CLEAR_FAULT` | 无 | 无活动测试时执行 | `CLEAR_FAULT|calibrated` | 清除锁存 `fault` 为 `NONE`，保持参数与 `verified_mask`，`calibrated` 在故障清除后保持 0，重新 `CHECK` 后按完整有效参数恢复 |
| `SAVE` | 无 | 任务 `idle`/`ready`、无活动任务/测试、四轮目标/输出停车且轮速停稳；`complete=1`、范围有效、`calibrated=1`、`fault=NONE` | `SAVE|generation|calibrated` | 将当前状态导出为 CAL1 v1 记录写入非当前页，最后写 commit 并回读校验；相同载荷不擦写；未停车/测试或运动未停稳返回 `BUSY`，未校准/参数不完整返回 `INCOMPLETE`、故障锁存返回 `FAULT`（平台内部 `NOT_CALIBRATED` 归一化），序列化失败返回 `RANGE`，写失败返回 `FLASH_IO` 且旧页保持有效 |
| `LOAD` | 无 | 与 `SAVE` 相同待机停车前置条件 | `LOAD|generation|calibrated` | 读取最新有效页并导入 RAM，不写 Flash；无有效记录返回 `NO_SAVED`，校验/读取失败返回 `FLASH_IO`，均保持 RAM 原状态；未停车/测试返回 `BUSY`，任务故障锁存返回 `FAULT` |
| `DEFAULTS` | 无 | 无活动测试、任务非 countdown/running 且四轮停车 | `DEFAULTS|0` | RAM 恢复内置未完成默认值，不写 Flash；与 `RESET` 的 RAM 效果和响应形态一致 |
| `DIAG` | 无 | 任意状态可查询 | `DIAG|schema|length|generation|slot|crc32|slot0_valid|slot1_valid|cal_ver|complete|calibrated|verified_mask|fault` | 只读；`schema=1`，无有效页时 `length=0/generation=0/slot=-1/crc32=00000000`，两页有效标志 `0/1`，后五项与 `GET STATUS` 一致；`crc32` 为 Flash 头部记录 CRC（头前缀+126 字节载荷） |

- `GET` 分节响应：
  - `GET|STATUS|cal_ver|complete|calibrated|verified_mask|fault`：`complete`、`calibrated` 为 `0/1`，`verified_mask` 为 `0..15`，`fault` 为 `NONE`、`WHEEL_NO_COUNT` 或 `CONTROL_OVERRUN`；`SET_VERSION` 前 `cal_ver=0`。
  - `GET|MAP|fl|fr|rl|rr`。
  - `GET|SIGNS|enc_fl|enc_fr|enc_rl|enc_rr|mot_fl|mot_fr|mot_rl|mot_rr`。
  - `GET|WHEEL|wheel|counts_per_m|pwm_start|pwm_deadzone|speed_deadzone_mm_s`。
  - `GET|TURN|forward_scale_permille|turn_effective_track_mm|turn_scale_permille`。
  - `GET|LIMITS|max_speed_mm_s|pwm_max`。
  - `GET|TEST|state|test_action|wheel|duration_ms|elapsed_ms|enc_fl|enc_fr|enc_rl|enc_rr|distance_mm|heading_delta_mdeg|fault`：`state` 取 `IDLE/RUNNING/COMPLETED/ABORTED/FAULT`；`test_action` 取 `NONE/RAW/WHEEL/STRAIGHT/TURN/STRAIGHT_DISTANCE/TURN_ANGLE`；`wheel` 对 RAW/WHEEL 为 `0..3`，对其他测试与 IDLE 为 `-1`；`duration_ms` 对台架动作为请求时长，对距离/角度动作为派生 `timeout_ms`；`elapsed_ms` 为实际耗时 `0..timeout_ms`；`enc_*` 为测试区间内应用 `encoder_sign` 后的带符号计数；`distance_mm` 为单轮/直行/距离标定估计距离，`heading_delta_mdeg` 为转向/角度标定估计变化，其他测试为 `0`；`fault` 取 `NONE/WHEEL_NO_COUNT/CONTROL_OVERRUN/STOPPED/TEST_TIMEOUT`。
- 测试完成时更新 `verified_mask`（台架诊断证据）：`RAW`/`WHEEL` 在对应轮产生非零编码器增量且测试状态 `COMPLETED` 时置该轮位；`STRAIGHT`/`STRAIGHT_DISTANCE` 要求四轮前向计数为正且非零、`TURN`/`TURN_ANGLE` 要求左右两侧计数符号与转向方向一致且非零，满足时一次置四轮位；任一目标轮 500 ms 无计数或派生超时/控制过载进入 `FAULT` 并清空本次未通过轮的验证位。`GET TEST` 结果在任务或新标定测试开始时覆盖。
- 标定状态通过 03 的 `STATUS` 暴露：03 `STATUS` 返回 `calibrated` 字段（0/1）与 `fault` 字段；启动自动加载有效保存记录后 `calibrated=1`，`EXECUTE` 校验 `calibrated=1`，否则返回 `NOT_CALIBRATED`。标定测试期间 03 对 `BEGIN/POINT/COMMIT/EXECUTE` 返回 `BUSY`，`STATUS`、`RESULT`、`STOP`、`CALIBRATE GET/DIAG/STOP` 保持可受理；`SAVE`/`LOAD` 在活动任务、非待机停车或活动测试时返回 `BUSY`，`DEFAULTS`/`RESET` 在活动任务或测试时返回 `BUSY`。

### 7. 标定 JSON、主机模型与上传序列

- `tools/route_editor/calibration.py` 提供标定 JSON 的加载、严格校验、规范化、当前字段比较与 `CALIBRATE` 动作序列生成；`examples/calibration/calibration.example.json` 给出合法示例。JSON 结构：

```json
{
  "format_version": 1,
  "calibration_version": 1,
  "date": "YYYY-MM-DD",
  "ground": "地面与场地描述",
  "load": "负载与电池状态描述",
  "firmware_sha256": "<64 位十六进制>",
  "wheel_map": {"fl": 1, "fr": 2, "rl": 3, "rr": 4},
  "encoder_sign": {"fl": 1, "fr": 1, "rl": 1, "rr": 1},
  "motor_sign": {"fl": 1, "fr": 1, "rl": 1, "rr": 1},
  "wheels": {
    "fl": {"counts_per_m": 5000, "pwm_start": 200, "pwm_deadzone": 0, "speed_deadzone_mm_s": 0},
    "fr": {"counts_per_m": 5000, "pwm_start": 200, "pwm_deadzone": 0, "speed_deadzone_mm_s": 0},
    "rl": {"counts_per_m": 5000, "pwm_start": 200, "pwm_deadzone": 0, "speed_deadzone_mm_s": 0},
    "rr": {"counts_per_m": 5000, "pwm_start": 200, "pwm_deadzone": 0, "speed_deadzone_mm_s": 0}
  },
  "turn": {"forward_scale_permille": 1000, "effective_track_mm": 200, "scale_permille": 1000},
  "limits": {"max_speed_mm_s": 200, "pwm_max": 4000}
}
```

- 校验规则与第 6 节范围一致：`format_version=1`、整数类型（布尔值拒绝）、`wheel_map` 为 1..4 排列、符号 ±1、每轮字段范围、`pwm_max >= max(pwm_start)`、`firmware_sha256` 为 64 位十六进制、`date` 为 `YYYY-MM-DD`；错误信息给出字段路径与范围。
- 首次向导与持久化流程：窗口连接后读取 `STATUS` 与 `CALIBRATE DIAG`；无有效保存或 `calibrated=0` 时进入首次向导，依次引导架空手转核对与 `RAW`/`WHEEL` 逐轮测试、输入映射/符号/`pwm_start`/`pwm_deadzone` 并发送 `RESET`（或 `DEFAULTS`）→ `SET_VERSION` → `SET_MAP` → `SET_SIGNS` → `SET_WHEEL`×4 → `SET_TURN` → `SET_LIMITS` → `GET` 读回比对；随后引导 `STRAIGHT_DISTANCE` 与 `TURN_ANGLE` 测量并输入尺量距离/角度迭代参数，重复 `SET_TURN`/`SET_WHEEL` 与 `GET` 核对 → `CHECK` → 显式 `SAVE`。保存成功响应给出 `generation/calibrated`，`DIAG` 给出 schema/len/generation/slot/CRC，之后复位/上电自动加载最新有效记录，窗口直接显示 `calibrated=1` 并可执行路线；`LOAD` 重新读取保存记录，`DEFAULTS` 仅恢复 RAM 默认值，保存失败时旧页保持有效并在窗口显示 `FLASH_IO`。标定 JSON 可通过可选导入序列（`RESET`→各 `SET_*`→`GET`→`CHECK`）恢复后再按需 `SAVE`，作为备份与证据路径；标定测试进行期间 `SET_*`/`SAVE`/`LOAD`/`DEFAULTS` 被拒绝为 `BUSY`。

## Risks / Trade-offs

- [OEN 修复后仍存在历史停轮] → 台架逐轮执行手转、RAW 200 脉冲、编码器计数、通道与接线核对，把根因、修复与四轮响应写入证据；映射与符号表允许按实际安装纠正。
- [M2/M3 A/B 相反与机械安装方向导致符号混淆] → `encoder_sign` 与 `motor_sign` 分离并分别测试；JSON 与固件使用同一字段名，主机测试覆盖符号组合。
- [10 ms 周期抖动、tick 换算误差或积分截断导致速度漂移] → tick 差值先按 `tick_hz` 换算毫秒，速度反馈按 `delta_counts*1000000/(counts_per_m*dt_ms)` 并使用余数保留或浮点累计，积分限幅与输出饱和；主机测试覆盖 8/15/25 ms 变步长、非 1000 Hz tick 与小增量累计。
- [低速死区、重复叠加与 500 ms 无计数误触发] → 标定从 200 脉冲逐级起步量测 `pwm_start`/`pwm_deadzone`/`speed_deadzone_mm_s`；闭环输出采用一次 `pwm_start` 最小值映射，`pwm_deadzone` 用于死区测量与诊断并避免重复叠加；低于速度死区的目标按零请求处理并清零无计数计时；台架测试记录每级 PWM 与计数。
- [2 秒台架测试不足以完成 1 米/90° 且 02 与 03/04 实板先后耦合] → 增加 `STRAIGHT_DISTANCE`/`TURN_ANGLE` 闭环动作与派生超时，02 核心及台架通过本地诊断入口和闭环动作独立验证；1 米/90° 最终验收基准使用 04 任务路线，03 串口集成后回归协议动作。
- [约定与长时测试重试] → 运动测试请求立即返回 `ACCEPTED` 并由 03 请求缓存保证重试幂等，结果通过 `GET TEST` 轮询；`STRAIGHT_DISTANCE`/`TURN_ANGLE` 使用派生超时覆盖长距离/大角度，客户端按 `timeout_ms` 轮询。
- [Flash 写失败、掉电或新页损坏导致标定丢失] → 双页交替写入，目标页最后写 commit；写前不擦旧页，写后回读校验，失败保留旧页并返回 `FLASH_IO`；启动自动加载与 `DIAG` 报告两页有效标志、schema/len/generation/CRC；`LOAD` 可回退最新有效页。
- [标定写入与运动/任务并发] → 只有显式 `SAVE` 写 Flash，且仅待机停车可写；`SAVE`/`LOAD` 检查任务 `idle`/`ready`、无 countdown/running、无活动标定测试且四轮目标为 0，持标定互斥锁并保持停车输出，其他情况返回 `BUSY`。
- [Flash 保留页与程序镜像重叠] → 01 链接脚本与构建检查将程序限制在 252 KiB（`0x08000000..0x0803F000`），越界或重叠直接阻断；`flash_store_at32` 拒绝保留区外读写擦除。
- [协议字段在 C 与 Python 两侧不一致] → 范围常量、动作表、CAL1 schema 与 `DIAG` 字段由共享测试向量覆盖，主机测试比对 JSON 校验、动作序列、持久化响应与固件解析结果；差异先更新合同与 06 客户端。

## Migration Plan

- 从 01 基线镜像开始，先加入含 OEN/CCTRL 修正的 `motor_driver`、`encoder` 与停车默认路径，确认四轮初始化与停转问题记录；再加入 `motion_control`、tick 频率换算实际 dt、目标朝向直行修正、速度环、里程计与故障保护。
- 接入 `calibration`、`route_service`/`protocol_port`、`calibration_diag` 与 `CALIBRATE` 动作（含 `SAVE/LOAD/DEFAULTS/DIAG`），先通过本地诊断入口完成主机测试（范围、状态机、500 ms 故障、变 dt、闭环距离/角度动作、双页记录、失败保留旧页、启动自动加载、CAL1 schema/CRC、动作序列与读回）与交叉编译检查，证据写入 `evidence/host/motion/`；03 串口集成和 04 任务路线接入后回归同一动作核心。
- 实板在集中烧录最终综合镜像后按“识别轮位与供电 → 手转编码器 → 原始 PWM 200 起步与逐轮标定 → 死区与 500 ms 故障 → 1 米/90° 各五次 → 显式 SAVE → 复位自动加载验证”顺序推进；参数迭代使用闭环标定动作与窗口向导，最终 1 米/90° 基准使用 04 任务路线复测；证据写入 `evidence/hardware/calibration/` 与 `evidence/hardware/motion/`，示例写入 `examples/calibration/`。
- 03 接入 `route_service`/`protocol_port` 分发、`STATUS` 字段与 `DIAG` 响应，04 接入 `motion_cmd_straight(speed, target_heading)`/位姿接口与任务故障，06 接入首次标定向导、`SAVE/LOAD/DEFAULTS/DIAG` 面板与可选 JSON 导入；启动自动加载已保存配置，各阶段保留上一版 `route_car` 与匹配标定 JSON，回退时恢复上一版产物与标定文件，课程目录保持原样。
