# 实验 3 任务 8：智能小车底盘核心调度能力实现

本文保存初次构建与静态核验记录。后续实板观察、版本选择和待处理问题见 [固件说明](firmware/README.md) 与 [OpenSpec 总览](../../openspec/WORK_STATUS.md)。

> 范围：互斥锁、通用等待、线程管理、消息队列、信号量，以及一个把五者组合起来的底盘调度示例。
> 本交付为**主机侧编译与静态核验**：未连接开发板、未烧录、未复位、未读写串口、未驱动电机或 LED。

## 1. 结论

在独立的 `~/ohos-task8-course` 工作树中，以课程 `vendor/device` 为基础，编译出 6 个固件变体；每个变体都单独链接一个示例静态库：

| 固件 | 示例 | BIN 大小 | BIN SHA-256 | 静态检查 |
| --- | --- | ---: | --- | ---: |
| `task8_delay.bin` | 通用等待（osDelay / osDelayUntil） | 148,564 | `b3529302ba7b7e5beee723d8f4063aa36d769c65b507b485e611cc5331bf3bbb` | 21/21 |
| `task8_thread.bin` | 线程管理 | 151,188 | `f2c5c872ce11c2cd87345a771a8c51fa6c6a297358b1196fe763672516d45425` | 21/21 |
| `task8_mutex.bin` | 互斥锁 | 149,836 | `857b35391a95a3089abe211d12fd3c720e6f1effc85fc3d4269a31d54ee532f7` | 21/21 |
| `task8_msgq.bin` | 消息队列 | 150,372 | `e6069e5bd6b71bb810b66a1cc709d63b0e6c63f6d12e4461c9b372f65ba90d95` | 21/21 |
| `task8_semaphore.bin` | 信号量 | 150,892 | `33d459bc701b6575d16e8c758033150dfaf538c716819e75c0fa1fa7e2442c53` | 21/21 |
| `task8_chassis.bin` | 五能力综合底盘调度 | 152,908 | `1a218e37cb91e92debc69a9036bd717b9f7797ae5088196a7207d2f7efe2b97c` | 21/21 |

- 构建：6/6 退出码 `0`；编译器 error 0、warning 0；6 个 BIN 的 SHA-256 互不相同。
- 静态核验：**126/126 通过**（每变体 21 项），机器可读汇总见 [`logs/task8.check.json`](logs/task8.check.json)，表格见 [`logs/TASK8_CHECK_SUMMARY.txt`](logs/TASK8_CHECK_SUMMARY.txt)。
- 串口：USART1，PA9 发送 / PA10 保持输入且接收器关闭，115200 8N1，无流控；预期输出见 [`SERIAL_EXPECTED.md`](SERIAL_EXPECTED.md)。
- 堆：仅一行修复，`LOSCFG_SYS_HEAP_SIZE` 改为链接边界差值；每个 BIN 的堆终点都在 `__heap_end` 内。
- 未验证：实板运行、真实波特率误差、CH340 链路、任务时序和电机/外设动作；这些都不在本次范围内。

## 2. 输入来源与隔离边界

### 2.1 课程基础

只使用任务二交付的课程支持包：

- `exp_2/task2/附件/vendor`：603 个文件，18,033,027 字节，树 SHA-256 `91334e6e2ed9b7783510587b7d138e8145a15362949fe9a442481b6bedc1fc26`
- `exp_2/task2/附件/device`：195 个文件，2,815,451 字节，树 SHA-256 `75db475f8b86c8eba0c558ec31ced42bbc417dcafc59f339c75cb7d087447d54`

树 SHA-256 的计算方式为：按相对路径排序，依次哈希相对路径、`\0`、文件内容、`\0`。

### 2.2 独立工作树

```text
/home/chest/ohos-task8-course
```

创建方式：

1. 从 `~/ohos` 复制已配置源码，但排除 `out/`、`.repo/`、`vendor/`、`device/`；
2. 安装课程附件中的 `vendor/`、`device/`；
3. 所有生成物只写入 `~/ohos-task8-course/out/`；
4. 后续只在该树内应用补丁和安装任务 8 示例源码。

