# 综合项目历史风险与只读审查记录

- 审查日期：2026-12-22
- 审查范围：仓库 `project/`、OpenSpec 七个 change、`exp_2/task4` 的电机/编码器与堆/串口修正、`exp_3/task5` 的 `build_ls.py` dprintf 修补、`exp_3/task6` 的传感器/ADC/堆/UART、`exp_3/task8` 的内核例程与堆/向量/UART，以及 `openspec/WORK_STATUS.md`、历史串口会话摘要。
- 限制：初次审查为**独立只读审查**（未打开 COM、未连接/烧录/复位硬件、未执行 SSH、未读取 `SUDO_PASSCODE`、未提交）；2026-12-22 按父代理要求仅修改被授权的基础平台文件与本报告，未操作硬件/串口。USB 主机端 DTR/RTS false 开端口由 UI 代理负责，本报告不声称其已实现或通过。
- 审查时仓库基线：`project/` 内当前落地的是 change 01 的基础固件与测试/构建证据；`tools/route_editor/` 尚未落地，`project/firmware/patches/` 只有 `0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch`，02–07 的运动/编码器/协议/采样/窗口实现与对应的 host/hardware 证据目录尚未出现。因此下文把“历史已证实问题”“当前基线的真实代码检查”“后续实现必须补做的检查/实板观测”分开记录；不能把 01 静态检查通过当成综合固件已完成验收。

## 0. 风险总表

