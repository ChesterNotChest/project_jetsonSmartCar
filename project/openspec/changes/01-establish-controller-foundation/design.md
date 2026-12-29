# Design

## Context

本设计以 `docs/contracts.md`、`docs/source-map.md`、`docs/acceptance.md` 与 `ROADMAP.md` 为输入，是 02–07 的共同起点。项目路径相对 `project/`，课程来源路径相对仓库根。

- 课程基础：`exp_2/task2/附件` 提供 AT32F403A 的 `vendor/device` 适配，`exp_3/task8/course_build/scripts/01_prepare_tree.sh` 与 `exp_3/task6/scripts/01_prepare_workspace.sh` 提供隔离树复制、课程包安装和补丁应用模式，`exp_2/task4/heapfix/target_config_heapfix.patch` 与 `exp_3/task6/scripts/02_apply_platform_fixes.py` 提供链接堆边界修复。
- 现有问题：固定 `200*1024` 堆从约 `0x200018f0` 起算会越过 `__heap_end=0x20016000` 和 `0x20018000` RAM 顶端；`exp_2/task4/serialfix/usart1_log_path.patch` 只开启 USART1 PA9 轮询 TX，PA10 接收关闭且阻塞发送；各课程 demo 使用独立 `APP_FEATURE_INIT`、独立串口初始化和独立线程；`exp_3/task8` 的 `task8_msgq` 在删除队列后出现 `OsMemFree check error`，综合产品采用启动创建并持续存活的对象生命周期。
- 控制器平台：AT32F403A、OpenHarmony 4.1 / LiteOS-M、ARM GCC 10.3-2021.10、1000 Hz 内核 tick、链接 RAM 96 KiB（`AT32F403AxC_FLASH.ld`）、链接堆终点 `__heap_end=0x20016000`。

## Goals / Non-Goals

**Goals:**

- 交付单一 `route_car` 产品和可复现隔离构建入口，统一启动、复位停车、状态 LED 与板级初始化。
- 以链接符号确定 LiteOS-M 堆大小，核对 MAP、线程栈、队列、堆和 96 KiB RAM 余量。
- 建立启动创建、持续复用的线程/队列/锁资源表和静态内存预算，运行期无动态分配与内核对象回收路径。
- 交付 USART1 PA9/PA10 双向底层驱动：1024 字节 RX 环形缓冲、溢出统计、有界 TX 与完成计数、短临界区，为 03 协议层提供稳定字节通道。
- 固定电机、编码器、串口、ADC、LED、脉冲定时器与 RTOS 对象的资源归属，核对引脚、定时器、中断向量和初始化入口无冲突。
- 用实板测量确定 GND/VDD 档位、电池独立供电、USB 插拔与 DTR/RTS 对复位和供电的影响，把结论交给窗口与验收记录。

**Non-Goals:**

- 范围归属：电机 TMR 通道映射、OEN 修复、速度闭环、编码器里程计与标定协议由 02 负责；行帧、CRC、会话、路线事务与结果分页由 03 负责；折线任务状态机由 04 负责；采样与共享 ADC 服务由 05 负责；Windows 窗口由 06 负责；最终综合验收包由 07 负责。
- 首版资源聚焦电机、编码器、USART1、MQ-2、PM2.5 和 PC1；任务、路线与结果驻 RAM，标定快照持久化到末两页 Flash 并由 02 负责记录内容与动作，课程源码和历史固件保持原样。
- 串口日志通过有界发送路径输出，分析使用 Agent Log CLI。

## Decisions

### 1. 单一 route_car 产品与启动顺序

