# route_car 采样模块（change 05）

本目录实现 `route_car` 的路点停稳后 MQ-2 / PM2.5 采样软件：共享 ADC2 驱动、课程换算、
质量标记、PM2.5 脉冲时序、4 × 48 字节任务/结果队列对接和诊断缓存。实板烧录后的物理
校准与示波器时序记录由用户完成，当前仓库只包含真实核心、主机桩驱动测试和待实测说明。

## 引脚、通道与公式

| 项目 | 配置 / 公式 | 说明 |
| --- | --- | --- |
| MQ-2 | PA4 / ADC2_IN4，12 位右对齐，28.5 周期 | `gas_adc = raw`（0–4095，失败 -1） |
| MQ-2 换算 | `gas_permille = (raw * 1000 + 2047) / 4095` | 整数除法；2048→500（50.0%），4095→1000；失败 -1 |
| PM2.5 ADC | PA6 / ADC2_IN6，12 位右对齐，28.5 周期 | `pm_adc = raw`（0–4095，失败 -1） |
| PM2.5 换算 | `pm_course_milli = 170 * raw - 100` | 单位 0.001 µg/m³；raw=0→-100 且 INVALID，raw=100→16900，raw=4095→696050 |
| PM2.5 脉冲 | PC8 低 280 µs → ADC 触发/转换 → 保持低 23 µs → PC8 高 → 恢复 9680 µs | 约 10 ms 周期；所有退出路径 PC8 恢复高电平 |
| 公式标识 | MQ-2 `MQ2_ADC_RATIO_V1`（%），PM2.5 `PM25_COURSE_V1`（µg/m³） | 标定状态 `course_uncalibrated`（`SAMPLING_COURSE_CALIBRATED=0`） |

内部 ADC 失败哨兵为 `0xFFFF`（`SENSOR_ADC_INVALID` / `SAMPLING_ADC_INVALID_RAW`）；传给
任务层的结果中映射为 `-1` 与对应质量。

质量枚举：`SAMPLING_QUALITY_OK=0`、`TIMEOUT=1`、`INVALID=2`。映射规则：

- ADC 初始化/校准失败、互斥锁取锁超时、转换等待超时、内部哨兵 `0xFFFF` → `TIMEOUT`，
  字段为 `-1/-1`（PM 的 `pm_course_milli=-1`）。
- 非哨兵原始值 `>4095` → `INVALID`，字段 `-1/-1`；PM raw=0 的负换算保留
  `pm_adc=0, pm_course_milli=-100` 并标 `INVALID`。
- 任务故障 token：任一 `TIMEOUT`→`SAMPLE_TIMEOUT`；否则任一 `INVALID`→`SAMPLE_INVALID`；
  全部 `OK`→`NONE`。记录容量满由 04 在派发前判定并返回 `SAMPLE_CAPACITY`。

## 共享 ADC2 与 TMR3 时序

- `sensor_adc_init()` 在启动阶段一次性配置 ADC2：独立模式、12 位右对齐、单通道、非扫描、
  非连续、软件触发、28.5 周期采样，并完成上电校准。校准初始化和校准启动循环各限时
  20 ms；超时后标记 ADC 不可用并返回，采样线程继续运行，后续传感器读数报告 `TIMEOUT`。
- 共享 ADC 互斥锁使用平台启动创建的 `route_car_adc_mutex()`（`adc_mutex`），不在采样
  模块内新建或删除。每次转换持锁完成“清完成标志 → 选择通道 → 软件触发 → 有界等待 →
  读取结果”，成功、转换超时、取锁超时、零预算和测试注入等所有路径均释放锁。
- 取锁上限 `min(50 ms, 剩余单点预算)`，转换等待上限 `min(10 ms, 剩余预算)`。等待期间
  不关闭中断；临界区仅用于 PC8 写操作、取消标记/诊断快照等微秒级操作。格式化、队列
  操作和传感器换算都在互斥锁与临界区之外。
- PM2.5 先通过 `sensor_adc_lock_channel(ADC_CHANNEL_6, budget)` 取得 ADC 互斥锁并选择
  CH6，之后才拉低 PC8 并开始 280 µs 计时；互斥锁争用（最多 50 ms）期间 PC8 保持高电平，
  不会把低脉冲拉长到 50 ms。正常转换完成后保持低 23 µs 再拉高并释放锁；转换超时/失败
  立即恢复 PC8 高电平并释放锁，恢复期 9680 µs 在锁外等待。