| 级别 | 风险项 | 真实位置/根因 | 当前状态 / 必做动作 | 实板观测项 |
| --- | --- | --- | --- | --- |
| 高 | 串口打开/关闭触发 MCU 复位，任务、标定、结果丢失 | CH340 接 USART1 PA9/PA10；DTR/RTS 线路未实测；`project/openspec/changes/01.../tasks.md:34`（5.2）未完成；`project/openspec/changes/06.../design.md:64` 的两阶段打开尚未实现 | 所有硬件目录尚未建立；窗口实现前先量测 DTR/RTS 与复位线路；保留空 session token 识别复位流程 | 量测 DTR/RTS 各组合、插拔 USB、开/关端口时 NRST 与复位标识；记录 token 从旧 token 变为空及 `calibrated=0` |
| 高 | COM 口被 VS Code 监视器、烧录软件、serial_share 或旧窗口占用 | `AGENTS.md:13` 明确扩展拥有串口；`project/README.md:50`、`project/docs/acceptance.md:48`、`project/openspec/changes/07.../design.md:71` 要求切换前释放；根目录 `SERIAL_SHARE.md:3-7` 与 `start_serial_share.ps1:35` 说明共享端及远控可改 RTS/DTR/BREAK | 当前 root `serial_share.py` 配置占用 COM9；Windows 独占打开失败须给出明确提示，退出/异常在 `finally` 关闭；禁止死循环快速重开 | 占用时打开端口记录错误类型；释放后重开成功；确认无残留句柄/重枚举 COM 号变化 |
| 高 | 长关中断 TX/printf 阻塞 10 ms 控制与编码器 | 原始 `exp_2/task2/附件/device/.../system/dprintf.c:25-34` 在 `dputs()` 内 `LOS_IntLock()` 包住整个字符串轮询发送；256 B @115200 ≈22 ms；`exp_2/task4/serialfix/SERIAL_FIX_REPORT.md:128-130` 已明确风险 | 当前 `project/firmware/patches/0002-usart1-bidirectional.patch:294-315` 已删除 `dputs` 的全局关中断；`exp_3/task5/build_ls.py:18-30` 也在修补 dprintf。仍需检查 02–07 运行路径不调用 `printf`/不死等 TX | 串口高负载/连续日志下测 `max_control_interval_us`、编码器计数、SysTick、是否丢帧 |
| 高 | 中断向量未生效，进入 `Default_Handler` 死循环 | 课程配置 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0`；`bsp_encoder.c:23-25` 明确必须用 Flash 强向量；弱默认在 `startup_at32f403a_407.s:362-372` | 01 基线 EXINT 仍为弱默认（`verify_foundation.py:549-586` 记为 `reserved_for_02`）；02 接入时必须强符号且被 whole-archive 链接，检查 `.isr_vector` 实际内容 | 手转四轮触发 EXINT；若进 Default_Handler 会卡死/看门狗复位；验证 USART1 与 4 路 EXINT 向量、优先级 |
| 高 | 堆越界 / 运行期回收破坏堆 | `exp_2/task4/heapfix/target_config_heapfix.patch` 修复固定 `200*1024`；`task8` 删除队列/线程后出现 `OsMemFree check error`（`openspec/WORK_STATUS.md:167-168`, `openspec/changes/complete-task8-kernel-routines/design.md:57-84`） | 01 已用链接符号差与链接脚本 ASSERT（`project/firmware/patches/0001-heap-from-linker.patch`）；02–05 必须启动一次性创建、运行期零分配/零删除/线程永不返回 | 连续 10 次任务记录堆空闲、最大空闲节点、句柄；日志检索 `OsMemFree`/panic/watchdog/reset |
| 高 | TMR2/4/9 OEN 误用导致 `motor_init()` 必失败 | `exp_2/task4/runfix/motor_oen_fix.patch`、`RUN_FIX_REPORT.md`；旧 `motor.c:189-208` 对通用定时器调用 `tmr_output_enable` 并读 `brk_bit.oen`(+0x44 bit15) | 历史会话 `20261208_160257_COM9` 已实证 NG；项目当前还没有 `0003-motor-oen-cctrx.patch`/电机驱动，02 必须加入并验证 CCTRL `0x1111/0x1100/0x0011`，不得恢复 OEN 调用/读取 | 架空逐轮低 PWM；看启动日志/是否四轮响应；测 PWM 频率 15/30 kHz；禁止用固定 2000 死区直接跑 |
| 高 | 编码器映射/相序/接线未验证，仅第二通道有历史响应 | `PIN_MAPPING_AND_ALGORITHM.md:74-93`；`bsp_encoder.c:40-81,130-148`；历史 `20261208_161632_COM9` 仅 `rps_milli=0,-193,0,0`；`openspec/WORK_STATUS.md:103-112` | 02 必须复用原理图映射并逐轮手转核对；确认 M2/M3 A/B 相反与符号；确认 1232 counts/rev 需实测；`encoder_sign`/`motor_sign` 分开标定 | 四轮手转正反转均有计数；其余三通道无响应需查接线/EXINT/GPIO；示波器看 A/B 相与高速方向误判 |
| 高 | 共享 ADC 无界等待/无互斥/时序抖动，PC8 卡低 | `exp_3/task6/src-course/.../sensor_adc.c:25-34` 校准 `while` 无超时、`sensor_adc_read:44-51` 100 万次忙等且无互斥；`pm25.c:49-62` 用 `dwt_delay_us` 忙等且低脉冲期间可能被抢占 | 05 实现必须按 `design.md` 加 20 ms 校准超时、10 ms/预算转换超时、adc_mutex 覆盖通道选择到读取且所有路径释放、PC8 任何退出路径恢复高电平 | 示波器量 PC8 低 280 µs、23 µs、恢复 9680 µs、周期约 10 ms；MQ-2/PM2.5 连续读数；模拟超时/取消看 PC8 是否回高 |
| 高 | Flash 型/容量/备份未确认，镜像大小门槛不一致 | `AT32F403AxC_FLASH.ld:4-35` 名称 xC、注释 1000K/96K；`project/.../verify_foundation.py:35-36` 允许 1000 KiB；`exp_3/task8/.../03_verify_firmware.py:28,352-354` 按 256 KiB 保守检查；`LOCAL_PREPARATION.md:48-67` 无型号/回读备份 | 当前 01 BIN=156,692 B、`_flash_end`=0x08026000，低于 256 KiB；07 前保持 ≤256 KiB 并读回完整型号/容量；禁止在无备份/门禁未满足时擦除或解保护 | 拍摄芯片印字、ISP/ATmap 读 ID/FlashSize/选项字节；VDD 烧录后切 GND 复位；确认启动 0x08000000 且原固件可恢复流程 |
| 中 | USART1 初始化未彻底清除 ROM/ISP 残留状态 | `project/firmware/src/serial/uart1_port.c:57-119` 未调用 `usart_reset(USART1)`，只清 TDC，未清 RDBF/PERR/FERR/NERR/ROERR、IDLE/其它中断/DMA/RX/TX 状态；而 `exp_3/task6/scripts/02_apply_platform_fixes.py:63-64` 明确加了 `usart_reset` | 建议 `route_uart_board_init` 先 `usart_reset`（或等价完整寄存复位），禁用 DMA/无关中断，清 pending flags/NVIC pending，再配置并开中断；主机桩测试补该项 | 烧录后首次启动/Bootloader 跳转后连续发字节，检查是否立刻产生错误计数或首行乱码 |
| 中 | 拔 USB 后 CH340 掉电导致 PA10 被拉低/浮空，RX 中断风暴 | 01 打开 USART1 RX（`uart1_port.c:92-93,115-117`）；历史 task4/task6/task8 为避免 CH340 TX 争用只做 TX-only（`serialfix/SERIAL_FIX_REPORT.md:9-12`, `exp_3/task8/.../0003-usart1-tx-only-rx.patch`） | 01 PA10 配输入上拉且不驱动（正确），但 RX 开启后必须验证电池独立供电/拔 USB 时 PA10 电平与 RX 中断/错误计数；必要时仍保持全双工但验证无风暴，禁止把 PA10 配成输出 | 电池运行拔 USB：PA10 直流电平、`rx_accepted/rx_framing_error/rx_overrun`、最大控制间隔；确认任务继续完成 |
| 中 | 运行期 printf 与协议帧争用 TX 环/写入者，丢字节或交错 | `uart1_port.c:139-194` 有 512 B TX 环、`s_tx_writer_busy` 并发时直接丢弃 `len`；`dputs` 逐字节调用 `route_uart_putchar`；协议层尚未实现 | 协议帧必须由 serial_tx 单线程一次 `uart1_write` 提交；运行期禁止 `printf`；格式化/拷贝在锁外但帧提交要原子；发送线程处理部分接受和 `tx_dropped`，ACK 以 `tx_completed` 判定；遥测只保留单槽可丢 | 满负荷下控制响应/STOP 不被日志淹没；`tx_dropped` 计数预期；ACK 500 ms 定时准确；编码器中断不被 TX 阻塞 |
| 中 | 2048 B 线程栈 + `printf` 256 B 局部缓冲导致栈溢出 | BSP `dprintf.c` 的 `printf` 使用 `char buf[256]`；`route_car_resources.c:10-14` 四线程仅 2048 B；`route_car_main.c:24` 主线 `line[224]` | 02–07 运行线程避免大局部缓冲/浮点 `printf`；协议解析、结果分页、采样线程控制栈上数组；栈使用纳入连续运行观测 | 连续任务/结果分页/满队列压力时不出现 HardFault、栈哨兵/堆检查错误 |
| 中 | 运动线程/采样线程提前返回或删除内核对象触发回收缺陷 | `route_car_resources.c:145-203` 已做 fail-safe 无限循环；task8 实板 `OsMemFree check error` 根因未定 | 所有线程入口用 `for(;;)`，禁止 `osThreadTerminate`/`osMessageQueueDelete`/`osMutexDelete`；模块初始化失败走停车循环 | 复位/失败注入/连续 10 次任务后查 `OsMemFree check error` 与堆余量 |

## 1. USB DTR/RTS 开端口复位

### 1.1 真实文件与已知事实

- 课程板 CH340 接 USART1 PA9/PA10（经 R65/R69 33Ω），见 `exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md:69`、`exp_2/task2/at32-template-check/README.md:57`、`exp_3/task6/HARDWARE_REQUIREMENTS.md:21-31`。
- 但在本次审查时，**没有 DTR/RTS 对 NRST/启动模式影响的实板测量结果**：
  - `project/openspec/changes/01-establish-controller-foundation/design.md:101-106` 只定义步骤与 `evidence/hardware/foundation/dtr_rts_findings.json` 字段；
  - `project/openspec/changes/01-establish-controller-foundation/tasks.md:34` 的 5.2 仍未勾选；
  - `project/evidence/` 当前只有 `build/` 与 `README.md`，尚无 `hardware/foundation/`、`power_usb.md`、`dtr_rts_findings.json`；
  - `exp_2/task3/course_build/scripts/24_serial_verify.py:25-31` 也明确指出“完整 CH340 页面、跳线/DTR/RTS 接线和实际板版本没有测量”。
- 历史文档反复提示打开/关闭端口可能影响控制线：
  - `exp_2/task2/at32-template-check/LOCAL_PREPARATION.md:57`：即使脚本不显式切换 DTR/RTS，操作系统/USB 驱动在打开/关闭时仍可能影响控制线；
  - 根目录 `start_serial_share.ps1:35`：RFC2217 远端可修改波特率/校验/RTS/DTR/BREAK，可能复位所连硬件；
  - `project/openspec/changes/06-build-python-route-editor/design.md:64,109` 规定两阶段打开（`Serial(port=None)` 先置 `dtr=False/rts=False`，再绑定打开，禁用 `dsrdtr/rtscts`），但当前 `project/tools/route_editor/` 尚未落地，不能声称已实现或验证。

### 1.2 根因与风险

- CH340 的 DTR/RTS 若经跳线/三极管/电容接到 AT32 的 NRST/BOOT 线，打开端口时 Windows 串口驱动初始化控制线（或默认拉高再拉低）可能产生复位脉冲，或使芯片进入 ROM Bootloader；即使 CH340 没有自动复位电路，VDD/GND 档切换、USB 插拔供电也可能复位。复位将清空 RAM 中的 session token、路线、标定、结果，并触发 `board_early_park()`/`board_park_motors()` 停车；窗口若不能识别复位，会把旧 run_id/状态误当成同一次执行。
- 关闭窗口或异常断开时，句柄释放/控制线回落也可能产生边沿；必须在 UI 中按 session token 判空并恢复流程，而不能依赖“端口打开不等于复位”的假设。
- 仓库内根目录 `SERIAL_SHARE.md:3-7` 显示当前还存在 COM9 共享服务；任何远端客户端执行 DTR/RTS/BREAK 都可能改变 MCU 状态，属于同一风险面。

### 1.3 实施检查项

1. Windows 客户端严格按合同执行两阶段打开，并在打开失败、运行异常、退出窗口的 `finally` 中关闭串口；不要把 `dtr=False/rts=False` 只写在注释里，要对调用顺序/参数做单元测试（可用 mock transport 断言先设置状态再 `open()`，不得在打开前调用会抛 `PortNotOpenError` 的 API）。
2. 实板测试前先确认 `dtr_rts_findings.json` 的实测字段：`port, baud, dtr_initial, rts_initial, dtr_rts_effect, usb_power_effect, battery_runtime, notes`；若 CH340 的确切 DTR/RTS 连线仍未知，试验时用万用表/示波器量 NRST 与 BOOT 引脚，而不是盲猜驱动行为。
3. 把“空 session token”作为复位唯一可靠信号：重连先发零 session `STATUS`；token=0 清空本地 run/标定提示重新上传；token 相同读取原任务结果；token 非零异值显示 `SESSION_BUSY`（合同 `project/docs/contracts.md:47,94-96`，`project/openspec/changes/06.../design.md:66,80`）。
4. 不要用反复开关端口来“尝试恢复”；若打开触发复位，需要先确认电源/复位线路并在测试记录中写明档位（GND 运行、VDD 烧录后切回 GND 复位）。

### 1.4 实板观测记录项

- 电池独立供电、USB 插入/拔出、VDD/GND 档切换、端口打开/关闭各阶段：USB 5V、板 3.3V、NRST、BOOT0/BOOT1 电平；MCU 是否复位、启动日志是否出现 `[route_car] boot`、`board_reset_reason()`/reset flags、session token 是否变空。
- 空闲、复位、倒计时、运行中复位时四轮输出是否立即低/滑行；启动日志 `[ROUTE_CAR] foundation ready` 与电机停车现象。
- 打开端口瞬间是否出现 stderr/驱动错误；关闭后立即重开是否成功；COM 号是否因枚举改变。

## 2. 端口占用与归属

### 2.1 真实约束

- `AGENTS.md:13`：**不要直接打开 COM 口**，VS Code 串口监视器扩展持有它；日志分析使用 Agent Log CLI（`AGENTS.md:17-43`）。
- `project/README.md:50`：窗口接管串口前释放 VS Code 监视器和烧录软件占用。
- `project/docs/acceptance.md:48`：烧录软件、窗口、监视器轮流持有，切换前释放。
- `project/openspec/changes/07-validate-integrated-missions/design.md:71`：端口争用与日志丢失的处置。
- 根目录 `SERIAL_SHARE.md:3-7`、`start_serial_share.ps1:35`：当前 WYW 共享端使用 COM9；RFC2217 客户端可改变线路状态/复位硬件；共享端与本地窗口**不能同时占有 COM9**。
- `exp_2/task2/at32-template-check/LOCAL_PREPARATION.md:57`：脚本已有持续数据时拒绝发 Bootloader 同步字节，但打开/关闭仍可能影响控制线。

### 2.2 代码/流程检查

- Windows `serial.Serial.open()` 对已占用端口通常抛 `SerialException`/`PermissionError`（拒绝访问）；窗口必须捕获并显示“端口被占用，关闭 VS Code 监视器/烧录工具/serial_share 后重试”，不能显示为普通超时或自动循环重试。
- 窗口必须保证：UI 关闭/异常退出时后台 reader/worker 线程先停止/退出，再在 `finally` 关闭端口；切换连接时先关旧句柄再开新句柄；不要在重试循环里积累句柄；不要与 `--mock` 或自动测试同时打开真实 COM。
- 烧录前释放窗口/监视器/共享服务；烧录后释放 HiBurn/Artery ISP 再打开应用串口。串口占用与 DTR/RTS 实测记录仍属于待完成实板项（01 tasks 5.2、5.3，06 tasks 6.1）。

## 3. TX 阻塞与长关中断

### 3.1 历史根因（已证实）

- 原始 BSP `/exp_2/task2/附件/device/soc/artery/at32f4xx/liteos_m/system/dprintf.c`：
  - `dputs()` 在 `LOS_IntLock()` 内对整个字符串逐字节调用 `fputc`（`dprintf.c:25-34`）；
  - `printf()` 先在调用线程栈上分配 `char buf[256]`，格式化后再 `dputs`（`dprintf.c:23,36-49`）；
  - 旧串口发送是 `TDBE/TDC` 轮询（`exp_2/task4/serialfix/SERIAL_FIX_REPORT.md:13,49`、`exp_2/task4/serialfix/usart1_log_path.patch:229-241`）。
- 115200 8N1 每字节约 86.8 µs，256 B 最长约 22.2 ms 全程关中断；`SERIAL_FIX_REPORT.md:128-130` 已直接记录这一风险（会压住 10 ms 运动周期和 EXINT 编码器中断）。
- `exp_2/task4/serialfix`、task6、task8 的补丁均没有删除 `dputs` 里的全局 `LOS_IntLock`；task8 仍通过轮询 printf 输出，长时间日志会放大该风险。`exp_3/task5/build_ls.py:18-30` 是历史中明确移除该关中断的修补：
  - 删除 `intSave = LOS_IntLock();`、`LOS_IntRestore(intSave);` 与全局 `unsigned int intSave`；
  - 把 `if(len > 0)` 改为 `if(len >= 0)`，避免空格式化结果打印 `printf error!`；
  - 该脚本直接改写共享树 `~/ohos-task6-course/device/.../dprintf.c`（`build_ls.py:11-12,41-42`），并在每个产品构建摘要记录 `bsp_console_sha256`（`build_ls.py:88`）。
- 该修补仍有两点副作用/限制：`prepare_console` 依赖固定文本布局且是就地改写共享树（task5/task6 若共用树会互相影响，重建需记录 hash）；移除全局关中断后多线程 `printf` 会交错（见下）。

### 3.2 当前 `project` 基线检查

- `project/firmware/patches/0002-usart1-bidirectional.patch:294-315` 已经从 `dprintf.c` 删除 `intSave`、`LOS_IntLock()`、`LOS_IntRestore()`，因此当前镜像不会因 BSP `printf` 长关中断。项目仍保留 `if(len > 0)`，空串会走 `printf error!`（非致命，但运行期不应依赖 printf 日志）。
- `project/firmware/src/serial/uart1_port.c`：
  - `uart1_write()` 在锁外拷贝，`LOS_IntLock()` 只保护 writer busy、`s_tx_head` 提交、启动发送与统计（`uart1_port.c:139-194`）；没有整帧关中断，设计正确。
  - 但 **TX 环只有 512 B**（`uart1_port.h:22`）；`uart1_write()` 空间不足只接受部分字节，其余计入 `tx_dropped`；另一线程正在写时 `s_tx_writer_busy` 为真，直接返回 0 并把整批 `len` 计入丢弃（`uart1_port.c:155-165`）。协议层绝不能把 `uart1_write()` 当阻塞全写；需按返回值/发送线程重试，并避免多写者。
  - `uart1_port_console_putc()` 在调度器运行后走 `uart1_write(&ch, 1)`（`uart1_port.c:250-260`）；而 `dputs()` 是逐字符调用。这意味着运行期两个线程同时 `printf` 可能因 busy 丢字符或互相穿插；协议帧若走同一通道必须单线程以完整帧提交，日志与协议帧不可混写。
  - `uart1_irq_handle_tx()` 只做标志判断、计数与单字节写 DT（`uart1_port.c:344-363`），无循环无 printf；TDC 清除依赖“读 STS 后写 DT”的硬件序列（`at32f403a_407_usart.c:620-621`），空环时 `usart_flag_clear(TDC)` 清 TDC 的可靠性需实板确认不产生重复中断。
  - `USART1_IRQHandler` 强符号（`uart1_port.c:365-369`），优先级 2（`uart1_port.h:23`），低于编码器 EXINT 优先级 1；需在实板负载下确认 USART1 ISR 不拖延 10 ms 控制周期。
- `route_uart_board_init()` 配置问题（具体代码缺口）：`uart1_port.c:57-119` 只清了 TDC 标志（94-96 行），**没有调用 `usart_reset(USART1)`**，也没有清 RDBF/PERR/FERR/NERR/ROERR 或关闭 DMA/无关中断、清 NVIC pending。历史 `exp_3/task6/scripts/02_apply_platform_fixes.py:63-64` 和 `patches/0002-uart1-pa9-pa10-log.patch:104-105` 专门加了 `usart_reset(PRINT_UART)` 以清除 ROM/ISP Bootloader 遗留状态。当前驱动在串口烧录后首次启动时存在继承波特率/奇偶/DMA/挂起错误标志的风险；建议在关闭 USART 后调用 `usart_reset(USART1)`、清所有状态标志/挂起 NVIC，再配置并使能，并补主机桩测试。
- 启动期日志路径：`route_car_main.c:21-39` 用 `snprintf` 到 `line[224]` 后 `uart1_port_console_write`；在 `OHOS_SystemInit` 阶段调度器未启动，走每字节 50000 次自旋的有界轮询（`uart1_port.c:262-280`），启动期可接受；调度器启动后不可再让控制/采样路径做轮询等待。

### 3.3 实施/代码检查清单

- 02–07 的所有运行路径（运动循环、编码器 ISR、采样线程、协议解析/发送、标定测试）不得调用 `printf`/`snprintf` 长日志作为控制依赖；日志若必须保留，走非阻塞独立路径/低优先级单槽丢弃，控制帧和 STOP 优先。
- 协议发送统一由 `serial_tx` 线程取 `tx_control_q` 控制帧一次写入；遥测单槽拥塞丢旧；ACK 的“最终字节已发出”只能依据 `uart1_tx_completed()` 与 `s_tx_inflight` 语义，500 ms 超时进入 `TX_TIMEOUT` fault（合同 `docs/contracts.md:94`、03 design `design.md:19,33`）。
- 实时性验收：在串口满负荷（主机持续发帧/固件持续回帧/周期日志）下记录 `max_control_interval_us`，目标首次 ≤20 ms；连续 3 周期超限进入 `CONTROL_OVERRUN` 停车（合同 `docs/contracts.md:102`、02 design `design.md:47`）。

## 4. 强向量与 NVIC

### 4.1 事实与真实位置

- `exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md:90-93`：课程 `target_config.h:57` 的 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0`，必须使用 Flash 向量 + 强符号 `EXINTx_IRQHandler`，**不能**调用 `LOS_HwiCreate()`（旧 `openharmony-car` 是 `=1` 才用，不能照搬）。
- `exp_2/task4/src-course/device/.../bsp_encoder/bsp_encoder.c`：
  - 23-25 行 `#if LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT` 直接 `#error`；
  - 88-110 行强符号 `EXINT2_IRQHandler`(M1)、`EXINT0_IRQHandler`(M2)、`EXINT15_10_IRQHandler`(M3)、`EXINT9_5_IRQHandler`(M4)；
  - 130-148 行 EXINT line 配置与 NVIC 使能；143-144 行保留 `main()` 的 `NVIC_PRIORITY_GROUP_2`，不按教程改 GROUP_4；优先级 1；
  - 断言 `--whole-archive`：否则只被弱向量引用的 ISR 目标不会被归档链接（注释 8-10 行）。