`~/ohos`、`exp_2/task2/附件`、`exp_2/task3`、`~/ohos-task3-*`、`~/ohos-task4-*` 均只读使用，未写入。安装后的 `vendor` 为 616 个文件（603 个课程文件 + 任务 8 示例/BUILD），`device` 为 195 个文件（其中 3 个课程文件被补丁修改）。共享串口补丁 0002 还带有 `led_demo/main.c` 的日志行修改；由于任务 8 不链接 LED，准备脚本在应用补丁后从原附件恢复了该文件，最终哈希为 `16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1`，课程 LED 源码保持原样。

### 2.3 原文件哈希（打补丁前）

| 文件 | 原 SHA-256 |
| --- | --- |
| `device/.../liteos_m/include/target_config.h` | `a4e5e193bf2cad8b10ba3a8194c268c9b6300253db43d7b1e1709b467408ad0c` |
| `device/.../liteos_m/include/at32f403a_407_board.h` | `554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5` |
| `device/.../liteos_m/src/at32f403a_407_board.c` | `c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948` |
| `vendor/.../HIHOPE-HH-SLHSP104/BUILD.gn` | `9567b6b94e5f9ccbe4158542302fafe40490ca1f147f265b74cd79a971f3e7bc` |
| `vendor/.../HIHOPE-HH-SLHSP104/demo/BUILD.gn` | `f07361d7cdff0efa304a106ef93ef3ed1d4c2bb024db6beb0180169036720a97` |

### 2.4 打补丁后哈希

| 文件 | 最终 SHA-256 |
| --- | --- |
| `target_config.h` | `3de5c9765b079c838d699e962dd3fc355f7632067fd4231b2dedf085f24baa3a` |
| `at32f403a_407_board.h` | `357baf7079da69907100d9c9afe744d25b6a05cc5f00856b7952f66c2c0d14a1` |
| `at32f403a_407_board.c` | `3efd468e70ef3b1183b6becf1bcbe00df995c84abeb49737b546d05499294318` |
| `vendor/.../BUILD.gn` | `1bb1a370a928ad00807a52a0c501aaaa3afa1cbd0cbdf89a76c5c93e128061b5` |
| `vendor/.../demo/BUILD.gn` | `9f639ff374e767e9e5877e25d293c7d267cd07e62ead2fcb1c8617899f8e5513` |

`at32f403a_407_board.h` 与 `at32f403a_407_board.c` 的最终哈希与任务三串口版
`~/ohos-task3-serial-v2` 对应文件**逐字节一致**，即串口路径与任务三串口版对齐。

## 3. 逐项实现

源码位于 [`src/vendor/hihope/HIHOPE-HH-SLHSP104/demo`](src/vendor/hihope/HIHOPE-HH-SLHSP104/demo)，
设备侧最终源码位于 [`src/device`](src/device)，补丁位于 [`course_build/patches`](course_build/patches)。
五份指导 DOCX 的 XML 已用 `python-docx` 解包读取，下面的实现对应各文档表格/段落中的完整示例代码；
设备侧改动以补丁文件应用，示例源码按文件安装后参与构建。

| 指导文档 | 源文件 | 主要 API | 实现要点 |
| --- | --- | --- | --- |
| `03.OpenHarmony内核管理之通用等待功能.docx` | `task8_delay.c` | `osKernelGetTickFreq`、`osKernelGetTickCount`、`osDelay`、`osDelayUntil` | 打印 tick 频率/当前 tick；用 `osKernelGetTickFreq()` 换算 1 秒；分别演示相对延时和绝对 tick 等待，并打印状态与耗用 tick。 |
| `04.OpenHarmony内核管理之线程管理.docx` | `task8_thread.c` | `osThreadNew/GetId/GetName/GetState/GetPriority/GetStackSize/GetStackSpace/GetCount/Suspend/Resume/SetPriority/Yield/Terminate` | 控制器创建命名 worker；打印状态、优先级、栈大小/余量、活跃线程数；演示挂起/恢复、改优先级、让出、终止。 |
| `02.OpenHarmony内核管理之互斥锁.docx` | `task8_mutex.c` | `osMutexNew/Acquire/Release/GetOwner/Delete` | 3 个线程在互斥锁保护下递增共享计数并打印奇偶；主线程取得锁后打印 owner，在持锁状态下终止 worker，再释放/删除，避免删除时仍有 worker 处于临界区。 |
| `05.OpenHarmony内核管理之消息队列.docx` | `task8_msgq.c` | `osMessageQueueNew/Put/Get/GetCapacity/GetMsgSize/GetCount/GetSpace/Delete` | 3 个发送者、2 个接收者、容量 3 的队列；消息含发送者线程 ID 与计数；打印容量、消息大小、当前数量、剩余空间；结束后终止线程并删除队列。 |
| `06.OpenHarmony内核管理之信号量.docx` | `task8_semaphore.c` | `osSemaphoreNew/Acquire/Release/GetCount/Delete` | 7 个工人、4 个机器令牌；工人取得令牌后打印 GOT/剩余令牌，使用 800 ms 后 RETURN/释放；任意时刻最多 4 个工人持有令牌。 |
| 任务标题“底盘系统核心调度” | `task8_chassis.c` | 上述五类 API 组合 | 命令队列 + 2 个驱动槽信号量 + 底盘状态互斥锁 + 250 ms `osDelayUntil` 节奏 + 生产者/2 工人/监控线程；输出执行序号、速度、里程、航向、队列/槽位统计。 |

