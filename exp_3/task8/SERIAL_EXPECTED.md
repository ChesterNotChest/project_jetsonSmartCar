# 任务 8 串口输出预期

> 本文是**根据源码与静态反汇编推导的预期输出**，不是实板抓包。未连接开发板、未烧录、未打开串口。
> 所有 `\r\n` 行尾在终端中显示为换行；实际任务调度顺序、线程 ID、tick 计数会变化。

## 1. 串口参数

| 项目 | 值 |
| --- | --- |
| 外设 | USART1 |
| TX | PA9（复用推挽输出，默认映射，无 remap） |
| RX | PA10（保持复位后的输入状态，接收器关闭） |
| 波特率 | 115200 |
| 数据位 / 停止位 / 校验 | 8 / 1 / None |
| 流控 | None |
| 发送方式 | 轮询 `USART_TDBE_FLAG` + `usart_data_transmit`，不用 DMA |
| 内核 tick | 1000 Hz（`LOSCFG_BASE_CORE_TICK_PER_SECOND=1000`） |

每个示例启动后先打印三行公共横幅：

```text
[TASK8] <demo-name> demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
```

`<demo-name>` 依次为 `general-wait`、`thread-management`、`mutex`、
`message-queue`、`semaphore`、`chassis-scheduler`。

---

## 2. `task8_delay.bin`（通用等待）

```text
[TASK8] general-wait demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Delay Test] number of kernel ticks per second: 1000.
[Delay Test] Current system tick: <t0>.
[Delay Test] osDelay(1000), status: 0, elapsed: 1000 ticks.
[Delay Test] osDelayUntil(<target>), status: 0, elapsed: 999..1000 ticks.
[Delay Test] Current system tick: <t4>.
[Delay Test] general-wait demo done.
```

- `t0` 约为启动后的 tick 数（例如 3）。
- `<target>` 是在 `osDelay` 返回后再加 1000 的绝对 tick。
- `osDelay` 的 `elapsed` 为 1000 左右；`osDelayUntil` 的 `elapsed` 可能为 999 或 1000，取决于设置 `target` 与记录 `before` 之间是否跨 tick。
- 总停留约 2 秒。

---

## 3. `task8_thread.bin`（线程管理）

```text
[TASK8] thread-management demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Thread Test] controller id=<id>, name=rtosv2_thread_main, priority=24
[Thread Test] osThreadNew(worker) success, id=<id>
[Thread Test] worker started, id=<id>, args=This is a test thread.
[Thread Test] worker count: 1
[Thread Test] worker count: 2
...
[Thread Test] worker name=task8_thread_worker state=BLOCKED priority=24
[Thread Test] worker stack size=2048, free=<free-bytes>
[Thread Test] active threads=<count>
[Thread Test] osThreadSuspend status=0, state=BLOCKED
[Thread Test] osThreadResume status=0, state=<READY|BLOCKED>
[Thread Test] osThreadSetPriority status=0, priority=32
[Thread Test] osThreadYield status=0
[Thread Test] osThreadTerminate status=0
[Thread Test] active threads after terminate=<count-1>
[Thread Test] thread-management demo done.
```

- `worker count` 每 250 ms 增加一次，从 1 开始；在 suspend 前约出现 2 次。
- `state` 在 suspend 后应为 `BLOCKED`；resume 后可能立即显示 `READY`，也可能仍为 `BLOCKED`（线程还在 250 ms 延时中）。
- `priority` 正常值为 24（`osPriorityNormal`），设置后为 32（`osPriorityAboveNormal`）。
- `active threads` 包含 idle/main/worker 等内核任务，常见 3～5，不作固定断言。
- `osThreadGetStackSpace` 的剩余字节数取决于编译器和调用路径。

---

## 4. `task8_mutex.bin`（互斥锁）