- 启动文件 `exp_2/task2/附件/device/soc/artery/at32f4xx/liteos_m/startup/startup_at32f403a_407.s`：
  - 向量名与索引：EXINT0 行 139（IRQ6）、EXINT2 行 141（IRQ8）、EXINT9_5 行 156（IRQ23）、USART1 行 170（IRQ37）、EXINT15_10 行 173（IRQ40）；
  - 弱别名：269-277（EXINT0/2）、320-321（EXINT9_5）、362-363（USART1）、371-372（EXINT15_10）；
  - `Default_Handler: b Infinite_Loop`（98-100 行）：任何误开启但未实现的中断会挂死而非恢复。
- 项目基线检查：
  - `project/firmware/src/BUILD.gn:1-12` 将 `route_car_app` 编成静态库并由产品 `BUILD.gn:10-21` 的 `explicit_libs` whole-archive 链接，入口与 USART1 强符号可保留；02 加入编码器源文件必须继续放在此库或被 whole-archive 列表包含。
  - `project/firmware/scripts/verify_foundation.py:414-586` 已实现从 `.isr_vector` dump 校验向量指向/Thumb bit；当前 01 阶段四个 EXINT 仍是弱默认，报告为 `reserved_for_02`（`verify_foundation.py:549-586`）；USART1 强符号唯一且向量匹配（528-547）。该阶段检查将 EXINT 记录为预留状态，后续综合镜像需核验四个强向量。
  - `route_car_resources.c:61-91` 与 `route_car_resources.json:172-211` 登记了四个 EXINT 向量，但状态是 `reserved_for_02`，不能把资源表登记冒充为已实现。