- 仓库新增完整产品目录 `firmware/product/route_car/` 与 `firmware/src/`。按课程附件 `exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104/` 的真实产品布局发现并镜像 `BUILD.gn`、`config.json`、`kernel_configs/`（课程含 `debug.config`）、`ohos.build` 与 `hals/` 适配目录；`config.json` 设置 `product_name=route_car`、board `slhsp104`、kernel_type `liteos_m`、`product_adapter_dir=//vendor/hihope/route_car/hals` 并保留课程子系统清单，`ohos.build` 指向 `//vendor/hihope/route_car:route_car`，`kernel_configs/` 复制课程配置，`hals/` 保留产品适配文件。`firmware/src/BUILD.gn` 编译静态库 `route_car_app`，由产品 `BUILD.gn` 以 whole-archive 方式链接；产品名 `route_car`，board `hihope/slhsp104`，SoC `artery/at32f4xx`，内核 LiteOS-M。
- 准备脚本把 `firmware/product/route_car/` 安装为隔离树的 `vendor/hihope/route_car/`（保留课程 `vendor/hihope/HIHOPE-HH-SLHSP104/` 原样），把 `firmware/src/` 叠加到 `vendor/hihope/route_car/demo/route_car/`，把 `firmware/patches/` 中的补丁应用到 `device/` 与 `vendor/`；构建调用 `build.py --product-name route_car` 并从 `out/slhsp104/route_car/` 收集产物；仓库内路径仍以 `firmware/product/route_car/` 与 `firmware/src/` 为准。
- `firmware/src/app/route_car_main.c` 定义一个 `RouteCarEntry`（`APP_FEATURE_INIT`）。启动顺序固定为：板级时钟与电机 GPIO 低电平停车 → 平台与资源初始化（含 Flash 存储后端与保留页指针校验）→ 标定从 Flash 最新有效页自动加载 → 创建固定线程/队列/锁 → 启动模块 → 打印启动标识与资源摘要。启动失败时四轮保持停车，状态 LED 显示故障码。
- `firmware/src/platform/board_init.c` 统一管理时钟、PC1 状态 LED、复位标识与模块初始化表；各模块导出 `route_car_xxx_init()`，由平台按依赖顺序调用，不再各自声明 `APP_FEATURE_INIT`。`firmware/src/platform/flash_store.{c,h}` 提供双页记录读写（头部 magic/schema/length/generation/CRC/commit，最后写 commit），`flash_store_at32.c` 提供 AT32 Flash 擦写/校验后端并核对链接符号 `__calibration_start=0x0803F000`、`__calibration_end=0x08040000`。
- 状态 LED PC1 由运动线程每 10 ms 周期计数翻转：待机 1 Hz 慢闪，正常运行常亮，fault 或启动失败 5 Hz 快闪。LED 状态由平台接口设置，不占用额外定时器。

### 2. 链接堆边界、栈与 MAP 审计

- `firmware/patches/0001-heap-from-linker.patch` 把 `device/soc/artery/at32f4xx/liteos_m/include/target_config.h` 中 `LOSCFG_SYS_HEAP_SIZE` 改为 `((uint32_t)((uintptr_t)&__heap_end - (uintptr_t)&__heap_start))`，与既有 heapfix 一致；链接脚本保持课程 `AT32F403AxC_FLASH.ld`，不调整 `__stack_limit` 计算。
- 固定资源采用编译期数组与启动期创建：线程栈与队列容量登记在 `firmware/src/platform/route_car_resources.h`，可静态分配的控制块与栈优先使用 `osThreadAttr_t.stack_mem`/`cb_mem` 静态存储，CMSIS 对象由启动代码一次创建；不调用 `osThreadTerminate`、`osMessageQueueDelete`、`osMutexDelete`，复位通过重新上电完成。启动完成后记录各对象创建结果与堆空闲量。
- 链接后检查 `__heap_start`、`__heap_end`、`__stack_limit`、`__stack_end`、`_estack` 与各 RAM 段大小，断言 `__heap_start < __heap_end <= __stack_limit < __stack_end`；静态 RAM、线程栈、队列、堆和启动保留字节合计控制在 96 KiB 内并留出运行余量。`verify_foundation.py` 解析 MAP 与反汇编，确认 `LOSCFG_SYS_HEAP_SIZE` 由符号相减生成且不存在固定 `0x32000`。

### 3. 固定生命周期资源表

