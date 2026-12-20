# 实板供电 / USB / DTR-RTS 验证清单（tasks 5.1–5.2，待执行）

> 状态：**未执行**。本文件是 change 01 design 决策 7 的验证清单与记录模板；
> 实测结果将回填，并生成 `dtr_rts_findings.json`（06 窗口打开串口时读取，
> 设置 `dtr=False`、`rts=False`、`dsrdtr=False`、`rtscts=False`）。

## 1. 烧录与运行档位（task 5.1）

- [ ] 记录 MCU 完整料号（芯片印字）、板型、供电档位与接线
- [ ] VDD 档烧录基线 `route_car.bin`（记录工具、端口、地址、SHA-256）
- [ ] 切回 GND 档复位：核对串口启动标识、PC1 待机慢闪、四轮初始停车输出
- [ ] 保存烧录参数、固件 SHA-256、串口启动日志与测量记录到本目录

## 2. 电池独立供电（task 5.2）

- [ ] 电池单独供电（USB 拔出）：确认启动与待机停车
- [ ] 记录电池电压、运行电流（如有条件）

## 3. USB 插拔与复位量测

| 操作 | 电源电压 | MCU 是否复位 | session 变化 | 复位后停车状态 |
| --- | --- | --- | --- | --- |
| 插入 USB | 待测 | 待测 | 待测 | 待测 |
| 拔出 USB | 待测 | 待测 | 待测 | 待测 |
| 打开串口（DTR=0/RTS=0） | 待测 | 待测 | 待测 | 待测 |
| 打开串口（DTR=1） | 待测 | 待测 | 待测 | 待测 |
| 打开串口（RTS=1） | 待测 | 待测 | 待测 | 待测 |
| 关闭串口 | 待测 | 待测 | 待测 | 待测 |

## 4. 结论输出

- `evidence/hardware/foundation/dtr_rts_findings.json` 字段：
  `port`、`baud`、`dtr_initial`、`rts_initial`、`dtr_rts_effect`、
  `usb_power_effect`、`battery_runtime`、`notes`
- 结论供 06 窗口配置端口参数并验证实际驱动行为；会话 token 区分同次上电与
  复位由 03 实现。

## 5. 双向收发与压力（task 5.3）与连续启动（task 5.4）

- [ ] PA9/PA10 双向：逐字节/连续字节、115200 8N1、超长输入溢出恢复
- [ ] 串口压力下运动线程控制周期与编码器中断保持运行
- [ ] 10 次复位/启动：堆空闲、线程/队列句柄、PC1 状态、启动失败计数；
      无 `OsMemFree`、watchdog、panic 或异常复位
- [ ] Agent Log CLI 检索启动/异常日志，保存 session 与关键行索引
