# platform/ - 板级初始化与固定生命周期资源（01）

## 启动顺序

`app/route_car_main.c` 的 `RouteCarEntry`（唯一 `APP_FEATURE_INIT`）在调度器
启动前执行：

```
route_car_board_init()
  1. GPIO 安全态：GPIOA..E 时钟使能；四轮电机脚（PA0/PA1、PB10/PB11、
     PD14/PD15、PE5/PE6）配置输出并置低（首次动作 = 四轮停车）；
     PC1 状态 LED 置高（灭）；PC8（PM2.5 LED 驱动）置高
  2. 模块初始化顺序表（board_init.c 的 ROUTE_CAR_MODULE_INIT_TABLE）：
     uart1_port -> resources；任一步非零返回即置失败位
  3. 打印启动标识与资源摘要（堆快照、对象创建结果）
  4. 失败：再次四轮停车 + LED 置 RC_LED_FAULT；成功：由入口置 RC_LED_STANDBY
```

`route_car_motor_safe_stop()` 是“任何时刻电机驱动脚低电平”的最终兜底；
02 合入 PWM 驱动后仍是故障路径的停车手段。

## 线程 / 队列 / 互斥锁表（初值，与 evidence/build/resource_table.json 一致）

| 资源 | 归属 | 初值 | 01 骨架职责 |
| --- | --- | --- | --- |
| `motion` 线程 | 02/04 | 2048 B 静态栈，above_normal，10 ms | PC1 LED 节奏（standby 1 Hz / run 常亮 / fault 5 Hz） |
| `serial_rx_cmd` 线程 | 03 | 2048 B，normal | 等待 serial_cmd_q（03 接入行帧解析） |
| `serial_tx` 线程 | 03 | 2048 B，normal，1 ms | `uart1_tx_service()` 推进 TX 单槽 |
| `sampling` 线程 | 05 | 2048 B，normal | 等待 sample_job_q（05 接入 ADC2） |
| `rx_ring` | 01/03 | 1024 B 静态（uart1_port 内） | USART1 接收中断写环 |
| `tx_control_q` | 03 | 8 × 256 B 静态 | — |
| `tx_telemetry_q` | 03 | 1 × 256 B 静态 | — |
| `serial_cmd_q` | 03/04 | 16 × 32 B 静态 | — |
| `sample_job_q` / `sample_result_q` | 04/05 | 各 4 × 48 B 静态 | — |
| `state` / `result` / `calibration` / `adc` 互斥锁 | 02/04/05 | 4 个，优先级继承 | — |

## 静态内存预算（96 KiB RAM）

- 线程栈 4 × 2048 = 8192 B；队列消息存储 3200 B；RX 环 1024 B；合计约 12.4 KiB，
  均为编译期静态数组。
- 内核对象控制块在启动线程内一次性从堆分配；启动完成后运行路径
  **不创建、不删除对象、不 malloc**（`verify_foundation.py` C11 源码级核对 +
  `foundation_check.json`）。
- 堆大小 = `__heap_end - __heap_start`（链接符号差，补丁 0001）；启动完成记录
  堆快照（total/used/free），连续任务运行中应保持稳定。
- 新增条目超出上限时的阻断：`tests/foundation/test_board_init.c` 验证失败注入；
  链接级阻断由真实链接脚本 + 超大静态数组用例验证（tasks 4.2），发布构建不含
  `ROUTE_CAR_TEST_HOOKS` 符号（C12 检查）。

## 复位与失败处理

- 复位/重新上电：内核 `main` 重跑板级初始化，四轮停车，RAM 中路线/结果/会话/
  标定全部为空（03 起由 session token 区分同次上电与复位）。
- 任一线程/队列/锁创建失败：`route_car_resources_ok()==0`，任务接口不可执行；
  LED 快闪（5 Hz），启动日志打印失败位与失败模块。
- 运行期不做自动重启；`COMPLETE`/`MAINT` 语义由 04 状态机引入。

## 扩展资源流程（02–05）

1. 需要新线程/队列/锁：先在 `route_car_resources.h` 登记条目与初值容量，
   并在 `route_car_resources_init()` 的创建顺序中追加（保持 mutex -> queue ->
   thread 分组）。
2. 同步更新 `tests/foundation/test_resources.c` 的顺序/容量断言与
   `tests/build/test_product_sources.py`。
3. 重新构建后核对 `evidence/build/resource_table.json` 与 `foundation_check.json`
   的 C10（资源表一致性）仍通过；禁止在运行路径创建对象。