### 4.2 检查项

- 02 加入编码器后，更新 `route_car_resources.json` 状态，重新运行 `verify_foundation.py` 确认四个 EXINT 强符号唯一、`.isr_vector` 对应索引指向强处理函数且 Thumb 位为 1；同时确认仍无 USART2/DMA 控制台强 ISR。
- 检查共享 IRQ（EXINT9_5 对应 line5-9、EXINT15_10 对应 line10-15）只使能/只清本线；不要误清其它线；若后续扩展同共享线，需统一分发。
- 保持优先级：编码器 EXINT 1，USART1 2，TMR3 低于它们；所有临界区（`encoder_read_and_clear`、UART 环游标、PC8/TMR3 短操作）必须短，不能在这些 ISR 或关中断区内 `printf`/等待 ADC。
- 实板观测：启动后手转每一轮都有编码器变化且不卡死；若任一向量仍指向 `Default_Handler`，转动对应轮会直接挂死/看门狗复位。复位后读取 reset flags 可区分看门狗。

## 5. 堆边界、栈与 RAM 预算

### 5.1 历史根因

- 课程原始 `target_config.h` 写死 `LOSCFG_SYS_HEAP_SIZE 200*1024 = 0x32000`，从约 `0x200018f0` 起算到约 `0x200338f0`，越过 `__heap_end=0x20016000` 与 96 KiB RAM 顶端 `0x20018000`；`OsMemSystemInit` 会把内存池尾节点写到 RAM 外。证据见 `exp_2/task4/REPORT_CORRECTIONS.md:141-145`、`exp_2/task4/heapfix/target_config_heapfix.patch`、`exp_3/task8/README.md:209-246`。
- 修复为使用链接符号差 `__heap_end - __heap_start`，并检查 `OsMemSystemInit` 反汇编不存在固定 `0x32000`/`204800`（`exp_2/task4/runfix/verify_run_firmware.py`、`exp_3/task8/README.md:229-246`）。
- `task8_msgq` 实板在 `osMessageQueueDelete, status: 0` 与 `message-queue demo done.` 之后出现 `[ERR][IdleCore000]OsMemFree check error!`（`openspec/WORK_STATUS.md:167-168`，`exp_3/task8/firmware/README.md:4-8`，`openspec/changes/complete-task8-kernel-routines/design.md:57-84`）。根因未定位，不能断言只是日志误报；项目采用启动创建、永不删除的固定生命周期来规避，但必须用连续运行验证。

