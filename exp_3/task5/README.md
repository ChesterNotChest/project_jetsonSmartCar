# 温湿度与 GPS 课程固件

源码来自 `origin/ls` 的 `7c716db` 与 `28a7b34`，合并提交保留原作者。

在 WSL 中复用任务 6 已准备的 OpenHarmony 4.1 课程构建树：

```bash
cd /mnt/e/project_jetsonSmartCar
python3 exp_3/task5/build_ls.py
```

默认构建目录为 `~/ohos-task6-course`，可用 `LS_BUILD_ROOT` 指定。使用 Miniconda `jetson` 的 Python 和 ARM GCC 10.3-2021.10。脚本安装独立的 `course_tem_hum`、`course_gps` 产品并分别编译。

产物为 `firmware/course_tem_hum.{bin,elf,hex}` 和 `firmware/course_gps.{bin,elf,hex}`。构建日志与 SHA-256、入口核验结果位于 `logs/`。温湿度通过 I2C1 PB6/PB7 读取，GPS 使用 UART7 PE8/PE7；控制台沿用任务 6 的 USART1 PA9/PA10 115200 配置。

`support/i2c_application.{c,h}` 从任务 6 的 `i2creadfix` 轮询实现派生，将存储器寄存器事务改为 AHT20 原始字节读写，保留超时、ACK、STOP 和接收末尾的处理。

主机逻辑测试：`bash exp_3/task5/tests/run_host_tests.sh`。覆盖温湿度采集、GPS 解析与波特率探测、底层 I2C 轮询及 BSP 控制台修补。

## I2C 写入失败诊断

`i2c-diag-2` 在启动时打印固件标识。出错时输出 `stage`、`cause`、`sts1/sts2` 和 PB6/SCL、PB7/SDA 电平；随后记录命令字、返回码和底层错误码。`stage=bus-idle` 对应等待总线空闲，`start` 对应 START 建立，`address-ack` 对应地址应答，`tx-empty` 与 `transfer-done` 对应字节发送。

单独构建温湿度产品：`python3 exp_3/task5/build_ls.py course_tem_hum`。原始固件保存在 `firmware/versions/f2faf1c0/`。新增轮询测试覆盖总线忙、START 超时、地址 NACK 与正常发送，并检查错误寄存器在清除标志前采集。

第二版先开启 GPIO/I2C 时钟，固定 I2C1 默认映射，再在输入上拉模式下记录 PB6/PB7 电平。随后释放开漏输出，必要时发送最多 9 个 SCL 脉冲并尝试 STOP，再恢复 I2C 复用。`[I2C CLEAR] input` 是外设接管前的读数，`pulses` 行是清除后的读数。测试覆盖正常空闲、3 个时钟后释放、SDA 持续为低和 SCL 持续为低。

## GPS 串口输出

当前 `course_gps.bin` 在启动时打印 `GPS START!` 和任务创建结果。UART7 从 9600 bit/s 开始探测波特率，USART1 以 115200 bit/s、8N1 输出原始 NMEA 报文。RMC 状态为 A 时显示经纬度和方向，状态为 V 且 UTC 为空时显示 `waiting`。接收统计默认关闭，编译时定义 `GPS_DEBUG=1` 可启用诊断。

历史固件按 BIN 的 SHA-256 前八位归档在 [firmware/versions](firmware/versions/)。其中 `4d34874e` 为第四版接收诊断固件，`250fc681` 为仅显示 RMC 的精简版。

## GPS 接收诊断

`rx-diag-2` 保持 UART7 PE7/PE8、115200 配置。接收中断按 STS→DT 顺序读取并清除状态，记录 framing/overrun/parity/noise 错误。每约 2 秒输出接收量、有效字节、错误字节、换行数、RMC 帧数、溢出次数、错误计数和 PE7 电平。`first_bytes` 保留启动后最初 16 个字节的十六进制样本。

单独构建：`python3 exp_3/task5/build_ls.py course_gps`。测试注入连续 framing-error 零字节，检查错误清除、半帧丢弃、有效帧恢复及空中断处理。实板日志交由 Agent Log CLI 读取。

## 第三版诊断

`i2c-diag-3` 在等待各 I2C 事件时检查 ARLOST、BUSERR、OUF；日志显示具体故障并清除对应标志。采集线程遇到失败会先禁用外设、释放引脚、清总线并重新初始化，然后进入下一轮采集。读操作显式使用 0x71 地址字节；AT32 的底层地址函数也会依据收发方向设置最低位。测试覆盖 1/2/3/6 字节接收、ACK/STOP 收尾、读第 4 字节后注入仲裁丢失及后续恢复。

`rx-diag-3` 启动后被动探测 UART7 的 9600、38400、115200、4800 波特率，每档约 5 秒（当前 LiteOS tick 为 1000 Hz）。程序保持 8N1，按每档重新清空半帧、接收统计与样本。两帧结构及 XOR 校验正确的 NMEA 触发锁定，状态为 V 的 RMC 也参与锁定；一轮结束无匹配时停留在 4800 并输出未锁定信息。控制台仍使用 USART1 115200，模块配置通过原有接线接收。锁定条件测试包含异常字节、无效校验和、未定位帧及候选窗口结束。

## 第四版诊断

`i2c-diag-4` 直接读取 AHT20 状态，移除额外的 `0x71` 命令写入；该数值是地址 0x38 在读方向的地址字节。测量等待调整为 80 ms，读取状态、5 字节测量数据和 CRC 共 7 字节，按初值 0xFF、多项式 0x31 校验后更新温湿度。CRC 失败输出完整帧与预期校验值，返回 -3。外设接管引脚前等待 100 ms。保留总线错误诊断和采集失败后的恢复。

状态读取参考 [Adafruit AHTX0 驱动](https://github.com/adafruit/Adafruit_AHTX0/blob/master/Adafruit_AHTX0.cpp)，测量帧和 CRC 参考 [AHT20 产品手册](https://cdn-learn.adafruit.com/assets/assets/000/091/676/original/AHT20-datasheet-2020-4-16.pdf)。主机测试包含固定 CRC 样本、损坏帧保留输出及 7 字节 I2C 接收。

`rx-diag-4` 将空 UTC 显示为 `waiting`。构建脚本修补课程构建树的 `system/dprintf.c`，移除整行串口输出期间的全局中断屏蔽，并允许空字符串格式化结果；构建记录包含修补后的 BSP 文件 SHA-256。测试检查修补可重复执行，遇到未知布局时保留原文件。

实板记录：第三版 GPS 已在 9600 收到校验正确的 `$GNRMC,,V,,,,,,,,,,N*4D`，定位状态 V，时间和坐标字段为空。第三版温湿度日志包含地址 NACK、仲裁丢失和数值跳变。第四版的连续采集、CRC 通过情况及 GPS overrun 变化待烧录观测。

第四版 GPS 实板记录：Agent Log CLI 会话 `20261215_163720_COM9` 在 `2026-12-15T08:37:47.601Z` 记录 `bytes=9310 valid=9310 err=0 lines=350 rmc=35 overflow=0`；紧接的 UART 错误计数全部为 0。RMC 定位状态仍为 V，UTC 显示 `waiting`。温湿度第四版的连续采集和 CRC 通过情况待烧录观测。