资源表头文件 `firmware/src/platform/route_car_resources.h` 是各 change 的共享输入，字段为名称、归属、类型、栈/容量、优先级或消息大小、静态存储位置与启动创建顺序；`route_car_resources.c` 在启动阶段一次创建并保存句柄。初值如下，接入阶段按实测调整后将最终值写入 `evidence/build/resource_table.json`。

| 资源 | 归属 | 初值 | 说明 |
| --- | --- | --- | --- |
| `motion` 线程 | 02/04 | 4096 B 栈，高于 normal 优先级，10 ms 周期 | 唯一持有电机输出、编码器读清、姿态与任务周期 |
| `serial_rx_cmd` 线程 | 03 | 4096 B 栈，normal 优先级 | 解析 RX 行帧、处理命令、提交消息 |
| `serial_tx` 线程 | 03 | 4096 B 栈，normal 优先级 | 发送控制响应与限频遥测，完成 ACK 发送通知 |
| `sampling` 线程 | 05 | 4096 B 栈，normal 优先级 | 执行 ADC2 采样与结果回传 |
| `rx_ring` | 01/03 | 1024 B 静态字节环 | USART1 接收中断写入，溢出计数 |
| `tx_control_q` | 03 | 8 × 256 B | 控制响应与命令 ACK 有界队列 |
| `tx_telemetry_slot` | 03 | 1 × 256 B | 运行遥测单槽，拥塞时丢弃并计数 |
| `serial_cmd_q` | 03/04 | 16 × 32 B | 串口到运动线程的事件/命令消息 |
| `sample_job_q`、`sample_result_q` | 04/05 | 各 4 × 48 B | 运动线程与采样线程的消息交接 |
| 状态/结果/标定/ADC 互斥锁 | 02/04/05 | 4 个静态互斥锁 | 状态与结果采用短临界区，ADC2 持锁覆盖通道选择到读取 |
| `platform_resources` | 01 | 启动创建一次 | 保存线程/队列/锁句柄、创建失败位与堆快照 |

- 队列和锁创建失败时置资源失败位并停止启动；运行期生产者使用非阻塞发送或有限超时，队列满时计数丢弃，控制响应与 STOP 通道保留优先位。
- 资源表由 01 建立骨架，02/03/04/05 在各自 change 中更新所属条目；每次构建核对静态 RAM 总量与启动后堆空闲量，新增对象不得在运行路径创建。

### 3A. Flash 保留页与程序 252 KiB 上限

- 目标芯片 256 KiB Flash 地址范围 `0x08000000..0x08040000`；末两个 2 KiB 页 `0x0803F000`（页 0，slot 0）与 `0x0803F800`（页 1，slot 1）保留给标定双页持久化。程序镜像链接/装载区限制为 `0x08000000..0x0803F000`（252 KiB = 258048 字节），链接脚本增加 `__calibration_start`/`__calibration_end` 符号并断言无 .text/.data/.rodata 等装载段或 BSS 占用保留地址；镜像超出 252 KiB 或 `_flash_end > 0x0803F000` 时链接报错返回非零，构建不产出可烧录镜像。
- `verify_foundation.py` 增加检查：`_flash_end <= 0x0803F000`、镜像与保留页无重叠、`__calibration_start/__calibration_end` 等于 `0x0803F000/0x08040000`、链接脚本存在保留区与上限约束；manifest 记录 `flash_limit_bytes=258048`、`calibration_region={start:0x0803F000,end:0x08040000,page_bytes:2048,slots:2}` 与检查结果。启动时调用 `flash_store_at32_init()` 后由标定模块执行自动加载，只有显式 `CALIBRATE SAVE` 擦写保留页。

### 4. USART1 双向底层通道与协议层边界