### 5.2 当前 01 基线实测（来自已有构建证据，非本次重跑）

`project/firmware/patches/0001-heap-from-linker.patch` 已包含：
- `target_config.h` 堆宏改为 `__heap_end - __heap_start`；
- `AT32F403AxC_FLASH.ld` 追加 `ASSERT(__heap_start < __heap_end)`、`ASSERT(__heap_end <= __stack_limit)`、`ASSERT(__stack_limit < __stack_end)`、`ASSERT(__stack_end <= ORIGIN(RAM)+LENGTH(RAM))`。

`project/evidence/build/foundation_check.json:1185-1241` 当前记录：
- `__heap_start = 0x20003F98`、`__heap_end = 0x20016000`、堆大小 73,832 B（0x12068）；
- `__stack_limit = 0x20016400`、`__stack_end = _estack = 0x20018000`，栈区 7,168 B；
- `.data=1,424 B`、`.bss=13,832 B`、静态合计 15,256 B，加上堆 73,832 B、栈区 7,168 B、两处 1024 B gap，合计 98,304 B，`remaining_bytes=0`；
- `route_car_resources.h:41-47` 的固定预算表 12,416 B（4×2048 栈 + 3200 队列载荷 + 1024 RX 环）另加 512 B TX 环，合计 12,928 B；`route_car_resources.c:10-14` 的 4 个 2048 B 静态栈在 `.bss` 内，5 个队列由 `osMessageQueueNew()` 启动时从堆分配约 3,332 B（`project/firmware/src/platform/README.md:52-64`）。
- **注意**：`foundation_check` 的 `accounted_bytes=98,304`/`remaining_bytes=0` 是链接布局恒等式（堆填满 heap_start..heap_end），不能当作“运行时可用堆为 0”或“无剩余风险”；真实运行时余量应看启动后 `LOS_MemInfoGet` 堆快照（`route_car_resources.c:120-137,276-299`）与连续任务后的 `free_after`/`max_free_node_after`。
- 静态预算常量 `ROUTE_CAR_FIXED_BUFFER_BYTES` 只做名义值比较（`route_car_resources.c:432-447`），不随链接器实际 BSS 增长自动收紧；新增 02–05 静态数据时 LINKER 会推高 `__heap_start`、压缩堆。必须重新生成 `foundation_check.json` 并确认堆仍为启动队列/内核留足空间。

### 5.3 实施检查项

- 02–05 所有静态缓冲/结果数组（如 04 结果、05 128×36=4608 B 采样记录）登记资源表并检查 MAP 堆余量；禁止运行期 `malloc`/`osMessageQueueNew`/`osThreadNew`/删除接口/线程返回。
- 线程栈保持 2048 B 时必须审查调用链局部变量（特别是 `printf` 256 B 缓冲、协议帧/结果分页局部数组、浮点格式化）；建议运行路径使用静态缓冲或整数分段格式化。
- 连续 10 次任务/复位循环记录 `route_car_resources_heap_snapshot()` 的 `used_before/used_after/free_after/max_free_node_after` 与每线程栈余量（`osThreadGetStackSpace`），检索日志 `OsMemFree|panic|assert|watchdog|reset`。
- 注意 `route_car_resources.c:171-181` 线程启动闸门 `s_state.gate_open` 非 `volatile`；当前在 `LOS_Start()` 前已置位，实际不会自旋，但若未来改为运行期打开，应加 `volatile`/同步原语。

## 6. 电机 PWM 与 OEN

### 6.1 历史根因与修复证据

- 旧 `exp_2/task4/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c:189-191` 对 TMR2/4/9 调用 `tmr_output_enable()`；`motor_verify_timer()`（197-208 行）读取 `tmr->brk_bit.oen`（结构体偏移 +0x44 bit15）并要求为 1。
- AT32 的 `BRK.OEN`/`tmr_output_enable()` 只适用于高级定时器 TMR1/TMR8；TMR2/4/9 为通用定时器，`+0x44` 回读 0，导致 `motor_init()` 必然返回 -1，电机/编码器 demo 都不建线程。历史实板会话 `20261208_160257_COM9` 记录：`[MOTOR] verify TMR2 NG: pr=3999 div=1 tmren=1 oen=0`（`openspec/changes/complete-task4-motor-encoder/evidence.md:17-26`）。
- 修复见 `exp_2/task4/runfix/motor_oen_fix.patch` 与 `RUN_FIX_REPORT.md`：
  - 删除 TMR2/4/9 的 `tmr_output_enable` 与 `brk_bit.oen` 读取/判断/日志；
  - 保留 PR/DIV/TMREN 检查；
  - 改查 CCTRL（+0x20）通道使能位：TMR2 `0x1111`、TMR4 `0x1100`、TMR9 `0x0011`；
  - `tmr_output_channel_config` 的 `oc_output_state=TRUE` 保留。
- 修复后实板会话 `20261208_161243_COM9` 出现 `cmd=100..500`、每步约 50 tick，但用户观察**四轮中三轮转、一轮停转**（`openspec/WORK_STATUS.md:102-105`、`complete-task4-motor-encoder/evidence.md:28-40`）；停转根因未定位，不能靠改软件参数掩盖，需逐轮查电源/驱动/接线/PWM/机械。

### 6.2 当前项目状态与实施检查

- 项目当前只有 01 基线补丁 0001/0002，**尚无 `0003-motor-oen-cctrx.patch` 与 `firmware/src/motion/` 驱动**；02 必须按 `project/openspec/changes/02-calibrate-wheel-motion/design.md:30-35` 落地并保留补丁记录。
- 固定引脚/重映射（`exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md:13-41`、`motor.c:37-46,124-148`）：
  - M1=TMR2 CH1/CH2 PA0/PA1；
  - M2=TMR2 CH3/CH4 PB10/PB11，需 `TMR2_MUX_10`；
  - M3=TMR4 CH3/CH4 PD14/PD15，需 `TMR4_MUX`；
  - M4=TMR9 CH1/CH2 PE5/PE6，需 `TMR9_MUX`；
  - 不要照搬教程 M1=TMR4、M3=TMR1/PE9/PE10（PE10 是 TMR1_CH2C 互补，且原理图未接电机）。
- 停止/极性语义：AM2857 真值表见 `PIN_MAPPING_AND_ALGORITHM.md:45-62`；当前课程驱动 `Motor_Stop(0)` 两路低 = 滑行；`Motor_Stop(1)` 两路高 = 刹车；`oc_idle_state=FALSE` 使未使能输出为低而非高。合同规定运行停车默认滑行、突发故障立即清零输出（`project/docs/contracts.md:109`）。需实板确认滑行/刹车差异和制动距离。
- 初始化为避免上电毛刺：`board_init.c:51-68,111-123` 在时钟配置后先把 8 个电机 GPIO 输出锁存器置低，再切成推挽输出；`main.c` 补丁在 `at32_board_init()` 前调用 `board_early_park()`（`0002-usart1-bidirectional.patch:237-250`）；随后 02 电机驱动再切 MUX/定时器。仍建议示波器观察上电、复位、烧录跳转瞬间八路引脚是否有短暂高/互补导通。
- 历史死区实现 `Motor_Command_To_Pulse` 把任意非零命令抬升 2000 脉冲（命令 1 → 2001 ≈50% 占空比，`motor.h:50-60`、`motor.c:74-89`）；02 设计明确改用实测 `pwm_start` 从 200 脉冲（5%）起步（02 design `design.md:60-63`）。禁止用旧 `Motor_Set_Pwm(1, ...)` 直接驱动小车，必须先架空/限流/单轮。
- PWM 频率假设：`motor.c:236-254` 按 APB1=120 MHz/2/4000 假设 15 kHz，也可能 TMRCLK=2×APB1 得 30 kHz；实板示波器实测并记录（`HARDWARE_REQUIREMENTS`/`lower-controller-project.md:421` 允许 15–30 kHz，但需记录）。
- 校验项：源码/反汇编不得出现 `tmr_output_enable` 称呼或 `brk_bit.oen`(+0x44) 读取；CCTRL 校验掩码必须为 `0x1111/0x1100/0x0011`；启动日志 `[MOTOR] verify ... NG` 不应出现；逐轮 RAW 测试确认 FL/FR/RL/RR↔M1..M4、`motor_sign`、`pwm_start`、500 ms 无计数保护。

