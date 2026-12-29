# Tasks

基础设施阶段贡献署名：**yggdts**；综合接口整合与后续修补：**chester**。来源和采用范围见 [贡献记录](../../../docs/contributions.md)。

## 1. 单一产品、启动与独立构建软件

- [x] 1.1 按课程附件 `exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104/` 真实布局建立 `firmware/product/route_car/` 完整产品目录：`BUILD.gn`、`config.json`（`product_name=route_car`、board `slhsp104`、kernel `liteos_m`、`product_adapter_dir` 指向 `//vendor/hihope/route_car/hals`）、`kernel_configs/`（复制课程 `debug.config`）、`ohos.build` 与 `hals/` 适配目录；在 `firmware/src/BUILD.gn` 与 `firmware/src/app/route_car_main.c` 建立唯一 `RouteCarEntry` 入口，统一板级初始化、复位停车、PC1 状态 LED 与启动标识，排除课程 demo 静态库；用 `tests/build/test_product_sources.py` 检查产品布局文件齐全、入口唯一、BUILD.gn 仅链接 `route_car_app`、无课程 demo 源，并在交叉编译后核对 ELF 初始化段与符号进行验证。
- [x] 1.2 在 `firmware/src/platform/board_init.{c,h}` 实现时钟、GPIO 默认安全状态、PC1 心跳与模块初始化顺序表，启动首次动作输出四轮停车并打印启动标识；用主机桩测试核对初始化顺序、失败时停车标志与 LED 故障状态，并在 ELF 反汇编中核对 `Motor_Stop` 与唯一初始化调用验证。
- [x] 1.3 在 `firmware/patches/` 建立 `0001-heap-from-linker.patch` 与 `0002-usart1-bidirectional.patch`，在 `firmware/scripts/prepare_workspace.sh` 实现隔离树复制、课程包安装、按真实产品布局将 `firmware/product/route_car/` 安装为 `vendor/hihope/route_car/`（保留课程原产品目录）、叠加 `firmware/src/`、补丁顺序应用与输入 hash/工具版本/产品布局清单记录；在不含 `out/.repo/vendor/device` 的临时隔离树上执行准备脚本，核对安装后 `config.json`/`kernel_configs/`/`ohos.build`/`hals/`/`BUILD.gn`、补丁前后文件 SHA-256、日志与 `~/ohos` 未修改进行验证。
- [x] 1.4 在 `firmware/scripts/build_route_car.sh` 实现 `route_car` 构建（`build.py --product-name route_car`）、产物收集到 `dist/firmware/route_car.{bin,elf,hex,map}`、`dist/firmware/manifest.json`、`dist/firmware/SHA256SUMS` 与 `evidence/build/resource_table.json` 生成，manifest 字段对齐 07 的输入 hash、补丁、工具版本、退出码、SHA-256、RAM/Flash、堆范围与资源表要求；用一次完整构建核对退出码 0、manifest/resource_table/SHA256SUMS 字段与哈希、发布构建无测试钩子符号及 `exp_2/`、`exp_3/` 前后 hash 一致进行验证。
- [x] 1.5 编写 `firmware/README.md`，记录真实产品布局文件来源与清单、隔离树路径、工具版本、补丁顺序、构建与产物说明；按文档命令从干净环境复跑准备与构建，核对 README 路径与 manifest 字段一致并保存命令日志到 `evidence/build/`。

## 2. 堆边界、静态资源与生命周期软件