- TMR3 由 `sensor_adc_timer_ensure_init()` 配置为内部 1 MHz 自由计数（周期 `0xFFFF`，
  16 位回绕安全窗口 <65 ms）。依据 AT32F403A 技术手册第 4 章时钟树（`debug/at32f403a_manual.txt`
  第 2453–2454 行）：APB 预分频系数为 1 时定时器时钟等于 APB 时钟，否则等于 APB 时钟的
  2 倍。`route_car` 的 `system_clock_config()` 使用 AHB=240 MHz、APB1 分频=2
  （PCLK1=120 MHz），故 TMR3 输入为 **240 MHz**，1 MHz 分频值 `240-1=239`；代码按
  `ahb_freq != apb1_freq` 判断 prescaler>1 并乘 2，兼容 APB1 分频 1（120 MHz→119）。
  280 µs、23 µs、9680 µs 和 ADC 10 ms 等待均由 TMR3 计数值界定，不使用长时间关中断
  或阻塞 `osDelay`。TMR3 实际频率和 PC8 实际脉宽需在实板用示波器复核并记录到
  `evidence/hardware/sampling/`（待用户烧录后完成）。
- 为避免 TMR3 不走时死循环，延迟、校准与转换等待均带按 CPU 时钟推导的保守循环上限
  （`timer_faults` 计数）；超限时 `sensor_adc_delay_us()` 返回 false，校准/转换返回失败，
  ADC 标记不可用或传感器结果置 `TIMEOUT`（字段 -1），并保证 PC8 恢复高电平、互斥锁释放。
- PC8 在 ADC 初始化/校准前即配置为推挽输出高电平（LED 灭）；转换失败、超时、预算不足、
  取消和错误路径均恢复高电平。

## 公共接口（`sampling.h`）

任务层只应通过这些接口使用采样服务，不得自行操作 ADC2：

```c
int sampling_request(const sampling_job_t *job);      /* 非阻塞投递到 sample_job_q */
int sampling_poll_result(sampling_result_t *out);     /* 无阻塞取结果：1=有，0=空 */
void sampling_cancel(uint32_t run_id, uint32_t job_seq);
int sampling_get_diagnostics(sampling_diagnostics_t *out); /* 仅读缓存，不访问 ADC */
void sampling_reset_diagnostics(void);
bool sampling_is_initialized(void);
bool sampling_is_busy(void);
sampling_fault_token_t sampling_fault_from_quality(uint8_t gas_q, uint8_t pm_q);
```

`sampling_service.h` 额外提供 `sampling_service_step(timeout_ms)` 供主机测试和
`route_car_sampling_thread_body()` 使用。`sampling_service.c` 提供强符号
`route_car_sampling_init()` 与 `route_car_sampling_thread_body()`。

任务消息 `sampling_job_t` 固定 48 字节（编译期断言），直接对应 `sample_job_q`（4 × 48 B）：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `run_id` | `uint32_t` | 运行关联；迟到/跨 run 过滤由任务层完成 |
| `job_seq` | `uint32_t` | 采样任务序号；取消与迟到识别 |
| `timestamp_ms` | `uint32_t` | 相对 EXECUTE 倒计时开始 |
| `x_mm`,`y_mm`,`heading_mdeg` | `int32_t` | 采样开始时的估计位姿 |
| `point_index` | `uint8_t` | 0-based 路点索引 |
| `reserved[23]` | `uint8_t` | 生产者清零 |

结果消息 `sampling_result_t` 固定 48 字节，直接对应 `sample_result_q`（4 × 48 B）：

| 字段 | 类型 | 说明 |
| --- | --- | --- |
| `run_id`,`job_seq` | `uint32_t` | 与任务消息匹配 |
| `point_index` | `uint8_t` | 路点索引 |
| `gas_adc`,`gas_permille` | `int16_t` | MQ-2 原始值与课程千分比，失败 -1 |
| `gas_quality` | `uint8_t` | `OK`/`TIMEOUT`/`INVALID` |
| `pm_adc` | `int16_t` | PM2.5 原始值，失败 -1 |
| `pm_course_milli` | `int32_t` | 课程换算，单位 0.001 µg/m³，失败 -1 |
| `pm_quality` | `uint8_t` | `OK`/`TIMEOUT`/`INVALID` |
| `fault_token` | `uint8_t` | `NONE`/`SAMPLE_TIMEOUT`/`SAMPLE_INVALID`/`SAMPLE_CAPACITY` |
| `reserved[26]` | `uint8_t` | 生产者清零 |

`run_id`/`point_index`/`job_seq` 匹配、1000 ms 派发预算与迟到结果丢弃由 04 任务层处理；
采样线程在自身单点 1000 ms 预算内完成两路，预算到期时未完成传感器标记 `TIMEOUT`。
`sampling_get_diagnostics()` 返回的计数器、最近任务/结果字段和 ADC 统计都是缓存快照，
不会触发通道选择或转换。