## 7. 编码器

### 7.1 真实文件与历史缺陷

- 原理图映射与教程差异见 `exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md:74-93`：
  - M1：PA2/PA3，EXINT2（`EXINT2_IRQn`=8）；
  - M2：PB0/PB1，EXINT0（IRQ6）；
  - M3：PB13/PB12，EXINT13（`EXINT15_10_IRQn`=40）；
  - M4：PB9/PB8，EXINT9（`EXINT9_5_IRQn`=23）。
  - 教程把 M1/M2/M3 编号错位，M3 误用 PB14/PB15/EXINT14；旧适配不能照搬。
- `exp_2/task4/src-course/device/.../bsp_encoder/bsp_encoder.c` 已按原理图修正并在 40-45 行固定映射；56 行 `g_encoder_sign[4]` 全 +1 只是默认，未实测；编码器按 A 相双边沿 EXINT + ISR 读 B 相，`A==B ? +1 : -1`（64-81 行），每输出圈理论 `56×11×2=1232` counts（`bsp_encoder.h:31-34`、`PIN_MAPPING_ALGORITHM.md:125-136`）；教程 616/1232 口径矛盾需实测标定。
- 历史实板仅第二通道有明确响应：会话 `20261208_161632_COM9` 手转停轮出现 `raw=0,-239,0,0`、`rps_milli=0,-193,0,0`，其余通道多为 0（`openspec/WORK_STATUS.md:103-104`，`complete-task4-motor-encoder/evidence.md:42-51`）；不能声称四路编码器已验收。
- `encoder_read_and_clear()`（`bsp_encoder.c:163-173`）用 `LOS_IntLock/LOS_IntRestore` 只拷贝和清零四个 `int32_t`，锁很短，格式化/换算在锁外，符合要求；`int32_t` 在 100 kHz 响应上限下 1 s 也仅 100000，不会溢出（注释 47-56 行、`bsp_encoder.h:14-17`）。
- M2/M3 A/B 相接与原理图/教程差异会影响方向判断（`openspec/WORK_STATUS.md:111`）；`encoder_sign` 与 `motor_sign` 必须独立标定（02 design `design.md:39-41`）。

### 7.2 风险与检查项

- 只有 A 相双边沿进 EXINT，B 相在 ISR 内采样；高速时 B 可能在读前变化导致方向误判（`PIN_MAPPING_ALGORITHM.md:122`）。若实板高速方向错误/丢计数，应改 A/B 四倍频或定时器编码器模式；不要用软件补偿掩盖。
- `encoder_init()` 设置 GPIO 为 `GPIO_MODE_INPUT, GPIO_PULL_NONE`（`bsp_encoder.c:121-128`）；需确认编码器输出为推挽或板上有外部上拉，否则浮空噪声会误计数；同时检查 EXINT 边沿抖动/毛刺，必要时硬件 RC/软件滤波（但 ISR 内不可忙等）。
- 强向量要求见第 4 节；`bsp_encoder.c:88-110` 的强符号必须链接并核对 `.isr_vector`，否则 Default_Handler 挂死。
- 实板逐项验收：每轮手转正/反转看 `raw` 符号与计数连续性；每轮单独低 PWM 驱动看对应通道非零、其他通道噪声 ≤5 counts（`docs/proposals/lower-controller-project.md:416`）；每轮至少 5 圈实测 `counts_per_m`（误差 ≤10%，左右修正 ≤5%）；确认 1232 理论值、相序和 M2/M3 A/B 实际方向；记录 `encoder_sign`/`motor_sign`。

## 8. ADC 时序、共享 ADC 与采样

### 8.1 历史代码检查（真实位置）

- `exp_3/task6/src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/sensor_adc/sensor_adc.c`：
  - 6 行 `SENSOR_ADC_TIMEOUT 1000000`，44-51 行在寄存器完成标志上忙等 100 万次；没有超时时间戳、没有互斥锁、没有在触发前清 `ADC_CCE_FLAG`；
  - 25-34 行 `adc_calibration_init_status_get()`/`adc_calibration_status_get()` 是两个**无上限 while**；ADC 时钟/校准异常会卡死启动（若在 `APP_FEATURE_INIT` 阶段更无法恢复）；
  - ADC2 独立、12 位右对齐、单通道、非连续/非扫描、软件触发、28.5 周期采样（`REPORT.md:150-152`）。
- `exp_3/task6/src-course/.../demo/PM25/pm25.c:49-62`：`gpio_bits_reset(PC8)` → `dwt_delay_us(280)` → `sensor_adc_read(ADC_CHANNEL_6)` → `dwt_delay_us(23)` → `gpio_bits_set(PC8)` → `dwt_delay_us(9680)`；若 ADC 超时或线程被抢占/取消，PC8 可能长时间保持低（LED 常亮/时序失效）。`pm25_init` 中 PC8 配置 `GPIO_PULL_UP`（40 行）与输出模式混用，集成时可简化但需保持初始高电平（LED 灭）。
- `exp_3/task6/src-course/.../demo/gas/gas.c:16-44`：MQ-2 使用 PA4/ADC2_IN4（课程文档 `gas_get_data` 写 CH5 是复制错误，`REPORT.md:79-83` 已说明）；`gas_value` 是 ADC 比例百分比，不是 ppm。
- 历史实板：MQ-2 用户确认通过（`20261208_163551_COM9`，2%/3%），PM2.5 用户确认通过（`20261208_164049_COM9`，约 188–220），见 `openspec/WORK_STATUS.md:134-135`；光照满量程异常（96%→100% 遮挡无变化）、BME280 偶发 reset/异常温度未解决（`WORK_STATUS.md:136-146`），基础采样选 MQ-2/PM2.5，**不要复用光照/BME280 代码**。
- 课程文档/原理图引脚冲突：PA4–PA7 同时被画为 SPI1_CS/SCLK/MISO/MOSI 与 ADC2_IN4/5/6；`HARDWARE_REQUIREMENTS.md:52` 要求上板前确认底板走线，本实现不配置 SPI1；ADC 输入电压必须 ≤3.3 V（MQ-2 AOUT、PM2.5 VO 需实测/分压，`HARDWARE_REQUIREMENTS.md:53`）。

### 8.2 综合实现必须满足（对照 05 design）

