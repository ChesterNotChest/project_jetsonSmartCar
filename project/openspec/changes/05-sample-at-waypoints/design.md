# Design

## Context

见 `proposal.md`。本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md`、`03-add-serial-route-service/design.md` 和 `04-execute-polyline-missions/design.md` 为输入，实现路点停稳后的 MQ-2 与 PM2.5 采样、共享 ADC2 调度、质量记录、策略执行与结果数据源。项目内路径相对 `project/`，课程来源路径相对仓库根。

- 课程来源与复用：`exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/gas/gas.c` 与 `gas.h` 的 PA4/ADC2_IN4、12 位结果与 `adc/4095×100%`；`exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/PM25/pm25.c` 与 `pm25.h` 的 PA6/ADC2_IN6、PC8 低有效 LED、280 µs/23 µs/9680 µs 时序及 `0.17×adc−0.1`；`exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/sensor_adc/sensor_adc.{c,h}` 的 ADC2 独立/右对齐/单通道/软件触发/28.5 周期采样与超时哨兵 `0xFFFF`；`exp_3/task6/REPORT.md` 与 `HARDWARE_REQUIREMENTS.md` 记录用户实板确认 MQ-2/PM2.5 采集，以及课程文档 PA4/CH4 与 CH5 矛盾按 PA4/ADC2_IN4 落地。`exp_3/task8/src/vendor/hihope/HIHOPE-HH-SLHSP104/demo/task8_common/task8_common.h` 的 tick→ms 换算和 `task8_msgq`/`task8_chassis` 的固定队列/互斥/线程用法作为 RTOS 实现参考；`exp_3/task8/firmware/README.md` 记录的 `OsMemFree check error` 保持未解决，本 change 采用启动一次性创建、持续复用、运行期零堆分配的对象生命周期。
- 平台约束：`exp_2/task4/runfix/RUN_FIX_REPORT.md` 的 OEN/CCTRL 修复、heap 边界和 USART1 PA9/PA10 由 01/02/03 进入 `route_car`；ADC2 上电校准一次，MQ-2 与 PM2.5 的 ADC 输入电压不超过 3.3 V，PA4–PA6 的 SPI1 复用冲突按传感器文档通道使用；PM2.5 脉冲定时使用 01 资源表分配的 TMR3。
- 项目边界：04 的运动线程拥有任务状态机、10 ms 控制周期和时间基准 `ack_sent_tick`，在采样路点完成 `ARRIVE_STOP` 200 ms 停稳与 `dwell_ms` 后发起采样；05 采样工作线程执行传感器与 ADC 操作，结果经有界队列返回运动线程写入 `result_store`；03 通过结果快照分页提供 samples。

## Goals / Non-Goals

**Goals:**

- 仅在 04 到点停车、200 ms 停稳与 `dwell_ms` 完成后采样；单点从启动到结果返回不超过 1000 ms，期间四轮目标速度保持 0。
- 共享 ADC2 由互斥锁保护，通道选择、转换与超时释放覆盖全部路径；ADC 等待、格式化与延时位于临界区外，运动线程 10 ms 周期与编码器中断持续运行。
- 按课程引脚与公式记录 MQ-2 的 `gas_adc`/`gas_permille` 与 PM2.5 的 `pm_adc`/`pm_course_milli`、OK/TIMEOUT/INVALID 质量；PM2.5 脉冲时序在实板用示波器量测，PC8 在所有退出路径恢复高电平。
- 实现 128 条采样记录/`records_truncated`、CONTINUE/STOP 策略、同一 run_id 的稳定分页与结果版本变化检测；运行期不动态分配内存。
- 主机验证覆盖 ADC 争用、超时释放、时序、质量、预算、策略、容量、记录字段与分页；实板验证正常采样、超时/容量故障注入、策略与连续运行稳定性。

**Non-Goals:**

- 02/04 负责轮运动、折线状态机与倒计时。
- 03 负责串口与结果编码，06 负责窗口和结果显示。
- 基础采样使用 MQ-2 和 PM2.5，输出注明课程公式、单位和未现场标定状态；光照和 BME280 保留历史记录。
- 课程源码和历史固件保持原样，采样记录驻 RAM。

## Decisions

### 1. 模块、线程与消息边界

- `firmware/src/sampling/sensor_adc.{c,h}`：ADC2 启动初始化、校准与共享读取接口，内部持有启动创建的互斥锁。
- `firmware/src/sampling/sensor_mq2.{c,h}` 与 `firmware/src/sampling/sensor_pm25.{c,h}`：按课程引脚/时序执行单次采样并输出传感器字段与质量。
- `firmware/src/sampling/sampling_service.{c,h}`：采样工作线程、任务/结果有界队列、1000 ms 预算控制、取消与迟到结果过滤；模块采用整数换算与固定格式化输出。
- 采样线程与队列在启动阶段一次性创建并持续复用：`sample_job_q` 与 `sample_result_q` 各 4 × 48 字节（登记在 `firmware/src/platform/route_car_resources.h`）、静态工作线程栈 4096 字节、ADC 互斥锁与 TMR3 脉冲定时资源登记到 01 资源表；运行期复用启动对象与静态缓冲，零动态分配。
- 04 向 05 投递任务 `{run_id, point_index, job_seq, timestamp_ms, x_mm, y_mm, heading_mdeg}`；05 返回 `{run_id, point_index, job_seq, gas_adc, gas_permille, gas_quality, pm_adc, pm_course_milli, pm_quality, fault_token}`。04 校验匹配的 run_id/point_index/job_seq 且在预算内后，将记录写入 `result_store` 并递增版本；取消、STOP 或 1000 ms 超时后到达的结果丢弃。
- 05 检查记录容量由运动线程在派发采样前通过 `result_store` 判定：已有 128 条记录时不派发传感器任务，置 `records_truncated=true` 返回 `SAMPLE_CAPACITY`，由 04 按策略继续或停车。测试构建定义 `ROUTE_CAR_TEST_HOOKS` 提供预填记录数的注入入口，用于实板容量/STOP 策略验证；发布构建关闭该宏。

### 2. 共享 ADC2 与转换超时

- ADC2 在启动阶段一次性配置：独立模式、12 位右对齐、单通道、非连续、非扫描、软件触发、通道采样时间 28.5 周期，并使能后完成校准初始化与启动；校准初始化与校准启动循环各设 20 ms 超时，超时标记 ADC 不可用并继续启动。读取前设置目标通道（MQ-2 为 4，PM2.5 为 6）。
- 每次转换在互斥锁内执行：取锁、选择通道、清完成标志、软件触发、在互斥锁内等待转换完成（上限 10 ms 或剩余任务预算）、读取结果并释放锁。取锁或转换超时返回内部哨兵 `0xFFFF` 并在所有路径释放锁；互斥锁等待转换期间中断保持开启。
- 临界区仅覆盖寄存器位操作与短游标复制，禁止长中断锁；互斥锁覆盖通道选择到转换读取，读数格式化、记录构造与队列操作在互斥锁外。ADC 等待使用单调 tick 与 DWT 周期计数换算微秒/毫秒，tick 频率通过 `osKernelGetTickFreq()` 取得（当前配置 1000 Hz）。
- 转换超时、互斥锁获取超时、通道配置无效或读取值越界映射为质量与串口无效值：超时/取锁失败/ADC 初始化失败为 `TIMEOUT`，原始值越界或更新失败为 `INVALID`；内部哨兵 `0xFFFF` 在串口字段映射为 -1，转换值填空值 -1。

### 3. 传感器字段、公式与质量

- MQ-2（PA4/ADC2_IN4）：成功读取 raw_adc 0–4095，`gas_adc=raw_adc`，`gas_permille=(raw_adc×1000+2047)/4095` 整数除法（2048→500 即 50.0%，4095→1000）；超时/初始化失败输出 `gas_adc=-1`、`gas_permille=-1`、`gas_quality=TIMEOUT`；raw>4095 输出 `gas_adc=-1`、`gas_permille=-1`、`gas_quality=INVALID`；内部 ADC 哨兵 `0xFFFF` 映射为 -1。公式标识 `MQ2_ADC_RATIO_V1`、ADC 比例单位 `%`（窗口以 `gas_permille/10` 显示）、标定状态 `course_uncalibrated`。
- PM2.5（PA6/ADC2_IN6、PC8）：PC8 初始化高电平（LED 灭）；每次采样拉低 PC8，等待 280 µs，触发 ADC 转换，转换完成后保持低电平 23 µs，再拉高 PC8，等待 9680 µs 恢复期进入下一周期（周期约 10 ms）。`pm_adc=raw_adc`，`pm_course_milli=170×raw_adc−100`（raw=100→16900 即 16.900 µg/m³；raw=0→-100 即 -0.100 µg/m³ 且 `pm_quality=INVALID`，保留负换算值；raw=4095→696050）；超时/初始化失败输出 `pm_adc=-1`、`pm_course_milli=-1`、`pm_quality=TIMEOUT`；raw>4095 输出 `pm_adc=-1`、`pm_course_milli=-1`、`pm_quality=INVALID`。公式标识 `PM25_COURSE_V1`、单位 `µg/m³`（窗口以 `pm_course_milli/1000` 显示）、标定状态 `course_uncalibrated`。
- 时序实现：280 µs 低脉冲、23 µs 恢复高电平与 9680 µs 恢复期使用 01 资源表分配的 TMR3（内部 1 MHz 计数）产生时间基准，PC8 写操作与 TMR3 启停/状态读取使用短临界区；恢复等待通过 TMR3 定时或 `osDelay` 让出 CPU，临界区内仅执行微秒级寄存器操作。PC8 在 ADC 初始化/校准开始前、转换失败、超时、取消、任务结束与错误路径均恢复高电平，ADC 初始化失败时 PC8 保持高电平。

### 4. 采样预算、策略与故障映射

- 单点预算从 04 派发任务时刻计时 1000 ms，覆盖 MQ-2、PM2.5、共享 ADC 取锁与转换；05 工作线程在 1000 ms 到期时停止继续采集并返回已完成字段，未完成传感器置 `TIMEOUT`，恢复 PC8 高电平。04 在 1000 ms 预算到达时也结束等待并应用策略。
- 正常顺序先 MQ-2 后 PM2.5，两路合计约 10 ms 量级；某一路失败后记录该路质量并继续另一路，仍生成一条记录（容量未满时）。
- `fault_token` 判定：任一传感器 `TIMEOUT` → `SAMPLE_TIMEOUT`；否则任一 `INVALID` → `SAMPLE_INVALID`；记录满未派发 → `SAMPLE_CAPACITY`；全部 `OK` → `NONE`。04 按路线策略处理：`CONTINUE` 记录后继续，`STOP` 停车并转 `fault` 且 fault 取对应 token。
- 采样记录结构在 `firmware/src/mission/result_store.{c,h}` 中定义（04 提供存储与版本接口），字段为：

```c
typedef struct {
    uint32_t run_id;
    uint32_t timestamp_ms;
    int32_t  x_mm;
    int32_t  y_mm;
    int32_t  heading_mdeg;
    int32_t  pm_course_milli;
    int16_t  gas_adc;
    int16_t  gas_permille;
    int16_t  pm_adc;
    uint8_t  point_index;
    uint8_t  gas_quality;
    uint8_t  pm_quality;
    uint8_t  flags;
    uint8_t  reserved[2];
} sample_record_t;
```

- `sample_record_t` 为 36 字节（4×6 + 2×3 + 1×4 + 2 = 36），`run_id` 用于内部关联，串口 `SAMPLES` 字段按合同顺序 `point_index,timestamp_ms,x_mm,y_mm,heading_mdeg,gas_adc,gas_permille,gas_quality,pm_adc,pm_course_milli,pm_quality` 输出；`flags` bit0 表示标定状态（0=课程公式未现场标定，1=现场标定），bits1–2 为 MQ-2 公式标识（1→`%`），bits3–4 为 PM2.5 公式标识（1→`µg/m³`）；128 条记录占用 4608 字节。`timestamp_ms` 相对 `ack_sent_tick`，同一路点最多一条记录。

### 5. 结果分页、版本与复位

- 04 的运动线程是 `result_store` 唯一写入者：追加 samples 时写入记录、更新 `sample_count`、`records_truncated` 并递增 `result_version`；运行中 RESULT 由 03 返回 `BUSY`，终态分页每页复制至多 8 条且 `kind=SAMPLES`，分页期间新任务/新 COMMIT 替换结果时 03 返回 `RESULT_CHANGED`。默认 USB 保持连接可连续查询并由窗口完成采样与结果回读；可选脱线验收中 USB 拔出期间采样继续写入 RAM 结果槽，重连后按同一 run_id 读取。摘要中的 `calibration_version` 来自 02 启动自动加载或当前 `CHECK` 后的标定状态。
- 记录按追加顺序排列，offset 0 为最早记录；旧 run_id 清空后返回无结果。复位、成功 COMMIT 与新 run 受理清空 samples、计数与 `records_truncated` 并递增版本；记录驻留 RAM。
- 05 向 `tests/protocol/fixtures/` 提供 samples 记录字段定义与固定测试向量（正常/超时/无效/双路质量/-1 无效值/36 字节布局），与 03 的字段表和 06 的解析共用。

### 6. 资源与 RAM 预算

- 采样记录 128 × 36 = 4608 字节，位于 `result_store`；采样任务/结果队列各 4 × 48 字节，共 384 字节，启动时一次分配。工作线程静态栈为 4096 字节，ADC/传感器控制状态逐符号登记在资源表。最终 ELF/MAP 与 `route_car_resources.json` 联合核算 96 KiB RAM、线程栈和链接堆边界，运行期复用已有对象。
- 启动阶段注册采样线程、4 × 48 字节采样队列、互斥锁与 TMR3 到 01 资源表；运行期任务通过轮转队列槽复用，覆盖单次上电的完整生命周期。

## Risks / Trade-offs

- [ADC2 共享访问阻塞控制线程] → ADC 操作在采样工作线程执行，运动线程仅收发定长消息；互斥锁覆盖转换序列且等待设上限，运动线程保持 10 ms 控制周期并记录 `max_control_interval_us`；实板验证 ≤20000 µs。
- [PM2.5 280 µs/23 µs 脉冲受调度与主频影响] → 使用 01 资源表分配的 TMR3 产生 280 µs 低脉冲、23 µs 恢复与 9680 µs 恢复期定时，临界区限制在 PC8/TMR3 短操作；实板用示波器量测低脉宽、恢复点、恢复期与约 10 ms 周期并记录。
- [课程文档 PA4/CH4 与 CH5 矛盾及 3.3 V 上限] → 按用户实板确认的 PA4/ADC2_IN4 落地，任务与证据记录引脚/通道；上板前测量 MQ-2 AOUT 与 PM2.5 VO 电压在 3.3 V 以内，PA4–PA6/SPI1 复用按底板实际走线确认。
- [MQ-2/PM2.5 换算采用课程公式] → 记录保留课程公式标识、单位与 `course_uncalibrated` 标定状态；报告和窗口分别标注课程换算值与现场标定值。
- [32 点路线单次任务最多 32 条记录] → 容量与 STOP 策略通过主机注入 128 条记录与 `ROUTE_CAR_TEST_HOOKS` 测试构建预填验证；发布构建关闭测试宏，证据标注测试构建与参数。
- [STOP 或超时与采样结果竞争] → 任务带 `job_seq`，结果在预算内且匹配当前 run_id/point_index 时由运动线程接收；取消时工作线程在安全点恢复 PC8 高电平并丢弃过期结果。
- [任务 8 的 `OsMemFree check error` 回收缺陷] → 采样线程、队列、互斥锁在启动创建并在单次上电生命周期内持续复用，运行期零堆分配/释放；连续任务测试记录堆与对象余量，证据记录测试版本与结果。

## Migration Plan

- 保留课程既有传感器固件与产物。按 01 的 `route_car` 构建入口新增 `firmware/src/sampling/` 模块并登记资源，先在主机用虚拟 ADC 时序/锁竞争/虚拟时钟运行采样单元与策略测试，再接入 04 任务消息和 03 分页接口；全部软件完成主机测试、ARM 构建与 DSH 复查后由 07 集中烧录最终综合固件并执行实板记录。
- 部署顺序：01 资源表、Flash 保留页与 ADC2/定时器分配 → 02/03/04 基础、标定持久化与任务 → 05 采样（本 change）→ 06 窗口首次向导与结果显示 → 07 单次集中烧录与综合验收。
- 回退策略：保留上一版 `dist/firmware/route_car.*` 与 manifest；采样回归失败时恢复上一版综合产物与匹配标定 JSON；课程 task6 独立产物继续保留在 `exp_3/task6/`。
