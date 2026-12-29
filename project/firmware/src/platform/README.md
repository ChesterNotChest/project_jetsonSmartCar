# route_car 平台层

阶段 01 基础设施贡献：**yggdts**；当前综合接口整合：**chester**。详见 [贡献记录](../../../docs/contributions.md)。

平台层提供统一启动骨架、固定生命周期资源、板级停车与状态灯、链接堆范围校验和后续模块接入钩子。源文件位于 `firmware/src/platform/`，安装后对应 `vendor/hihope/route_car/demo/route_car/platform/`。

## 启动顺序

`app/route_car_main.c` 中唯一的 `RouteCarEntry`（`APP_FEATURE_INIT`）按以下顺序执行：

1. `board_init()`：使能 IOMUX 与 GPIOA/B/C/D/E 时钟，按 iCar id 顺序将八个电机输入 PD14/PD15（M1/id0）、PE5/PE6（M2/id1）、PA0/PA1（M3/id2）、PE9/PE10（M4/id3，TMR1 CH2C）先写低电平再配置为推挽输出，不再占用 PB10/PB11；配置 PC1 为推挽输出并点亮待机状态，记录 CRM 复位标识。
2. `board_check_linker_heap()` 与 `route_car_budget_check(0)`：校验 `__heap_start < __heap_end <= __stack_limit < __stack_end <= 0x20018000`，并核对固定静态缓冲预算。
3. `route_car_resources_init()`：按资源表顺序一次性创建四个线程、五个队列和四个互斥锁，记录失败位和堆快照。
4. `route_car_modules_init()`：确保 USART1 已初始化，依次调用 `route_car_motion_init()`、`route_car_calibration_restore()`、`route_car_serial_init()`、`route_car_sampling_init()`；Flash 后端初始化和标定恢复在启动门打开前完成。
5. 打印启动标识与资源摘要，设置 `s_startup_ok = true`，最后调用 `route_car_resources_start()` 打开线程启动闸门。

线程启动闸门在模块初始化完成后打开，线程入口先等待闸门，再进入模块主体。启动失败时，`RouteCarEntry` 调用停车与故障灯流程：八个电机输入保持低电平，PC1 进入 5 Hz 故障闪烁，资源启动闸门保持关闭，任务接口保持不可执行状态。重复调用 `RouteCarEntry` 执行幂等检查，成功路径继续复用已有句柄和堆快照，失败路径保持停车与故障灯状态。

## 板级状态灯与复位标识

PC1 为高电平点亮。状态由 `board_led_set_mode()` 设置，运动线程每 10 ms 调用一次 `board_led_tick()` 推进节拍：

| 模式 | 指示 |
| --- | --- |
| `BOARD_LED_MODE_STANDBY` | 1 Hz 慢闪（50 个 10 ms 周期翻转一次） |
| `BOARD_LED_MODE_RUNNING` | 常亮 |
| `BOARD_LED_MODE_FAULT` | 5 Hz 快闪（10 个 10 ms 周期翻转一次） |

`board_init()` 读取 `CRM_POR_RESET_FLAG`、`CRM_NRST_RESET_FLAG`、`CRM_SW_RESET_FLAG`、`CRM_WDT_RESET_FLAG`、`CRM_WWDT_RESET_FLAG` 与 `CRM_LOWPOWER_RESET_FLAG`，通过 `board_reset_flags()` 返回位掩码，通过 `board_reset_reason()` 返回复位原因枚举。

## 固定生命周期资源

资源表头文件为 `platform/route_car_resources.h`，完整导出同时保存在 `platform/route_car_resources.json`，供构建脚本与 `verify_foundation.py` 读取。

| 创建顺序 | 资源 | 所有权 | 容量 / 参数 | 存储 |
| ---: | --- | --- | --- | --- |
| 1 | `motion` 线程 | 02/04 | 4096 B 栈，`osPriorityAboveNormal`，10 ms 周期 | 静态 `stack_mem` |
| 2 | `serial_rx_cmd` 线程 | 03 | 4096 B 栈，`osPriorityNormal` | 静态 `stack_mem` |
| 3 | `serial_tx` 线程 | 03 | 4096 B 栈，`osPriorityNormal` | 静态 `stack_mem` |
| 4 | `sampling` 线程 | 05 | 4096 B 栈，`osPriorityNormal` | 静态 `stack_mem` |
| 5 | `tx_control_q` | 03 | 8 × 256 B | 启动分配队列数据 |
| 6 | `tx_telemetry_slot` | 03 | 1 × 256 B | 启动分配队列数据 |
| 7 | `serial_cmd_q` | 03/04 | 16 × 32 B | 启动分配队列数据 |
| 8 | `sample_job_q` | 04/05 | 4 × 48 B | 启动分配队列数据 |
| 9 | `sample_result_q` | 04/05 | 4 × 48 B | 启动分配队列数据 |
| 10 | `state_mutex` | 02/04 | 互斥锁 | 内核互斥控制块数组 |
| 11 | `result_mutex` | 04/05 | 互斥锁 | 内核互斥控制块数组 |
| 12 | `calibration_mutex` | 02 | 互斥锁 | 内核互斥控制块数组 |
| 13 | `adc_mutex` | 05 | 互斥锁 | 内核互斥控制块数组 |
| 14 | `rx_ring` | 01/03 | 1024 B 静态字节环 | `serial/uart1_port.c` |