- 板级补丁 `firmware/patches/0002-usart1-bidirectional.patch` 修改 `at32f403a_407_board.h` 与 `at32f403a_407_board.c`：USART1 时钟、PA9 复用推挽 TX、PA10 输入上拉 RX、`USART1_MUX` 保持关闭、115200 8N1、无流控、发送与接收使能。接收方由 `firmware/src/serial/uart1_port.c/.h` 统一初始化 USART1_IRQn（优先级低于编码器 EXINT）并开启 RDBF/ORE 中断。
- `uart1_port` 职责：RX 中断读 `USART1->dt` 写入 1024 字节静态环形缓冲，满时丢弃新字节并累加 `rx_overflow`，溢出/噪声/帧错误计数并在读取数据寄存器后清除；提供 `uart1_read(byte)`、`uart1_rx_available()`、`uart1_rx_stats()`。TX 提供有界字节写入接口与发送完成计数，发送线程按控制队列逐帧写入；发送寄存器空/完成由发送中断或发送线程查询标志推进，错误与丢弃计数可查询。临界区仅包含寄存器访问与环形游标更新，格式化在调用线程执行。
- 启动日志在调度器启动前使用短时轮询发送；调度器启动后日志写入控制发送路径或独立日志槽，控制线程与运动线程不调用轮询 `printf`。03 在 `firmware/src/serial/` 中基于 `uart1_port` 实现行帧、CRC、会话、请求去重、路线事务、8 × 256 B TX 控制队列与遥测槽；`uart1_port` 提供字节级完成计数，03 使用该计数计算 ACK 发送完成时刻与 500 ms 超时。
- 溢出行为：RX 环形缓冲满时保留已有字节并累加计数，03 解析层在下一换行重新同步；TX 队列满时保留控制响应，遥测槽覆盖最新或丢弃并计数。DMA 首版不启用，减少通道与中断竞争。

### 5. 资源冲突表与引脚/定时器分配

| 资源 | 引脚 / 实例 | 归属 | 配置要点 |
| --- | --- | --- | --- |
| M1 PWM | TMR4 CH3/CH4，PD14/PD15 | 02 | iCar id0；TMR4_MUX，PWM mode B、active low，CCTRL 校验 `0x3300`（使能 `0x1100`） |
| M2 PWM | TMR9 CH1/CH2，PE5/PE6 | 02 | iCar id1；TMR9_MUX，CCTRL 校验 `0x0033`（使能 `0x0011`） |
| M3 PWM | TMR2 CH1/CH2，PA0/PA1 | 02 | iCar id2；使用默认 TMR2 映射，不启用 `TMR2_MUX_10`、不占用 PB10/PB11，CCTRL 校验 `0x0033`（使能 `0x0011`） |
| M4 PWM | TMR1 CH1/CH2C，PE9/PE10 | 02 | iCar id3；TMR1_MUX_11，CH1 主输出 + CH2C 互补 PE10，高级定时器主输出 OEN=1，CCTRL 校验 `0x00C3`（使能 CH1 `0x0001` + CH2C `0x0040`） |
| 编码器 M1–M4 | M1/id0 PB14/PB15 EXINT15_10(line14)，M2/id1 PB8/PB9 EXINT9_5(line8)，M3/id2 PA2/PA3 EXINT2，M4/id3 PB0/PB1 EXINT0 | 02 | 按已知 iCar.bin id0..id3 编码器通道对修正；Flash 向量强符号，不调用 `LOS_HwiCreate`；NVIC 优先级 1 |
| 串口 | USART1 PA9 TX/PA10 RX | 01/03 | 115200 8N1，无流控，RX 中断优先级 2 |
| PM2.5 ADC | PA6/ADC2_IN6，PC8 驱动 LED | 05 | 共享 ADC2 互斥；PC8 上电高电平 |
| MQ-2 ADC | PA4/ADC2_IN4 | 05 | 共享 ADC2 互斥，12 位右对齐 |
| PM2.5 脉冲定时 | TMR3，内部 1 MHz 计数，无引脚复用 | 05 | 可用计数器 16 位，10 ms 周期与 280/23/9680 µs 时序；NVIC 优先级低于编码器 |
| 状态 LED | PC1 | 01 | 推挽输出，待机/运行/故障指示 |
| 系统节拍 | SysTick / LiteOS tick | 内核 | 1000 Hz；单调时间换算与回绕保护由各模块共享 |
| 保留未用 | TMR5/6/7/8/10/11、DMA、USART2、I2C3、SPI2、PC2 蜂鸣器 | — | 不初始化、不分配，扩展时更新资源表；PB10/PB11 不登记为电机占用 |