### 3.1 与文档示例的必要适配

1. **构建位置不同**：DOCX 中的 `applications/sample/wifi-iot/app/*_demo` 是 Hi3861 课程工程路径；
   本板是 AT32 产品，等价的构建槽位是 `vendor/hihope/HIHOPE-HH-SLHSP104/demo/`，与任务三
   `led_demo` 的构建方式一致。示例源码、静态库和 `APP_FEATURE_INIT` 语义不变。
2. **tick 频率不同**：文档按 Hi3861 的 100 ticks/s 写 `osDelay(100) ≈ 1 s`；本板 `target_config.h` 为
   `LOSCFG_BASE_CORE_TICK_PER_SECOND=1000`。所有等待都经 `Task8MsToTicks()` 按
   `osKernelGetTickFreq()` 换算，避免把 100 ms 当成 1 秒。
3. **线程名生命周期**：信号量示例文档用 `malloc()` 复制线程名且不释放；本实现改用静态
   `g_worker_names[7][16]` 表，线程名在整个运行期有效，不泄漏堆块。
4. **安全清理**：互斥锁示例在删除锁前先由主线程取得锁并终止 worker；消息队列/信号量示例先终止阻塞线程再删除对象；所有创建/获取/删除都检查返回值并打印状态。
5. **owner 为空**：`osMutexGetOwner()` 可能在工作线程都在延时的时候返回 `NULL`；本实现先让主线程取得锁，再打印 owner，因此正常输出为 `rtosv2_mutex_main`，不会对空指针调用 `osThreadGetName()`。
6. **时间语义**：`osDelay`/`osMutexAcquire` 的超时参数单位是 tick；本实现统一用 `Task8MsToTicks()` 或明确的 tick 值，串口预期文档按 1000 Hz 说明。
7. **不驱动外设**：`task8_chassis.c` 只更新软件状态（速度/里程/航向），不写电机 GPIO/PWM；任务三的 LED 示例源码保留在树中但未链接。

指导文档中明确标注“暂未实现”的 `osMutexGetName`、`osMessageQueueGetName`、
`osMessageQueueReset`、`osSemaphoreGetName`、`osThreadDetach`、`osThreadJoin` 未被调用；
本实现只使用该内核已提供的 API。

### 3.2 为什么每个示例是独立 BIN

`vendor/.../demo/BUILD.gn` 把 6 个示例都编译成静态库；产品 `BUILD.gn` 通过 GN 参数
`task8_demo` 选择其中一个，使用 `--whole-archive` 只链接该库。因此同一个隔离树、同一套内核/设备代码可以产出 6 个互斥的 BIN，而不会让 6 个 `APP_FEATURE_INIT` 同时运行：

```text
--gn-args task8_demo="task8_delay"
--gn-args task8_demo="task8_thread"
--gn-args task8_demo="task8_mutex"
--gn-args task8_demo="task8_msgq"
--gn-args task8_demo="task8_semaphore"
--gn-args task8_demo="task8_chassis"   # 默认
```

## 4. 串口：USART1 PA9/PA10，115200

### 4.1 配置

