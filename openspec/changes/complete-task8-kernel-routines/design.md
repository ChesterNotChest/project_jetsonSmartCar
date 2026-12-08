# 设计：任务 8 内核例程的事后证据链

## 背景

见 `proposal.md`。本设计解释已经完成的任务 8 工作，并记录“6/6 构建、126/126 静态”与实板完成度的实际差距。

已确认结果：

| 变体 | 示例 | BIN 大小 | SHA-256 |
| --- | --- | ---: | --- |
| `task8_delay` | 通用等待 | 148,564 B | `b3529302ba7b7e5beee723d8f4063aa36d769c65b507b485e611cc5331bf3bbb` |
| `task8_thread` | 线程管理 | 151,188 B | `f2c5c872ce11c2cd87345a771a8c51fa6c6a297358b1196fe763672516d45425` |
| `task8_mutex` | 互斥锁 | 149,836 B | `857b35391a95a3089abe211d12fd3c720e6f1effc85fc3d4269a31d54ee532f7` |
| `task8_msgq` | 消息队列 | 150,372 B | `e6069e5bd6b71bb810b66a1cc709d63b0e6c63f6d12e4461c9b372f65ba90d95` |
| `task8_semaphore` | 信号量 | 150,892 B | `33d459bc701b6575d16e8c758033150dfaf538c716819e75c0fa1fa7e2442c53` |
| `task8_chassis` | 综合调度 | 152,908 B | `1a218e37cb91e92debc69a9036bd717b9f7797ae5088196a7207d2f7efe2b97c` |

- 构建：6/6 退出码 0，编译器 0 error、0 warning；六个 BIN 哈希互不相同。
- 静态：每变体 21 项，合计 126/126；含向量/初始栈、USART1、堆边界、入口/API、镜像隔离。
- 堆：`LOSCFG_SYS_HEAP_SIZE` 改为 `__heap_end - __heap_start`；六变体堆终点均为 `0x20016000`。
- 串口：USART1 PA9 TX / PA10 输入、115200 8N1、轮询、无 DMA。
- 实板：`task8_msgq` 用户确认收发/删除成功；`demo done` 后 `OsMemFree check error`。

## 目标与非目标

**目标：**

- 记录六变体构建、静态隔离、tick/堆/串口适配。
- 记录 msgq 的实板功能通过和回收异常；删除调用成功与退出后堆状态分别记录。
- 把其余五变体保留为未逐项实板验收。

**非目标：**

- 不重新编译、不烧录、不打开 COM、不改源码。
- 启动横幅/部分输出只说明镜像运行；六变体全部通过未验收。
- `OsMemFree check error` 的状态为未解决。

## 决策

### 决策 1：六变体通过 GN 参数隔离，一次只链一个入口

`vendor/.../demo/BUILD.gn` 把六个示例都编成静态库；产品 `BUILD.gn` 通过 `--gn-args task8_demo="<variant>"` 选择其中一个，并用 `--whole-archive` 只链接该库。这样同一棵隔离树可产出六个互斥 BIN，不会让六个 `APP_FEATURE_INIT` 同时运行。

静态检查用“只出现选中示例字符串/符号、不出现其他示例入口”证明隔离；六个 BIN 哈希互不相同也支持这一点。

### 决策 2：tick 换算按 1000 Hz 实测配置写，不照搬 Hi3861 的 100 tick/s

课程文档按 Hi3861 的 100 tick/s 写 `osDelay(100) ≈ 1 s`；本板 `target_config.h` 为 `LOSCFG_BASE_CORE_TICK_PER_SECOND=1000`。所有等待经 `Task8MsToTicks()` 按 `osKernelGetTickFreq()` 换算；串口横幅打印 `tick_freq=1000 Hz`。这是配置/反汇编结论，不是对所有板型的通用假设。

### 决策 3：堆与串口是六变体能运行的前提

- 固定 200 KiB 堆改为链接边界差值；六变体堆大小在 `0x14678..0x14710`，终点均 `0x20016000`。
- USART1 PA9 TX、PA10 输入且接收器关闭，115200 8N1，轮询发送；这使 CH340 能观察日志。

堆修复和串口迁移是平台适配，与 msgq 示例的业务逻辑分开记录；`OsMemFree check error` 的根因仍待独立排查。

### 决策 4：msgq 的“功能通过”和“退出回收异常”分开

会话 `20261208_170356_COM9` 的事实：

```text
[Message Test] osMessageQueueNew success, qid=0x20004284.
[Message Test] osThreadNew(recevier1) success ...
[Message Test] sender1 send 0 ... recevier1 get 0 ...
...
[Message Test] final queue count=0, space=3.
[Message Test] osMessageQueueDelete, status: 0.
[Message Test] message-queue demo done.
[ERR][IdleCore000]OsMemFree check error!
```

可以写：

- 3 个发送者、2 个接收者、容量 3、消息大小 8 的收发路径跑通；
- 消息 0..12 有 send/get；
- 队列删除返回 0；
- `demo done` 已打印。

未验证项：

- 退出回收状态；
- demo 后的内核堆状态；
- `OsMemFree check error` 的根因与修复；
- 其余五个变体的实板行为。

### 决策 5：其余五个变体只作运行线索，不作验收

串口会话中可见 `general-wait`、`thread-management`、`mutex`、`semaphore`、`chassis-scheduler` 的启动横幅，说明这些镜像曾运行。但本次用户只确认 msgq 的收发/删除；其他五变体的完整行为、异常和清理没有逐项确认。记录时把它们标为“有启动/运行线索，未逐项验收”，不勾实板通过。

### 决策 6：报告 8 的 Feishu 状态与图片 TODO

- 报告 8 正文已写入 Feishu；本地草稿 `task8.feishu.xml` 仍保留“六个 BIN 逐个烧录、截图”的 TODO 段。
- 本次不修改 Feishu、不补图；正文完成与实板状态分开记录。
- 报告中的“静态 126/126”与“msgq 实板部分通过”必须分开写。

### 决策 7：证据分类

- 构建/静态：`README.md`、`evidence.md`、各 BIN 哈希。
- 串口：只保留会话 ID + 短摘要。
- 用户实板：msgq 收发/删除成功、`demo done` 后错误。
- 未决：`OsMemFree check error`、其余五变体、完整型号/备份。

## 风险与取舍

- `OsMemFree check error` 出现在 idle，可能涉及线程退出/对象删除/堆元数据；当前证据不足以定性，先保留堆与检查，待更细日志。
- `osMessageQueueDelete` 返回 0 只证明删除调用成功，不证明删除后的堆可继续分配。
- 其余五变体有启动横幅，只说明镜像曾运行；业务路径/清理未验收。
- 六个 BIN 的堆终点都在边界内；运行期分配/释放仍可能越界，静态边界检查与运行时泄漏分开记录。
- 报告已写 Feishu 但图片 TODO；报告完成度与实板状态分开记录。

## 迁移与回退

本 change 不迁移代码。若记录有误，只回退 `openspec/changes/complete-task8-kernel-routines/` 下的文档。固件回退方面：保留六个 BIN 与构建记录；任何新烧录都应先确认型号/备份/串口占用，不覆盖旧产物。

## 开放问题

- `OsMemFree check error` 是线程退出时释放控制块/栈导致，还是队列/信号量删除后的堆元数据问题？需要更细的串口/调试信息。
- msgq 的 `osThreadTerminate` 返回 0 后，线程是否真正退出并释放资源？当前日志不足以证明。
- 其余五变体是否也有类似回收错误？需要逐项运行。
- 完整 MCU 型号、Flash 容量、原固件备份仍未确认；烧录门禁不完整。