- [x] 2.1 实现 `firmware/src/platform/route_car_resources.{c,h}` 静态资源表，登记运动/串口接收/串口发送/采样线程（各 4096 B 栈与固定优先级）、1024 B RX 环、8 × 256 B TX 控制队列、遥测槽、16 × 32 B 串口命令队列、采样任务/结果队列（各 4 × 48 B）与状态/结果/标定/ADC 互斥锁；用 `tests/foundation/test_resources.c` 在主机桩环境验证创建顺序、容量、所有权与创建失败位，并交叉编译核对 MAP 静态占用与 `evidence/build/resource_table.json` 一致。
- [x] 2.2 在 `route_car_resources.c` 实现启动阶段一次性创建并持续复用的线程/队列/锁句柄保存与堆快照，运行期路径无 `osThreadNew`/`osMessageQueueNew`/`osMutexNew` 与删除调用；用源码与反汇编检查及主机模拟连续多任务测试验证句柄不变、堆空闲量稳定、无 `osThreadTerminate`/`osMessageQueueDelete`/`osMutexDelete` 调用。
- [x] 2.3 在 `firmware/src/platform/board_init.c` 与构建检查中接入链接堆边界与栈/堆断言：`LOSCFG_SYS_HEAP_SIZE` 使用 `__heap_end - __heap_start`，检查 `__heap_start < __heap_end <= __stack_limit < __stack_end` 且总静态 RAM/栈/队列/堆在 96 KiB 内；用 `firmware/scripts/verify_foundation.py` 解析 MAP、目标配置与反汇编，验证无 `200*1024`/`0x32000` 常量并输出 `evidence/build/foundation_check.json`。
- [x] 2.4 编写 `firmware/src/platform/README.md`，记录启动顺序、线程/队列/互斥锁表、静态内存预算、复位与失败处理及扩展资源流程；按文档核对资源表与 `evidence/build/resource_table.json` 一致，并用资源预算主机测试验证新增条目超出上限时检查失败。

## 3. USART1 双向底层与资源冲突软件

- [x] 3.1 在 `firmware/src/serial/uart1_port.{c,h}` 实现 USART1 PA9 TX/PA10 RX 初始化（115200 8N1、无流控、默认映射、RX 中断优先级低于编码器）与 1024 字节静态 RX 环形缓冲，溢出时保留已有字节、累加 `rx_overflow` 并清除 ORE/错误标志；用 `tests/foundation/test_uart_port.c` 虚拟寄存器/中断测试验证逐字节、满环、溢出恢复和大突发输入，并交叉编译核对 `USART1_IRQHandler` 强符号与 PA9/PA10 配置。
- [x] 3.2 在 `uart1_port` 实现有界 TX 字节接口、发送完成计数、错误/丢弃计数与短临界区，启动前提供短时轮询启动日志，调度启动后提供非阻塞发送；用主机测试验证队列满返回有界失败、完成计数递增、发送期间控制周期保持，并检查源码临界区限制在寄存器与游标操作内。
- [x] 3.3 在 `firmware/src/platform/route_car_resources.h` 与 `verify_foundation.py` 中建立资源冲突检查表：TMR4/9/2/1（iCar id0..id3：PD14/15、PE5/6、PA0/1、PE9/10）与对应引脚、四路 EXINT 强向量、USART1、ADC2 CH4/CH6、PC8、PC1、TMR3、SysTick 与 1000 Hz tick 唯一归属，移除 PB10/PB11 与 `TMR2_MUX_10`；用静态检查脚本核对无重复初始化、无 USART2/DMA 初始化、向量表四个 EXINT/USART1 强符号各一处、TMR1 OEN 与 TMR2/4/9 无 OEN，并在 `evidence/build/` 输出冲突检查报告。
- [x] 3.4 编写 `firmware/src/serial/README.md`，说明 `uart1_port` 与 03 协议层边界、RX/TX 缓冲与计数、`USART1_IRQHandler` 优先级及错误处理；按文档在主机运行环形缓冲与 TX 计数示例并核对与 03 `firmware/src/serial/` 接口约定一致。
- [x] 3.5 在 `firmware/patches/`、链接脚本与 `firmware/scripts/verify_foundation.py` 中实现 256 KiB Flash 末两页 `0x0803F000`/`0x0803F800` 保留区、程序镜像 252 KiB 上限与链接重叠阻断，并实现 `firmware/src/platform/flash_store.{c,h}`/`flash_store_at32.c` 双页记录后端（头部 magic/schema/length/generation/CRC/最后 commit）；用主机测试覆盖两页交替写入、generation 递增、CRC/commit 校验、越界读写擦除拒绝、镜像越界/重叠链接失败与正常镜像 `_flash_end <= 0x0803F000` 验证，结果保存到 `evidence/build/`。
- [x] 3.6 在启动流程中接入 `flash_store_at32_init()` 与自动加载入口，核对保留区符号 `__calibration_start`/`__calibration_end`、启动失败停车与无动态分配；用主机桩测试验证后端初始化先于自动加载、Flash 校验失败时保持默认未校准状态并记录诊断，交叉编译检查启动调用顺序与符号。
- [x] 3.7 编写历史 USB 行为主机回归测试：模拟 DTR/RTS 电平组合、端口打开/关闭、USB 插拔与 MCU 复位，验证窗口两阶段打开参数、空/同/异 session token 识别、复位后路线清空与 Flash 标定自动加载结果展示；保存测试日志到 `evidence/host/protocol/` 与 `evidence/build/`。