| 项目 | 值 |
| --- | --- |
| 外设 | USART1 |
| TX | PA9，复用推挽，默认映射（无 remap） |
| RX | PA10，保持复位后的输入状态；**接收器关闭**，不配置为 MUX |
| 波特率 | 115200（8 数据位、1 停止位、无校验、无流控） |
| 发送 | 轮询 `USART_TDBE_FLAG`，`usart_data_transmit`；不使用 DMA |
| 初始化 | `usart_reset` → GPIOA/PA9 → `usart_init(115200,8N1)` → 发送使能、接收关闭 → `usart_enable` |

任务三串口版采用同样的 TX-only 方案；本任务应用了相同的 `0002`/`0003` 补丁，最终
`at32f403a_407_board.h`、`.c` 的 SHA-256 与任务三串口版一致。

### 4.2 静态证据

以 `task8_delay.elf` 为例（其余变体由同一设备代码编译，检查同样通过）：

`uart_print_init` 反汇编关键片段（完整内容见 [`logs/task8_delay.disassembly.txt`](logs/task8_delay.disassembly.txt)）：

```text
800c512: ldr r0, [pc]        ; 0x40013800  USART1
800c514: bl  usart_reset
800c51e: ldr r3, [pc]        ; GPIO 参数
800c520: ldr r0, [pc]        ; 0x40010800  GPIOA
800c522: mov.w r2, #512      ; 0x200 = PA9
800c52c: bl  gpio_init
800c536: mov r1, r4          ; baudrate = 115200
800c538: bl  usart_init
800c53c: movs r1, #0         ; no flow control
800c540: bl  usart_hardware_flow_control_set
800c546: movs r1, #0         ; no parity
800c548: bl  usart_parity_selection_config
800c54e: movs r1, #1         ; TX enable
800c550: bl  usart_transmitter_enable
800c556: movs r1, #0         ; RX disable
800c558: bl  usart_receiver_enable
800c55e: movs r1, #1
800c560: bl  usart_enable
```

同一反汇编还给出：

- `uart_print_init` 中只调用一次 `gpio_init`，参数掩码为 `0x200`（仅 PA9）；
- 没有 `gpio_pin_remap_config`，没有 `dma_*`，没有 USART2 基地址 `0x40004400`；
- `Usart1_send_byte` 调用 `usart_flag_get` 和 `usart_data_transmit`；
- `fputc` 调用 `Usart1_send_byte`；
- `main` 中 `mov.w r0, #115200` 后调用 `uart_print_init`。

```text
800c892: mov.w r0, #115200   ; 0x1c200
800c896: bl  uart_print_init
```

因此串口路径是：`printf → fputc → Usart1_send_byte → USART1 TDBE/DR`（PA9）。

### 4.3 输出预期

每个示例的完整预期序列、动态字段范围与注意事项见 [`SERIAL_EXPECTED.md`](SERIAL_EXPECTED.md)。六个示例都以：

```text
[TASK8] <demo-name> demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
```

开头。`<demo-name>` 分别为 `general-wait`、`thread-management`、`mutex`、
`message-queue`、`semaphore`、`chassis-scheduler`。

## 5. 单行堆边界修复

### 5.1 修复内容

补丁：[`course_build/patches/0001-heap-size-from-linker.patch`](course_build/patches/0001-heap-size-from-linker.patch)

```diff
-#define LOSCFG_SYS_HEAP_SIZE                                200*1024
+#define LOSCFG_SYS_HEAP_SIZE                                ((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))
```

只有这一行改动；课程附件、`~/ohos`、其他任务树和已有产物均未修改。

### 5.2 为什么必须修

修复前固定 `200*1024 = 0x32000`，从本任务的 `__heap_start`（约 `0x200018f0`）起算，堆终点会到
`0x200338f0` 左右：

- 越过链接的 `__heap_end = 0x20016000`；
- 越过 96 KiB RAM 顶端 `0x20018000`；
- `OsMemSystemInit` 会把内存池末尾节点写到 RAM 外。

修复后堆大小完全由链接器边界决定：

