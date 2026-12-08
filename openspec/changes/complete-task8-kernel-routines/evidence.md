# 证据摘要：task8

## 1. 六变体构建/静态

| 变体 | BIN 大小 | SHA-256 | 静态 |
| --- | ---: | --- | ---: |
| `task8_delay` | 148,564 B | `b3529302ba7b7e5beee723d8f4063aa36d769c65b507b485e611cc5331bf3bbb` | 21/21 |
| `task8_thread` | 151,188 B | `f2c5c872ce11c2cd87345a771a8c51fa6c6a297358b1196fe763672516d45425` | 21/21 |
| `task8_mutex` | 149,836 B | `857b35391a95a3089abe211d12fd3c720e6f1effc85fc3d4269a31d54ee532f7` | 21/21 |
| `task8_msgq` | 150,372 B | `e6069e5bd6b71bb810b66a1cc709d63b0e6c63f6d12e4461c9b372f65ba90d95` | 21/21 |
| `task8_semaphore` | 150,892 B | `33d459bc701b6575d16e8c758033150dfaf538c716819e75c0fa1fa7e2442c53` | 21/21 |
| `task8_chassis` | 152,908 B | `1a218e37cb91e92debc69a9036bd717b9f7797ae5088196a7207d2f7efe2b97c` | 21/21 |

- 汇总：6/6 构建成功、0 error/0 warning、126/126 静态通过、六个 BIN 哈希互不相同。
- 堆：六变体终点均 `0x20016000`，大小 `0x14678..0x14710`，无固定 204800。
- 串口：USART1 PA9 TX / PA10 输入，115200 8N1，轮询，无 DMA。

## 2. task8_msgq 实板

会话 `20261208_170356_COM9`：

```text
[TASK8] message-queue demo
[TASK8] uart=USART1 PA9/PA10 115200 8N1 tx-only
[TASK8] tick_freq=1000 Hz
[Message Test] osMessageQueueNew success, qid=0x20004284.
[Message Test] osThreadNew(recevier1) success ...
[Message Test] sender1 send 0 to message queue.
[Message Test] recevier1 get 0 from sender1 by message queue.
...
[Message Test] osMessageQueueGetCapacity, capacity: 3.
[Message Test] osMessageQueueGetMsgSize, size: 8.
[Message Test] osMessageQueueGetCount, count: 0.
[Message Test] osMessageQueueGetSpace, space: 3.
...
[Message Test] final queue count=0, space=3.
[Message Test] osMessageQueueDelete, status: 0.
[Message Test] message-queue demo done.
[ERR][IdleCore000]OsMemFree check error!
```

时间：2026-12-08T09:03:58.233Z 启动，09:04:00.002Z `demo done`，09:04:00.017Z 报错，09:06:31.160Z 断开。

## 3. 其他变体线索

以下会话存在启动/运行线索，但本次未逐项验收：

- `20261208_165651_COM9`：general-wait
- `20261208_165844_COM9`：thread-management
- `20261208_170050_COM9`：mutex
- `20261208_170730_COM9`：semaphore
- `20261208_171054_COM9`：chassis-scheduler

## 4. 结论边界

- 功能通过：msgq 的收发/删除路径（用户确认 + 串口）。
- 未解决：`OsMemFree check error`、退出回收、其余五变体逐项实板验收。
- 构建/静态：6/6 构建、126/126 静态通过；实板：msgq 功能路径通过，回收异常未关闭，其余五变体未验收。