`project/openspec/changes/05-sample-at-waypoints/design.md:39-55`：
- ADC2 启动只初始化一次；校准初始化和校准启动各设 20 ms 超时，超时标记 ADC 不可用并继续启动（不要像 task6 那样无界 while）。注意 `APP_FEATURE_INIT`/调度器启动前不能依赖 `osDelay`/tick（任务6 `REPORT.md:160` 已指出调度器前 `osDelay` 走空 `HalDelay` 不真正延时），应使用 DWT/周期计数或受控有界循环；DWT 在 `at32_board_init()` 的 `dwt_delay_init()` 已初始化，但需确认调用顺序。
- 每次转换在 `adc_mutex` 内：取锁（有超时）→ 选通道 → 清完成标志 → 软件触发 → 等待完成（上限 10 ms 或剩余 1000 ms 任务预算，等待期间中断开启）→ 读值 → 释放锁；所有超时/失败路径释放锁并返回内部哨兵 `0xFFFF`，串口字段映射 -1 与 `TIMEOUT/INVALID` 质量。
- PM2.5 时序使用 01 资源表分配的 TMR3（内部 1 MHz，无引脚复用）；280 µs 低脉冲、23 µs 后拉高、9680 µs 恢复等待；9680 µs 等待让出 CPU（如 `osDelay`/TMR3 等待），**不要把 9.68 ms 放入关中断或互斥锁内**；所有退出路径（超时、取消、采样失败、初始化失败）恢复 PC8 高电平；实板示波器量测低脉宽/恢复点/周期（验收目标 `lower-controller-project.md:421`：低 280 µs ±10%、23 µs ±10 µs、周期 10 ms ±0.5 ms）。
- 采样单点预算 1000 ms 覆盖两路；默认先 MQ-2 后 PM2.5；任一失败按策略继续或 STOP；结果写入 128 条容量、截断标志与 `SAMPLE_TIMEOUT/SAMPLE_INVALID/SAMPLE_CAPACITY` 映射按 05 design `design.md:52-78`。
- 共享 ADC 的互斥锁必须在 `route_car_resources.c` 创建并由 05 持有；`ROUTE_CAR_TEST_HOOKS` 仅测试构建开启，发布镜像必须无测试钩子符号（07 design `design.md:35`）。

## 9. Flash 布局、镜像与烧录

### 9.1 实际链接/镜像布局

- `exp_2/task2/附件/device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld`：
  - 文件名为 `AT32F403AxC_FLASH.ld`，注释却写 `AT32F403AxG`、`1000KByte FLASH, 96KByte RAM`（3-8 行）；`FLASH ORIGIN=0x08000000 LENGTH=1000K`、`RAM ORIGIN=0x20000000 LENGTH=96K`（32-36 行）；
  - `.isr_vector` 排在最前（42-47 行），Reset_Handler 入口 0x08000000+，`_estack=0x20018000`（25 行）；
  - `_flash_end` 在 `.data` LMA 前按 0x1000 对齐（162-166 行）；`__stack_limit = _estack - _Min_Heap_Size - _Min_Stack_Size - 0x1400`（209-210 行），`__heap_start = _end + _Min_Heap_Size`，`__heap_end = __stack_limit - _Min_Heap_Size`（212-214 行）；
  - 项目补丁 `0001` 追加 ASSERT 防止静态 RAM/堆/栈越界。
- 当前 01 产物（`project/evidence/build/foundation_check.json:1222-1229`）：`bin_bytes=156,692`（0x26414），`_flash_end=0x08026000`（155,648 B），按 1000 KiB 上限检查通过；无外部 Flash/分区表/OTA/持久化标定存储，标定与结果均在 RAM（合同 `docs/contracts.md:13,96`、02 design `design.md:26`：Flash 持久化非首版）。
- **容量门槛不一致**：`project/firmware/scripts/verify_foundation.py:35-36` 设为 `FLASH_LIMIT = 0x08000000 + 1000*1024`；而 `exp_3/task8/course_build/scripts/03_verify_firmware.py:28,352-354` 用 `FLASH_SIZE = 0x40000`（256 KiB）保守门禁，`docs/proposals/lower-controller-project.md:407` H3 也要求“完整型号确认前按 256 KiB 保守门槛”。当前 BIN 156,692 B 低于 256 KiB，但 02–07 加入运动/协议/采样/窗口后可能接近该门槛，建议综合构建脚本在型号未确认前同时按 ≤256 KiB 检查（或明确记录实测容量后调整），不要仅依赖 1000 KiB 门槛。
- 完整 MCU 型号、Flash 容量、选项字节、原固件回读备份均未确认：`openspec/WORK_STATUS.md:48,114,175`、`exp_2/task2/at32-template-check/README.md:13,43,58-60`、`LOCAL_PREPARATION.md:48-67`。原理图只写 AT32F403A-LQFP100；官方 ATmap 示例 `AT32F403AVGT7_1024K` 只是离线映射，不能当实物结论。

### 9.2 烧录/恢复风险与检查项

- 应用起始必须是 0x08000000，无 Bootloader 偏移；烧录前确认板载 `BOOT0/BOOT1` 与工具设置一致（课程手册称板上开关 `BOOT1`，厂商 PM0007 条件 `BOOT0=1, BOOT1=0, BTOPT=1`，未对照照片前不要随意拨跳线，`LOCAL_PREPARATION.md:49`）。
- 原生 ROM ISP 协议识别使用 115200 **8E1**，课程截图 ISP 软件为奇校验；不要把两者混用（`LOCAL_PREPARATION.md:59`）。应用运行串口是 115200 8N1（`docs/contracts.md:41`）。
- 没有可恢复原固件备份前，禁止执行擦除/解保护/改选项字节；`LOCAL_PREPARATION.md:63-67` 规定访问保护导致无法回读时应停止，禁止为备份执行 Access Unprotect/`--dfap`（可能擦除现有固件）。当前烧录门禁未满足。
- 烧录用 VDD 档，运行切回 GND 档并复位（`project/README.md:15`、`docs/acceptance.md:21`）；烧录软件/HiBurn/Artery ISP 与窗口/监视器不能同时占用 COM。
- 实板观测：芯片印字/完整料号、设备 ID、FlashSize、RAMSize、选项字节/保护位；原固件只读回读哈希；烧录后启动首行、向量表/初始 SP（应为 0x20018000）、`_flash_end`/BIN 大小与 256 KiB 门槛；若出现 `Default_Handler` 挂死/反复复位，检查是否选错镜像/向量/堆边界。

## 10. RTOS 生命周期与任务 8 回收缺陷

- 历史证据：`task8_msgq` 实板功能跑通（3 发送者、2 接收者、消息 0..12、队列 count/space、`osMessageQueueDelete, status: 0`、`message-queue demo done.`）后立刻出现 `[ERR][IdleCore000]OsMemFree check error!`（`openspec/WORK_STATUS.md:167-168`、`openspec/changes/complete-task8-kernel-routines/design.md:59-84`）。根因未定位；可能涉及线程退出/删除或队列删除后的堆元数据，不能仅以“删除返回 0”判定回收正常。
- 01 设计规避策略（`project/openspec/changes/01.../design.md:41,112`、`project/firmware/src/platform/README.md:52-64`）：
  - 四个线程、五个队列、四个互斥锁在 `route_car_resources_init()` 启动时一次创建并持有到复位；
  - 线程使用静态 `stack_mem`（`route_car_resources.c:10-14,214-228`），队列由内核在启动时从堆分配（约 3332 B），运行期不再创建/删除/终止；
  - 失败路径 `route_car_failed_thread_loop()` 无限循环并持续停车/LED 故障（`route_car_resources.c:145-156`），线程入口不返回。