```text
[TASK8] mutex demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Mutex Test]osMutexNew, create mutex success.
[Mutex Test]osThreadNew(Thread_1) success, thread id: <id>.
[Mutex Test]osThreadNew(Thread_2) success, thread id: <id>.
[Mutex Test]osThreadNew(Thread_3) success, thread id: <id>.
[Mutex Test]Thread_1 gets an odd value 1.
[Mutex Test]Thread_2 gets an even value 2.
[Mutex Test]Thread_3 gets an odd value 3.
...
[Mutex Test]osMutexGetOwner, thread id: <main-id>, thread name: rtosv2_mutex_main.
[Mutex Test]terminate workers, status: 0/0/0.
[Mutex Test]final shared value: <N>.
[Mutex Test]osMutexDelete, status: 0.
[Mutex Test]mutex demo done.
```

- 三个线程的名字可能以任意顺序出现，但 `g_test_value` 必须严格递增：1、2、3……
- 奇偶性与数值一致；不会出现重复值或跳号（临界区覆盖了自增和打印）。
- 主线程在约 700 ms 后取得锁并打印 owner；此时 owner 必须是 `rtosv2_mutex_main`。
- `<N>` 约为 18～25，取决于实际调度和串口打印耗时。
- 若取锁超时（正常不应发生），会看到 `osMutexAcquire timeout.`。

---

## 5. `task8_msgq.bin`（消息队列）

```text
[TASK8] message-queue demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Message Test] osMessageQueueNew success, qid=<qid>.
[Message Test] osThreadNew(recevier1) success, thread id: <id>.
[Message Test] osThreadNew(recevier2) success, thread id: <id>.
[Message Test] osThreadNew(sender1) success, thread id: <id>.
[Message Test] osThreadNew(sender2) success, thread id: <id>.
[Message Test] osThreadNew(sender3) success, thread id: <id>.
[Message Test] sender1 send 0 to message queue.
[Message Test] recevier1 get 0 from sender1 by message queue.
[Message Test] sender2 send 0 to message queue.
[Message Test] recevier2 get 0 from sender2 by message queue.
...
[Message Test] osMessageQueueGetCapacity, capacity: 3.
[Message Test] osMessageQueueGetMsgSize, size: 8.
[Message Test] osMessageQueueGetCount, count: <0..3>.
[Message Test] osMessageQueueGetSpace, space: <3..0>.
[Message Test] terminate receivers, status: 0/0.
[Message Test] terminate senders, status: 0/0/0.
[Message Test] final queue count=<0..3>, space=<3..0>.
[Message Test] osMessageQueueDelete, status: 0.
[Message Test] message-queue demo done.
```

- 发送者每 100 ms 发一条，接收者每 30 ms 取一条；`capacity=3`，因此 `count + space = 3`。
- 消息结构为 `osThreadId_t + int`，32 位目标上 `msg_size=8`。
- 发送/接收的线程与序号交错顺序不固定；`senderN` 的 count 各自从 0 递增。
- 结束阶段先终止接收者，再终止发送者；最终队列可能残留 0～3 条消息。

---

## 6. `task8_semaphore.bin`（信号量）

```text
[TASK8] semaphore demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Semp Test] osSemaphoreNew(4, 4) success, tokens=4.
[Semp Test] osThreadNew(worker0) success, thread id: <id>.
...
[Semp Test] osThreadNew(worker6) success, thread id: <id>.
worker0 GOT a machine! tokens=3
worker1 GOT a machine! tokens=2
worker2 GOT a machine! tokens=1
worker3 GOT a machine! tokens=0
worker0 RETURN a machine!
worker4 GOT a machine! tokens=0
...
[Semp Test] active threads=<count>, machine tokens=<0..4>.
[Semp Test] osSemaphoreGetCount after terminate: <0..4>.
[Semp Test] osSemaphoreDelete, status: 0.
[Semp Test] semaphore demo done.
```

