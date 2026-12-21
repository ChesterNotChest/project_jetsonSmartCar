# Tasks

## 1. 采样软件与共享 ADC

- [x] 1.1 在 `firmware/src/sampling/sensor_adc.{c,h}` 实现 ADC2 启动配置与一次性校准、共享互斥锁、通道选择（CH4/CH6）、互斥锁内转换等待（10 ms）与取锁超时（50 ms 或剩余预算）、校准初始化/启动 20 ms 超时、全部路径释放互斥锁；用 `tests/sampling/test_sensor_adc.c` 虚拟寄存器与虚拟时钟测试通道切换、锁竞争串行化、互斥锁内等待转换正常进行、超时/校准超时后下一次读取成功，并检查等待期间中断保持开启且无长中断锁。
- [x] 1.2 在 `firmware/src/sampling/sensor_mq2.{c,h}` 实现 PA4/ADC2_IN4 单次采样与字段输出；用 `tests/sampling/test_sensor_mq2.c` 覆盖 raw 0、2047、2048、4095、`0xFFFF` 超时与 >4095 越界，验证 `gas_permille=(raw×1000+2047)/4095`（2048→500 即 50.0%，4095→1000）、超时 `gas_adc=-1/gas_permille=-1/TIMEOUT`、越界 `gas_adc=-1/gas_permille=-1/INVALID`，并与 Python 参考值逐项一致。
- [x] 1.3 在 `firmware/src/sampling/sensor_pm25.{c,h}` 使用 01 资源表分配的 TMR3 实现 PC8 低脉冲 280 µs、ADC 转换、23 µs 恢复、拉高 PC8 与 9680 µs 恢复期，以及 `pm_course_milli=170×raw−100`；用 `tests/sampling/test_sensor_pm25.c` 断言 280 µs/23 µs/9680 µs 时序事件、raw 0 → `pm_course_milli=-100` 且 `INVALID`、raw 100 → 16900 且 `OK`、raw 4095 → 696050、超时/ADC 初始化失败 → `pm_adc=-1/pm_course_milli=-1/TIMEOUT`、取消与异常退出后 PC8 均为高电平。
- [x] 1.4 在 `firmware/src/sampling/sampling_service.{c,h}` 实现启动创建的采样线程、4 × 48 字节 `sample_job_q`/`sample_result_q` 队列、1000 ms 单点预算、`job_seq` 过滤与取消处理；用 `tests/sampling/test_sampling_service.c` 的虚拟时钟、虚拟 ADC 与模拟 04 触发测试验证仅在停稳+dwell 后派发、预算到期返回已完成字段并将未完成传感器置 `TIMEOUT`、迟到结果被丢弃、取消恢复 PC8 高电平、启动后堆计数保持基线。
- [x] 1.5 在 `firmware/src/mission/result_store.{c,h}` 定义 `sample_record_t` 并实现采样追加、`records_truncated`、版本递增与分页；用 `tests/sampling/test_result_samples.c` 验证结构 36 字节、字段与 flags 编码、写入第 129 条不改变已有 128 条且 `records_truncated=true`、`SAMPLE_TIMEOUT/SAMPLE_INVALID/SAMPLE_CAPACITY` 映射、大写 `kind=SAMPLES`、limit 1–8 分页、运行中 `BUSY` 与终态替换返回 `RESULT_CHANGED`。
- [x] 1.6 向 `tests/protocol/fixtures/` 提供 samples 固定测试向量，覆盖正常/双路质量/超时/无效/截断/-1 无效值/36 字节布局与合同字段顺序；用 C 编码与 Python 解析测试验证字段顺序、符号、单位和质量枚举一致，结果保存到 `evidence/host/sampling/`。
- [x] 1.7 在采样结果集成中接入 02 启动自动加载标定与当前 `CHECK` 状态：验证默认 USB 连接完成标定 `SAVE`、保存路线、执行采样并回读摘要与 `calibration_version`，以及复位后自动加载标定、路线清空重传、同一 run_id 采样记录关联；用主机模拟串口/虚拟时钟覆盖默认连接与可选脱线重连分支，保存到 `evidence/host/sampling/`。

## 2. 集成与构建软件