| 变体 | `__heap_start` | `__heap_end` | 堆大小 | 池终点检查 |
| --- | --- | --- | ---: | --- |
| `task8_delay` | `0x200018f0` | `0x20016000` | `0x14710` (83,728) | ≤ `__heap_end` |
| `task8_thread` | `0x200018f8` | `0x20016000` | `0x14708` | ≤ `__heap_end` |
| `task8_mutex` | `0x200018f8` | `0x20016000` | `0x14708` | ≤ `__heap_end` |
| `task8_msgq` | `0x200018f8` | `0x20016000` | `0x14708` | ≤ `__heap_end` |
| `task8_semaphore` | `0x20001988` | `0x20016000` | `0x14678` | ≤ `__heap_end` |
| `task8_chassis` | `0x20001928` | `0x20016000` | `0x146d8` | ≤ `__heap_end` |

### 5.3 反汇编证据

`OsMemSystemInit`（`task8_delay`，`0x08007bb8`）现在直接加载两个链接符号并相减：

```text
8007bba: ldr r0, [pc]   ; 0x200018f0  __heap_start
8007bbc: ldr r2, [pc]   ; 0x20016000  __heap_end
8007bc2: subs r2, r2, r0 ; size = 0x14710
8007bc6: mov r1, r2
8007bcc: bl  LOS_MemInit ; pool=0x200018f0, size=0x14710
...
8007bec: .word 0x200018f0
8007bf0: .word 0x20016000
```

反汇编中没有 `0x32000`/`204800` 常量。每个变体的 `heap_end - heap_start == __heap_lenth`，
且 `heap_end <= __stack_limit (0x20016400) <= __stack_end (0x20018000)`，见各
`logs/task8_*.check.json` 的 `heap` 字段。

## 6. 编译

### 6.1 环境

| 项目 | 值 |
| --- | --- |
| 主机 | WSL2 Ubuntu，`Linux 6.6.87.2-microsoft-standard-WSL2 x86_64` |
| Python | 3.10.20（Conda `jetson`） |
| ARM GCC | `arm-none-eabi-gcc 10.3.1 20210824`（GNU Arm Embedded 10.3-2021.10） |
| 基础源码 | `~/ohos`（只读） |
| 课程产品 | `HIHOPE-HH-SLHSP104`，board `hihope/slhsp104`，SoC `artery/at32f4xx`，LiteOS-M |
| 隔离树 | `/home/chest/ohos-task8-course`，约 6.4 GB |
| 构建缓存 | `CCACHE_DISABLE=1`；`--ccache` 仅为兼容参数，日志中命中/未命中均为 0 |

### 6.2 命令

```bash
cd /home/chest/ohos-task8-course

export PATH="$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1

python build.py \
  --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name HIHOPE-HH-SLHSP104 \
  --ccache --no-prebuilt-sdk \
  --gn-args 'task8_demo="task8_chassis"'
```

实际自动化脚本会为每个变体替换 `--gn-args` 的值，见
[`course_build/scripts/02_build_variant.sh`](course_build/scripts/02_build_variant.sh)。

### 6.3 结果

- 6 个变体均输出 `HIHOPE-HH-SLHSP104 build success`，`BUILD_EXIT_CODE=0`。
- 编译器诊断：`error:` 0、`warning:` 0（逐变体统计见 `logs/TASK8_CHECK_SUMMARY.txt` 的 `cc_warn`/`cc_err` 列）。
- 首次全量构建约 18 秒；之后切换 `task8_demo` 的增量构建约 3–4 秒。
- 构建系统非阻断提示：`target_cpu` 使用默认 `arm`、一个产品特性参数在 `declare_args()` 中未声明、若干依赖校验提示；均未影响产物。
- 每个变体的完整日志：`logs/task8_<demo>.build.log`。
- 链接产物路径：`out/slhsp104/HIHOPE-HH-SLHSP104/bin/HIHOPE-HH-SLHSP104.{bin,hex}`、`unstripped/bin/HIHOPE-HH-SLHSP104`。

## 7. 静态核验

### 7.1 总览

每个变体 21 项检查，6 个变体共 **126 项全部通过**。检查类别：