## 资源与无动态分配

- 使用平台启动阶段创建的 `sample_job_q`、`sample_result_q`（各 4 × 48 B）、`adc_mutex`、
  静态 `sampling` 线程栈（2048 B）；本目录不调用 `osThreadNew`、`osMessageQueueNew`、
  `osMutexNew`、删除接口或任何堆分配/释放。
- `sampling` 线程按顺序执行 MQ-2 后 PM2.5；单点预算 1000 ms，某一路失败保留质量后继续
  另一路，结果队列满时计数丢弃并继续运行。
- 采样期间运动线程与编码器中断保持可运行。主机测试检查临界区最大深度 ≤1，且
  ADC 转换等待和 TMR3 等待期间不处于关中断状态。

## `ROUTE_CAR_TEST_HOOKS` 注入入口与发布构建

测试构建定义 `-DROUTE_CAR_TEST_HOOKS` 时，`sensor_adc.c` 额外导出：

```c
void route_car_test_sampling_set_adc_timeout(bool enable);
void route_car_test_sampling_set_adc_raw(uint8_t channel, uint16_t raw, bool enable);
```

用于实板注入 ADC 超时与指定通道原始值（含 `>4095` 无效值和 `0xFFFF` 哨兵）。记录容量
预填 128 条由 04 `result_store` 的测试构建注入入口负责。发布构建必须关闭该宏；发布
ELF 不应包含 `ROUTE_CAR_TEST_HOOKS` 或 `route_car_test_sampling_*` 符号/字符串。

## 主机测试与桩驱动

```bash
cd project/tests/sampling
bash run_tests.sh
```

脚本使用 `gcc` 编译 `tests/sampling/stubs/` 中的虚拟 ADC2、TMR3、GPIO、CRM、CMSIS 队列/
互斥锁/虚拟时钟桩，依次运行：

- `sampling_reference.py`：MQ-2/PM2.5 课程公式 Python 参考值；
- `test_sensor_adc.c`：ADC2/TMR3/PA4/PA6/PC8 初始化、APB1 分频 1/2/4 下 TMR3 分频断言
  （119/239/119）、通道切换、互斥锁串行化与超时释放、10 ms 转换超时后下一次读取成功、
  校准初始化/启动 20 ms 超时、TMR3 停走时延迟/校准/转换有界失败且锁释放/PC8 高电平、
  关中断深度与等待期间中断开启检查；
- `test_sensor_mq2.c`：raw 0/1/100/1000/2047/2048/3000/4094/4095 换算、哨兵超时、
  `>4095` INVALID、TMR3 停走时 TIMEOUT 与恢复；
- `test_sensor_pm25.c`：PC8 高电平初始化、280/23/9680 µs 时序事件（虚拟 1 MHz 时钟，
  容差 ±3 µs）、先持 ADC 锁/选 CH6 再拉低 PC8（锁争用期间 PC8 不拉低）、转换超时及时
  恢复高电平、raw 0/100/4095、TMR3 停走时有界 TIMEOUT 与 PC8 高电平、取消/强制高电平；
- `test_sampling_service.c`：仅派发后采样、48 字节结构、结果字段与故障映射、预算到期
  （已完成路保留 + 未完成 TIMEOUT）、取消与迟到结果丢弃、队列满/结果满计数丢弃、
  `job_seq` 关联、强符号 `route_car_sampling_thread_body`、诊断缓存不触发传感器/ADC、
  启动后无内核对象分配。

## 实板待测项（用户烧录后记录）

1. 测量 MQ-2 AOUT 与 PM2.5 VO 输入不超过 3.3 V，确认 PA4/PA6/PC8 底板走线与 ADC2 通道。
2. 示波器量测 PC8 低脉宽、恢复点、恢复期和周期，核对 TMR3 240 MHz/239 分频假设
   （APB1 分频=2 时按手册定时器时钟=2×PCLK1）；若时钟树变化，更新 `sensor_adc.c`
   分频计算并在 `README.md`/资源表记录。
3. 用 `ROUTE_CAR_TEST_HOOKS` 测试镜像注入 ADC 超时、记录满（128）与连续采样点，验证
   `CONTINUE`/`STOP`、`SAMPLE_TIMEOUT`/`SAMPLE_INVALID`/`SAMPLE_CAPACITY` 与 PC8 高电平。
4. 记录实板电压、公式标定状态（当前为课程公式未现场标定）、时序量测和固件 SHA-256 到
   `evidence/hardware/sampling/`；主机测试命令/退出码与日志保存到 `evidence/host/sampling/`。