- 7 个工人、4 台机器（令牌）。任意时刻最多 4 个工人持有令牌。
- `tokens=` 是**获取后**的剩余令牌数，因此前四次依次为 3、2、1、0。
- 每个工人使用机器 800 ms，然后释放；释放后等待的工人可以拿到令牌。
- 创建工人的间隔为 100 ms，因此 `worker0..worker3` 先拿到令牌，`worker4..worker6` 等待。
- 结束时主线程直接终止工人；如果工人持有令牌，令牌不会自动归还，所以 `after terminate` 可能为 0～4，随后删除信号量。
- 工人的 GOT/RETURN 顺序与线程名可能交错。

---

## 7. `task8_chassis.bin`（综合底盘调度）

```text
[TASK8] chassis-scheduler demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Chassis] queue capacity=8, msg_size=8, slots=2.
[Chassis] osThreadNew(chassis_producer) success, id=<id>.
[Chassis] osThreadNew(chassis_worker1) success, id=<id>.
[Chassis] osThreadNew(chassis_worker2) success, id=<id>.
[Chassis] osThreadNew(chassis_monitor) success, id=<id>.
[Chassis] producer start, commands=8, period=250ms.
[Chassis] producer send seq=1 cmd=FORWARD value=30.
[Chassis] producer send seq=2 cmd=TURN_LEFT value=15.
[Chassis] worker1 exec seq=1 cmd=FORWARD value=30 speed=30/30 odo=3cm heading=0deg
[Chassis] worker2 exec seq=2 cmd=TURN_LEFT value=15 speed=-15/15 odo=3cm heading=-15deg
[Chassis] producer send seq=3 cmd=FORWARD value=30.
[Chassis] producer send seq=4 cmd=TURN_RIGHT value=15.
...
[Chassis] monitor t=<tick> ticks executed=<n> speed=... odo=... heading=... queue=<n>/8 slots=<n> threads=<n>
...
[Chassis] producer send seq=8 cmd=STOP value=0.
[Chassis] producer done.
[Chassis] monitor exit.
[Chassis] stop requested, draining workers.
[Chassis] worker1 worker exit.
[Chassis] worker2 worker exit.
[Chassis] terminate monitor=<0|-3>, workers=<0|-3>/<0|-3>, producer=<0|-3>.
[Chassis] summary executed=8 speed=0/0 odo=12cm heading=0deg queue=0/8 slots=2.
[Chassis] delete queue=0, semaphore=0, mutex=0.
[Chassis] chassis-scheduler demo done.
```

- 8 条命令、250 ms 周期，两个工人各持有 2 个驱动槽之一，每条命令模拟执行 300 ms。
- 最终统计是确定的：`executed=8`，`odo=12cm`，`heading=0deg`，最后一个命令为 STOP，所以 `speed=0/0`。
- `worker1`/`worker2` 的执行分配取决于队列唤醒顺序，两个名字可能互换。
- 监控线程每 500 ms 打印一次，4 秒内通常 6～8 行；`threads` 和 tick 值动态。
- 停止阶段先置 `g_stop`，等待 700 ms 让工人完成当前命令并退出，然后统一 terminate。已自然退出的线程再次 terminate 可能返回 `-3`（`osErrorResource`），这是预期内的清理结果，不是崩溃。
- 队列参数 `queue=<n>/8` 在 summary 中应为 0/8；信号量槽位应回到 2。

---

## 8. 观察建议

1. 先确认串口助手为 **115200 8N1、无流控**，TX/RX 交叉连接，共地。
2. 每个 BIN 烧录后从复位开始抓取；公共横幅出现即说明 USART1 PA9 初始化成功。
3. 不要把“行序”当作严格断言：多个同优先级线程、串口轮询和 tick 中断会造成行间交错；关键断言是数值单调性、令牌上限、队列容量和最终统计。
4. 以上均为主机侧推导；未做上板时序、电平、波特率误差和 CH340 链路验证。