1. **镜像/向量表**：`.isr_vector` 位于 `0x08000000`；初始 MSP=`0x20018000`；复位向量指向 Thumb `Reset_Handler`；镜像不超过 256 KiB Flash。
2. **串口源码/反汇编**：PA9/PA10/USART1/115200 宏；TX-only GPIO；无 remap；无 USART2/DMA；`uart_print_init` 的 USART1/GPIOA 基地址、PA9 掩码、TX enable、RX disable；`main` 传入 115200；`fputc→Usart1_send_byte`。
3. **堆边界**：`__heap_start/__heap_end/__heap_lenth/__stack_limit/__stack_end`；大小关系；无旧 200 KiB 常量；`LOS_MemInit` 调用。
4. **示例符号/调用**：入口函数、示例主函数/工作函数、所需 CMSIS API 调用；通过 `objdump --disassemble=` 检查调用点。
5. **字符串/隔离**：每个 BIN 含本示例横幅和关键日志字符串，不含其他示例的日志前缀，证明只链接了选中的示例库。
6. **源码可追溯**：安装到树中的示例源码含 `task8_common.h`、`APP_FEATURE_INIT`、示例主函数定义。

### 7.2 逐变体地址

| 变体 | BIN 大小 | 堆起点 / 大小 | 入口函数 | 示例主函数 |
| --- | ---: | --- | --- | --- |
| `task8_delay` | 148,564 | `0x200018f0` / `0x14710` | `DelayTestTask` @ `0x08002358` | `rtosv2_delay_main` @ `0x08002278` |
| `task8_thread` | 151,188 | `0x200018f8` / `0x14708` | `ThreadTestTask` @ `0x08002630` | `rtosv2_thread_main` @ `0x08002454` |
| `task8_mutex` | 149,836 | `0x200018f8` / `0x14708` | `MutexTestTask` @ `0x0800264c` | `rtosv2_mutex_main` @ `0x080024c4` |
| `task8_msgq` | 150,372 | `0x200018f8` / `0x14708` | `MessageTestTask` @ `0x08002738` | `rtosv2_msgq_main` @ `0x08002564` |
| `task8_semaphore` | 150,892 | `0x20001988` / `0x14678` | `SempTestTask` @ `0x08002674` | `rtosv2_semp_main` @ `0x080024fc` |
| `task8_chassis` | 152,908 | `0x20001928` / `0x146d8` | `ChassisTestTask` @ `0x08002b3c` | `rtosv2_chassis_main` @ `0x080028c0` |

### 7.3 关键 API 调用证据

| 变体 | 反汇编中确认的调用（节选） |
| --- | --- |
| `task8_delay` | `osKernelGetTickFreq`、`osKernelGetTickCount`、`osDelay`、`osDelayUntil` |
| `task8_thread` | `osThreadNew/GetId/GetState/GetPriority/GetStackSize/GetStackSpace/GetCount/Suspend/Resume/SetPriority/Yield/Terminate`；`Task8ThreadName → osThreadGetName` |
| `task8_mutex` | `osMutexNew/Acquire/Release/GetOwner/Delete`；`number_thread` 中 acquire/release；`newThread → osThreadNew` |
| `task8_msgq` | `osMessageQueueNew/Put/Get/GetCapacity/GetMsgSize/GetCount/GetSpace/Delete`；`sender_thread` 中 Put、`receiver_thread` 中 Get |
| `task8_semaphore` | `osSemaphoreNew/Acquire/Release/GetCount/Delete`；`worker_thread` 中 acquire/release |
| `task8_chassis` | `osMessageQueueNew/Get/Put/Delete`、`osSemaphoreNew/Acquire/Release/Delete`、`osMutexNew/Acquire/Release/Delete`、`osThreadNew/Terminate/GetCount`、`osDelay`、`osDelayUntil` |

每个变体的完整符号表/反汇编/大小：

```text
logs/task8_<demo>.symbols.txt
logs/task8_<demo>.disassembly.txt
logs/task8_<demo>.size.txt
logs/task8_<demo>.header.txt
logs/task8_<demo>.check.json
logs/task8_<demo>.verify.log
```

### 7.4 重要边界

这些检查证明的是“主机侧链接结果包含预期代码和串口配置”，**不证明实板运行行为**：

- 没有测量 USART1 实际电平、波特率误差、CH340 链路；
- 没有测量任务切换、tick 漂移、串口输出节奏；
- 没有验证 `osMutexGetOwner`/`osSemaphoreGetCount` 等运行时返回值一定落在预期范围；
- 没有驱动电机、编码器、LED 或其他外设。

## 8. 交付清单