- 02–07 必须遵守：所有线程入口 `for(;;)`；禁止 `osThreadTerminate`、`osMessageQueueDelete`、`osMutexDelete`；协议/采样/任务模块不得在运行期动态分配；如果初始化失败保持停车并在启动记录失败位（`route_car_resources_failed_mask()`）。
- 另注意 `route_car_thread_entry` 等待闸门 `while (!s_state.gate_open)`（`route_car_resources.c:171-181`）依赖 `osDelay` 重新读取；当前在 `LOS_Start()` 前已由 `route_car_resources_start()` 置位（`route_car_main.c:68-71`），实际不存在运行期竞态，但不要改造成运行期从另一线程延迟打开而无内存屏障/volatile。
- 实板观测：失败注入（资源创建失败、模块初始化失败）时停车/LED 故障/不启动线程；连续运行/复位 10 次记录堆快照、线程栈余量、句柄不变；日志搜索 `OsMemFree|panic|assert|watchdog|reset`。

## 11. 对实现阶段的建议检查顺序（只读审查输出）

1. **启动与串口**：在 `route_uart_board_init()` 补 `usart_reset`/完整标志清理/NVIC pending 清除；确认 USART1 强向量与优先级；用电池供电+拔 USB 量测 PA10 电平与 RX 错误计数；验证长日志/协议混合负载下 `max_control_interval_us`。
2. **向量与堆**：02 加入编码器后立即用 `verify_foundation.py` 检查四路 EXINT 强向量实际 `.isr_vector` 目标；每次新增静态模块后重看 `foundation_check.json` 的 `heap_start/heap_bytes`、`static_bytes`、`bin_bytes`（≤256 KiB 保守门槛），并检查无 0x32000 常量。
3. **电机/编码器台架**：先确认 0003 补丁与 CCTRL 校验，再架空逐轮手转编码器、低 PWM（200 起步）逐轮驱动；确认四轮映射/方向/停转根因/1232 counts/rev/PWM 频率/死区；四轮通过前不得落地。
4. **采样**：先验证 ADC2 校准超时与共享锁释放，再示波器量 PC8 280/23/9680 µs 和 10 ms 周期；模拟超时/取消确认 PC8 回高；确认 MQ-2/PM2.5 供电与输入 ≤3.3 V、PA4–PA7 不与 SPI1 冲突。
5. **烧录与 UI**：确认完整型号/容量/备份门禁后再烧录；UI 两阶段打开、占用提示、退出释放、空 token 复位重传、ACK 丢失/断线重连均在 mock 与实板测试后再声明完成；串口日志分析走 Agent Log CLI，不直接抢占 COM。

## 12. 本次审查未覆盖/未验证项

- 未读取 `SUDO_PASSCODE`，未执行任何 SSH；未打开串口、未烧录、未复位、未量测电压/波形、未运行电机/传感器。
- 初次审查时未重新运行构建/主机测试；引用的 01 构建/内存数值来自仓库现有 `project/evidence/build/` 文件；02–07 代码在初次审查时尚未出现，相关检查需在实现落地后重跑。
- 未验证完整 MCU 料号/Flash 容量/选项字节/原固件备份；未验证 CH340 DTR/RTS 实际接线与 Windows 驱动行为；这些是烧录与 UI 实板验收的阻塞项。

## 13. 基础平台修补状态（2026-12-22 更新）

按父代理分配，仅独立修改授权文件，未改 `uart1_port.*`、未改其它测试脚本、未碰 UART 相关 stub 行：

1. **线程启动门与失败停车（`project/firmware/src/platform/route_car_resources.c/.h`）**
   - 将 `initialized / failed / gate_open / failed_mask` 改为 `volatile`，避免线程轮询启动闸门/失败标志时被编译器缓存；闸门打开后再检查一次 `failed`，失败直接进入安全停车循环。
   - `route_car_resources_abort()` 后可被运动线程在下一周期观察到：`route_car_motion_thread_loop()` 在 `failed` 时不再调用 `route_car_motion_step()`，改为持续 `board_park_motors()` + LED 故障节拍；线程体意外返回后的兜底循环在失败时也执行停车。
   - 修正延时误积累：运动线程在 `osDelayUntil(next)` 前比较 `now - next`，若周期已超时则重置 `next = now + period`，避免长周期/抢占后按旧 `next += period` 连续补跑多个周期造成突发控制步。
2. **静态资源表与所有权/冲突表（`route_car_resources.c/.h/.json`、`project/firmware/scripts/route_car_resources.py`）**
   - `route_car_hw_owner_t` 增加 `priority` 与 `status` 字段；四路 EXINT 条目补充 `NVIC priority 1`、共享线说明（`EXINT9_5` 5–9 线、`EXINT15_10` 10–15 线）、`init_owner=encoder`，状态标为 `static_strong_vector_hw_unverified`（JSON 同时 `hardware_verified=false`），**不表示实板通过**；USART1 标 `priority=2`，SysTick `kernel`，TMR3 说明优先级低于编码器。
   - 修正 `route_car_resources.py` 基线资源表中 5 个队列错误标记为 `static_storage=True` 的问题（LiteOS-M 队列数据在启动时由堆分配，实际应为 `false`，与源码 JSON 一致）。
   - 未在本次修改中把 EXINT 状态写成 `implemented`，因此即使当前 01 基线 ELF 仍是弱默认向量，`verify_foundation.py` 的“资源表不得把弱向量虚称为已实现”检查也不会被误触发；后续接入 `motion/encoder.c` 强向量并重新构建后仍需用 ELF `.isr_vector` 实测/静态验证确认。
3. **文档注释（`project/firmware/src/platform/board_init.h`）**
   - 修正 `board_early_park()`/`board_init()` 注释与实际行为不一致（早停函数只开时钟+八路电机低电平；PC1 初始化、复位标识快照与待机模式在 `board_init()`）；`board_init.c` 未发现需要改动的真实逻辑 bug。
4. **测试与运行证据**
   - `project/tests/foundation/test_resources.c` 增加/加强：EXINT 所有权/优先级/静态未硬件验证状态断言；启动闸门关闭时线程仅等待不执行运动步、显式 `start()` 后才推进；超时 35 tick 后首目标重同步为 `145`（而非 `110/120/130/140` 连续补跑）；运行期 `abort()` 后运动线程停止调用步进并停车/LED 故障。
   - 运行命令（WSL Ubuntu，gcc 13.3.0）：
     `cd project/tests/foundation && bash run_tests.sh`
     结果：`ALL FOUNDATION HOST TESTS PASSED`。其中 `test_resources` 全部通过（含 `table_and_budget`、`gate_waits_for_start`、`motion_overrun_resync`、`runtime_abort_parks`、13 个创建失败注入）；`test_uart_port` 7 项、`test_startup` 全部、`test_heap_link` 通过。
   - 静态资源表 Python 校验：`baseline_validate_pass True`、`source_validate_pass True`；基线队列 `static_storage=false`；JSON EXINT 状态/优先级/`hardware_verified=false` 均按上述生效。
   - 以上仅为**主机静态/桩测试证据**，不构成实板、电机、编码器、ADC、Flash 烧录或 USB DTR/RTS 通过结论；硬件观测项仍按第 1–12 节执行。父代理负责的 `usart_reset` 修补、Flash 0x0803F000 末 2 页/252 KiB 门槛、UI DTR/RTS 开端口与其余模块由各自负责方验证。