- [x] 2.1 将采样线程、4 × 48 字节 `sample_job_q`/`sample_result_q`、互斥锁、ADC2 与 TMR3 脉冲定时资源登记到 `firmware/src/platform/route_car_resources.h` 并接入 `route_car` 启动与构建入口；交叉编译验证退出码 0、ELF 含采样入口与 ADC/TMR3/PM2.5 符号、MAP 记录 04+05 静态占用以资源表和 ELF/MAP 核对的静态预算 且无运行期动态分配调用。
- [x] 2.2 接通 04 的采样派发/结果消息与 03 的 `kind=SAMPLES` 分页，完成主机模拟集成测试：模拟串口与虚拟时钟驱动多采样路点流程，验证记录关联 run_id/point_index/timestamp/位姿、CONTINUE/STOP 仅作用于采样故障、容量截断、运行中 BUSY、终态稳定分页与重连同 run_id 回读；报告保存到 `evidence/host/sampling/`。
- [x] 2.3 编写 `firmware/src/sampling/README.md`，记录 PA4/ADC2_IN4、PA6/ADC2_IN6、PC8、公式/单位/质量枚举/哨兵、共享 ADC 锁与预算、`ROUTE_CAR_TEST_HOOKS` 注入入口与发布构建关闭方式；按文档命令运行测试并核对字段表与 `tests/protocol/fixtures/` 一致。

## 3. 主机与交叉编译验证

- [x] 3.1 运行完整主机测试套件并将命令、退出码、用例计数与日志保存到 `evidence/host/sampling/`；验证 ADC 争用/超时释放、停稳后采样、两路换算与质量、预算到期、CONTINUE/STOP、容量截断、分页版本与静态资源测试全部通过且可重复。
- [x] 3.2 构建发布版与 `ROUTE_CAR_TEST_HOOKS` 测试版两个 `route_car` 镜像，检查堆边界 `__heap_start..__heap_end`、USART1 RX、编码器 EXINT 强向量、ADC2/TMR3 初始化与静态 RAM 余量；验证发布版仅含发布符号，检查结果与 MAP/资源表保存到 `evidence/build/`。

## 4. 实板任务

- [ ] 4.1 在集中烧录最终综合镜像、完成供电与 3.3 V ADC 输入及 PA4–PA6 走线核对、并验证 02 标定 `SAVE` 与复位自动加载的实板上，默认保持 USB 连接验证 MQ-2 与 PM2.5 路点采样：核对到点停车、200 ms 停稳、`dwell_ms` 后启动、两路 gas_adc/gas_permille/gas_quality 与 pm_adc/pm_course_milli/pm_quality 及串口回读一致，并用示波器量测 TMR3/PC8 低脉宽 280 µs、恢复点 23 µs、9680 µs 恢复期与周期约 10 ms；记录保存到 `evidence/hardware/sampling/`。
- [ ] 4.2 用 `ROUTE_CAR_TEST_HOOKS` 测试构建在实板注入 ADC 超时、采样记录满（预填 128 条）与连续采样点，分别以 CONTINUE 和 STOP 策略运行，验证质量标记、`SAMPLE_TIMEOUT`/`SAMPLE_INVALID`/`SAMPLE_CAPACITY`、`records_truncated`、停车/继续与 fault 摘要；记录测试构建标识、注入参数、日志与结果到 `evidence/hardware/sampling/`。
- [ ] 4.3 实板在起点与多个路点完成正常采样并连续执行 10 次任务，验证记录按 point_index 与 timestamp_ms 递增、位姿与编码器估计一致、PC8 在任务与复位后保持高电平、线程/队列/堆无错误且复位清空采样；用 Agent Log CLI 检索异常并保存 session/关键行索引与余量数据到 `evidence/hardware/sampling/`。
- [ ] 4.4 在实板串口与窗口回读中核对 `kind=SAMPLES` 大写分页（limit 1–8）、末帧 END/next_offset/total、运行中 BUSY、重连同 run_id 回读与终态分页期间新任务替换返回 `RESULT_CHANGED` 行为；保存请求响应日志、窗口截图引用与 session 索引到 `evidence/hardware/sampling/`。