- 所有资源初始化由平台模块按表顺序调用一次；外设时钟只使能表中模块。`verify_foundation.py` 检查 ELF 中强向量符号唯一、USART1 配置为 PA9/PA10、无 USART2/DMA 初始化、资源表覆盖上述条目、TMR3 保留给 05。
- 电机通道映射以 `iCar.bin` Unicorn MMIO 分析与实车现象为准，按 iCar id0..id3 排序为 TMR4/PD14-15、TMR9/PE5-6、TMR2/PA0-1、TMR1/CH1+CH2C PE9-10；旧映射 PB10/PB11 与 `TMR2_MUX_10` 已移除。M2/M3 编码器 A/B 顺序在 02 标定中逐轮确认，01 负责固定资源归属并写入表。

### 6. 隔离构建与产物

- 脚本目录 `firmware/scripts/`：
  - `prepare_workspace.sh`：`ROOT` 默认 `$HOME/ohos-route-car`，`SRC` 默认 `$HOME/ohos`（作为复制输入），拒绝 `ROOT` 等于或位于 `SRC` 内；首次从 `SRC` 复制并排除 `out/.repo/.git/vendor/device`，之后复用隔离树并重新安装课程包 `exp_2/task2/附件/vendor`、`device`；按真实产品布局安装 `firmware/product/route_car/` 为 `vendor/hihope/route_car/`（含 `config.json`、`kernel_configs/`、`ohos.build`、`hals/`、`BUILD.gn`），叠加 `firmware/src/`，按 `firmware/patches/` 编号顺序执行 `patch --binary --no-backup-if-mismatch` 并校验应用前后文件 SHA-256；记录产品布局文件清单、输入树 hash、补丁顺序、工具版本与日志。
  - `build_route_car.sh`：设置 `CCACHE_DISABLE=1`，调用 `build.py --product-name route_car --ccache --no-prebuilt-sdk`，退出码写入日志；复制 `route_car.{bin,elf,hex,map}` 到 `dist/firmware/`，生成 `dist/firmware/manifest.json`、`dist/firmware/SHA256SUMS` 与 `evidence/build/resource_table.json`。
  - `verify_foundation.py`：静态检查产品布局完整性、入口数量与名称、无课程 demo 入口、堆边界符号差、MAP 栈/堆关系、USART1 配置、EXINT/USART1 强向量、资源表条目、发布构建无 `ROUTE_CAR_TEST_HOOKS` 符号与产物 SHA-256；输出 `evidence/build/foundation_check.json`。
- `manifest.json` 字段与 07 综合交付契约一致：产品名、源码版本与输入树 hash、补丁列表与顺序、ARM GCC 10.3-2021.10 与 OpenHarmony 4.1 工具版本、构建命令与退出码、产物文件名/大小/SHA-256、RAM/Flash 占用、堆范围、线程栈/队列资源表、构建信息与测试/实板记录索引；`evidence/build/resource_table.json` 保存资源表最终值，`foundation_check.json` 保存静态检查结果，三者字段互相引用一致。
- 补丁列表由 01 建立：`0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch`；Flash 持久化增加 `0003-calibration-flash-reservation.patch`，02 在独立电机驱动落实 OEN/CCTRL 修正，后续 change 按编号追加并保持顺序记录，已有课程目录保持原样。

### 7. USB 插拔、供电与 DTR/RTS 实板验证

