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

主机逻辑测试：`bash exp_3/task5/tests/run_host_tests.sh`。覆盖温湿度 8 项、GPS 6 项行为。
