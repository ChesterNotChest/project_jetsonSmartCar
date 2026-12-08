# 任务六固件版本

四个传感器分别使用独立镜像，一次烧录一个。所有版本保留，串口为 USART1、115200、8N1、无流控。

| BIN | 采集对象 | 已有观察 |
| --- | --- | --- |
| `course_light.bin` | PA5 / ADC2 通道 5 光照 | 首条约 96%，随后持续 100%，遮挡后保持满量程；引脚连接与故障点待确认 |
| `course_gas.bin` | PA4 / ADC2 通道 4 可燃气体 | 用户确认实板采集成功 |
| `course_pm25.bin` | PA6 / ADC2 通道 6、PC8 控制 | 用户确认实板采集成功 |
| `course_bme280.bin` | I2C3 PA8/PC9 气压与温度 | 原版写复位寄存器失败，错误码 5 |
| `course_bme280_i2cfix.bin` | 修正 ADDR7F 清除顺序 | 芯片 ID 与初始化成功，连续采集出现异常样本和错误码 6、10、1 |
| `course_bme280_i2c_run.bin` | 接收末尾短临界区、总线恢复、异常量程检查 | 编译及静态核验通过；连续实板稳定性待确认，接收尾序列仍有待复核项 |

光照、气体百分比表示 ADC 原始值相对满量程的比例；PM2.5 使用课程换算公式。这些数值的物理量标定另行进行。

本目录保留每个版本已有的 ELF、HEX；四个基础产品还保留 MAP。BME280 两次修正的源码和补丁分别见 [i2cfix](../i2cfix/) 和 [i2creadfix](../i2creadfix/)。

字节数与 SHA-256 见 [manifest.json](manifest.json)，本目录可运行 `sha256sum -c SHA256SUMS`。[OpenSpec 状态](../../../openspec/WORK_STATUS.md) 记录实现和实板验证情况。