- 验证清单写入 `evidence/hardware/foundation/power_usb.md`，记录开发板供电档位、电池与 USB 电压、复位线路、CH340 DTR/RTS 连线与测试结果。
- 步骤：软件实现、主机测试与 ARM 构建完成并 DSH 复查后，在集中烧录阶段以 VDD 档烧录最终综合 `route_car` 并记录 SHA-256 → 切回 GND 档复位 → 电池单独供电确认启动与待机停车 → 插入/拔出 USB 记录电压、复位标识、会话变化与停车状态 → 在串口工具与 Python 中分别打开/关闭端口并切换 DTR/RTS 电平 → 记录是否触发复位以及复位后的会话识别与标定自动加载结果。默认 USB 保持连接，脱线仅在可选验收中单独记录。
- 测量结论输出 `evidence/hardware/foundation/dtr_rts_findings.json`（字段：port、baud、dtr_initial、rts_initial、dtr_rts_effect、usb_power_effect、battery_runtime、notes），06 读取该记录在打开端口时设置 `dtr=False`、`rts=False`、`dsrdtr=False`、`rtscts=False` 并验证驱动行为。
- 会话区分由 03 的 token 机制完成：同次上电重连读到相同 session token 与原任务结果；复位后读到空 token，窗口进入重新上传路线流程并查询 `STATUS`/`CALIBRATE DIAG` 确认 Flash 自动加载标定。01 提供启动标识与复位后 RAM 清空行为，会话协议由 03 维护。

## Risks / Trade-offs

- [静态缓冲增加导致堆或 RAM 余量不足] → 资源表集中登记大小，启动后输出 MAP 与堆空闲量，链接脚本与静态检查双重断言；新增需求按表中容量评审并记录实测余量。
- [启动期创建内核对象失败] → 启动顺序把资源创建放在任务启动前，失败时保持四轮停车、LED 快闪并输出失败项；02–05 不创建新的运行期对象。
- [运行期不删除线程和队列带来长期占用] → 对象生命周期覆盖单次上电全过程，复位重新初始化；连续 10 次任务验证堆空闲与句柄稳定，规避 `OsMemFree check error` 清理路径。
- [USART1 RX 中断负载与溢出影响控制周期] → 接收中断只做读寄存器与写环形缓冲，优先级低于编码器；1024 字节缓冲吸收突发，溢出计数与恢复由主机压力测试和实板测量验证。
- [TMR3 脉冲时序与 1 MHz 时钟误差] → 资源表保留 TMR3，05 用逻辑分析仪/示波器量测 280/23/9680 µs 并记录分频校准；时钟配置变化同步更新资源表。
- [DTR/RTS 或 USB 插拔触发复位] → 实板量测记录复位线路与供电效果；窗口禁用 DTR/RTS 并设置无流控；复位通过会话 token 变化识别，路线需重新上传，标定由启动自动加载 Flash 有效记录恢复并在窗口显示 `calibrated` 与 `CALIBRATE DIAG`。
- [隔离树与仓库源码漂移] → 准备脚本从 `firmware/` 单向叠加并记录输入 hash，构建产物清单记录补丁顺序；课程目录 hash 构建前后比对。

## Migration Plan

- 新增 `firmware/product/route_car/`、`firmware/src/app/`、`firmware/src/platform/`、`firmware/src/serial/uart1_port.{c,h}`、`firmware/patches/`、`firmware/scripts/` 与 `tests/foundation/`、`tests/build/`；课程源码与既有固件保持原位。
- 各阶段在仓库/隔离树内完成源码、主机测试与 ARM 交叉构建并保留构建证据；全部软件经 DSH 复查后只在 07 集中烧录最终综合镜像一次。02 接入电机/编码器/运动线程与标定持久化动作，03 接入串口协议与路线，04/05 接入任务与采样，06 接入首次标定向导与窗口，07 形成综合交付包。
- 每阶段产物保留在 `dist/firmware/` 并由 manifest 记录；回退时恢复上一版 `route_car.*` 与匹配标定 JSON，课程历史固件继续保留在 `exp_2/`、`exp_3/`。最终综合镜像遵循 252 KiB 程序上限与保留页检查。
- 实板验证在集中烧录最终综合镜像后按 GND 运行、首次标定向导与 `SAVE`/复位自动加载、架空四轮、落地标量、默认 USB 全流程与可选脱线验收推进，所有供电、USB、DTR/RTS、Flash 诊断与串口测量保存到 `evidence/hardware/foundation/` 与后续阶段证据目录。