句柄通过 `route_car_resource_handle()` 或各专用 getter（`route_car_motion_thread()`、`route_car_tx_control_queue()`、`route_car_adc_mutex()` 等）访问。`route_car_resources_init()` 第一次执行时创建对象并保存句柄，后续调用复用已有状态；失败位置记录在 `route_car_resources_failed_mask()`，重复调用保持同一失败位。

### LiteOS-M CMSIS 适配核对

核对 WSL `~/ohos/kernel/liteos_m/kal/cmsis/cmsis_liteos2.c` 源码，实际行为如下：

- `osThreadNew()` 在 `attr->stack_mem != NULL` 且 `stack_size != 0` 时使用提供的静态栈内存；任务控制块来自内核启动时分配的 `g_taskCBArray`，适配层忽略 `cb_mem`。本实现为四个线程提供 8 字节对齐的静态栈数组。
- `osMutexNew()` 忽略属性中的 `cb_mem`，互斥锁控制块来自内核初始化时分配的 `g_allMux` 数组。
- `osMessageQueueNew()` 使用 `attr->name`，队列数据由 `LOS_QueueCreate()` 在创建时从系统堆分配，消息存储大小为 `count × (msg_size + 4)`；当前课程配置未启用静态队列选项。5 个队列在启动阶段一次分配，共 3332 B。

这些对象在启动阶段一次创建并保持到复位。运行路径不调用 `osThreadNew`、`osMessageQueueNew`、`osMutexNew`、删除接口或动态内存分配。

### 堆快照与静态预算

`route_car_resources_init()` 使用 `LOS_MemInfoGet()` 与 `LOS_MemPoolSizeGet()` 记录创建前后的堆使用量、总大小和最大空闲节点，快照通过 `route_car_resources_heap_snapshot()` 读取。资源预算按线程静态栈、启动时固定队列载荷与模块静态数据分别登记，覆盖 RX/TX 环、请求缓存、STOP 优先应答槽、路线双缓冲、256 点轨迹与 128 条采样。嵌套数组归入顶层对象统计；队列数据由启动堆一次分配。具体字节数和符号表见 `route_car_resources.json` 与最终 `evidence/build/resource_table.json`，`route_car_budget_check(extra_bytes)` 校验预算加新增字节不超过 96 KiB RAM（98304 B），ELF/MAP 再校验实际占用和链接堆边界。

## 后续模块钩子

`platform/route_car_hooks.h` 定义后续 change 的接入点，弱默认实现位于 `route_car_hooks.c`：

- `route_car_motion_init()` / `route_car_serial_init()` / `route_car_sampling_init()`：模块初始化钩子，返回非零时启动失败并进入安全停车。
- `route_car_motion_step()`：由平台运动线程每 10 ms 周期调用，02 提供强符号实现闭环周期。
- `route_car_serial_rx_thread_body()`、`route_car_serial_tx_thread_body()`、`route_car_sampling_thread_body()`：由对应线程在启动闸门打开后调用，03/05 提供强符号实现。

新增固定资源时，同步更新 `route_car_resources.h` 枚举与描述表、`route_car_resources.json`、`ROUTE_CAR_FIXED_*` 预算常量、主机测试预算用例和构建验证脚本；在启动创建流程中登记唯一所有权。

## 硬件资源冲突表

`route_car_resources.c` 中的硬件归属表通过 `route_car_hw_owner_table()` 导出，覆盖 TMR4 CH3/CH4（PD14/PD15，M1/id0）、TMR9 CH1/CH2（PE5/PE6，M2/id1）、TMR2 CH1/CH2（PA0/PA1，M3/id2，默认映射且不使用 `TMR2_MUX_10`）、TMR1 CH1/CH2C（PE9/PE10，M4/id3，`TMR1_MUX_11`、主输出 OEN 与 CCTRL 0x00C3）、四路 EXINT 编码器引脚与向量（M1/id0=PB14/PB15 line14 `EXINT15_10_IRQHandler`、M2/id1=PB8/PB9 line8 `EXINT9_5_IRQHandler`、M3/id2=PA2/PA3 line2 `EXINT2_IRQHandler`、M4/id3=PB0/PB1 line0 `EXINT0_IRQHandler`，按已知 iCar.bin id0..id3 通道对修正）、USART1 PA9/PA10 与 `USART1_IRQHandler`、ADC2 CH4 PA4、ADC2 CH6 PA6、PC8、PC1、TMR3 与 SysTick/1000 Hz tick；PB10/PB11 及旧编码器 PB13/PB12 不再登记为当前占用。EXINT 强向量由 02 编码器驱动提供，01 保留内核弱默认向量。

## 主机验证

```bash
cd project/tests/foundation
bash run_tests.sh
```

平台相关用例位于 `test_resources.c` 与 `test_startup.c`，覆盖资源表容量与所有权、13 个创建位置逐一失败、重复初始化、启动顺序、停车与故障灯、堆快照、预算边界、10 ms 连续周期和 LED 心跳。失败注入通过主机 CMSIS/BSP 桩完成，发布源码不包含测试钩子符号。