```text
exp_3/task8/
├── README.md                       # 本报告
├── SERIAL_EXPECTED.md              # 六个示例的串口输出预期
├── SHA256SUMS                      # 所有交付文件的 SHA-256
├── firmware/
│   ├── task8_delay.bin / .elf / .hex / .sha256
│   ├── task8_thread.bin / .elf / .hex / .sha256
│   ├── task8_mutex.bin / .elf / .hex / .sha256
│   ├── task8_msgq.bin / .elf / .hex / .sha256
│   ├── task8_semaphore.bin / .elf / .hex / .sha256
│   ├── task8_chassis.bin / .elf / .hex / .sha256
│   └── README.md
├── logs/
│   ├── 01_prepare_tree.log
│   ├── task8_<demo>.build.log
│   ├── task8_<demo>.verify.log
│   ├── task8_<demo>.check.json
│   ├── task8_<demo>.symbols.txt
│   ├── task8_<demo>.disassembly.txt
│   ├── task8_<demo>.size.txt
│   ├── task8_<demo>.header.txt
│   ├── task8.check.json           # 六变体汇总
│   ├── TASK8_CHECK_SUMMARY.txt    # 人读汇总
│   └── MANIFEST.json
├── src/
│   ├── device/...                 # 最终 patch 后的 3 个设备文件
│   └── vendor/.../demo/task8_*    # 示例源码与 BUILD.gn
└── course_build/
    ├── README.md
    ├── patches/                   # 0001 堆修复、0002/0003 串口补丁
    └── scripts/                   # 建树、构建、核验、打包脚本
```

`firmware/*.elf` 为未剥离 ELF，便于复核符号；`*.hex` 与 `*.bin` 是同一镜像的不同格式。
`*.sha256` 每行是 BIN 的摘要；顶层 `SHA256SUMS` 覆盖全部交付文件。

## 9. 复现步骤

前置条件：WSL Ubuntu 中已有可用的 `~/ohos`、`~/ohos-tools`、Conda `jetson`，且
`exp_2/task2/附件` 存在。以下命令在 Windows 侧通过 `wsl -e bash -lc` 执行也可。

```bash
# 1. 创建独立树（若已存在会拒绝覆盖）
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/01_prepare_tree.sh

# 2. 依次构建六个变体
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/04_build_all.sh

# 3. 静态核验并生成汇总
bash /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/05_verify_all.sh

# 4. 复制 BIN/ELF/HEX、源码快照并生成 SHA256SUMS
/home/chest/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_3/task8/course_build/scripts/06_package.py

# 5. 校验
cd /mnt/e/project_jetsonSmartCar/exp_3/task8
sha256sum -c SHA256SUMS
```

`01_prepare_tree.sh` 在 `~/ohos-task8-course` 已存在时会以退出码 3 停止，不会覆盖其他工作树；
如需重建，请人工确认后只删除该任务自己的树。

## 10. 未验证项与边界

1. **未上板**：没有连接 Jetson/开发板、CH340、ISP 或串口；没有烧录、擦除、复位、供电或串口读写。
2. **串口为静态推导**：`SERIAL_EXPECTED.md` 是根据源码和反汇编推导的预期，不是实测日志。
3. **时序未实测**：tick 频率来自 `target_config.h`（1000 Hz），但没有测量实际 tick 漂移、任务切换和串口输出耗时。
4. **调度顺序不保证**：同优先级线程、队列唤醒、信号量等待顺序由内核调度决定；预期文档已标注动态字段，关键断言是数值单调性、容量/令牌上限和最终统计。
5. **无外设动作**：综合示例只做软件状态更新，不写电机 PWM/GPIO，不读编码器，不控制 LED；因此不能把本交付当作底盘运动控制验收。
6. **清理返回值**：停止阶段对已自然退出的线程再次 `osThreadTerminate` 可能返回 `-3`（`osErrorResource`），这是清理结果，不代表崩溃；预期文档已说明。
7. **构建系统提示**：`target_cpu` 默认值、未声明 GN 参数、依赖校验提示均为课程原有构建系统的非阻断提示；编译器诊断计数为 0。
8. **哈希稳定性**：BIN 中包含构建时间等元数据，重新构建同一变体可能得到不同 SHA；本报告和 `SHA256SUMS` 对应本次交付的 BIN。