## 4. 主机与交叉编译验证

- [x] 4.1 运行 `tests/foundation/` 与 `tests/build/` 主机测试，核对资源表、堆/栈检查、启动顺序、USART1 环形缓冲/TX 计数、产物与 manifest 校验用例全部通过；保存命令、退出码、用例计数与日志到 `evidence/build/`。
- [x] 4.2 在隔离构造的 `ROUTE_CAR_TEST_HOOKS` 或故障注入主机测试中覆盖线程/队列创建失败、堆超限链接阻断与启动失败停车；用测试断言退出码非 0、停车标志与 LED 故障状态，并确认发布构建不含测试钩子符号。

- [x] 4.3 执行完整 `route_car` 交叉编译并运行 `verify_foundation.py`，核对构建退出码 0、产品目录含 `config.json`/`kernel_configs/`/`ohos.build`/`hals/`、`dist/firmware/route_car.{bin,elf,hex,map}`、`manifest.json`、`SHA256SUMS` 与 `evidence/build/{resource_table,foundation_check}.json` 齐全且互相一致、ELF 无课程 demo 入口、发布构建无测试钩子符号、堆边界/USART1/向量/资源表/Flash 252 KiB 上限与保留页检查通过及 `exp_2/`、`exp_3/` 哈希未变；保存报告到 `evidence/build/`。

## 5. 实板验证

- [ ] 5.1 记录 MCU 完整料号、板型、供电档位与接线，在软件主机测试/ARM 构建/DSH 复查完成后集中烧录最终综合 `route_car` 一次（VDD 档烧录后切回 GND 档复位），核对启动标识、PC1 待机指示、四轮初始停车输出与 Flash 保留区诊断；保存烧录参数、固件 SHA-256、串口启动日志与测量记录到 `evidence/hardware/foundation/`。
- [ ] 5.2 在电池独立供电下确认启动与待机停车，插拔 USB 与开关串口并测试 DTR/RTS 各电平组合，记录电压、复位标识、会话 token 变化、复位后停车状态与 Flash 标定自动加载结果到 `evidence/hardware/foundation/power_usb.md` 与 `dtr_rts_findings.json`，验证窗口端口打开参数（DTR/RTS 禁用、无流控）与实际线路行为一致并执行历史 USB 回归检查。
- [ ] 5.3 在实板通过串口进行 PA9/PA10 双向收发测试，覆盖逐字节/连续字节、115200 8N1 参数与超长输入溢出恢复，并核对运动线程控制周期与编码器中断在串口压力下保持运行；用 Agent Log CLI 检索启动/异常日志并保存 session、关键行索引与测量数据到 `evidence/hardware/foundation/`。
- [ ] 5.4 连续执行 10 次复位/启动或空任务周期测试，记录堆空闲、线程/队列句柄、PC1 状态与启动失败计数，核对无 `OsMemFree`、watchdog、panic 或异常复位；保存运行余量与日志索引到 `evidence/hardware/foundation/`。
