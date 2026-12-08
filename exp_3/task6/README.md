# 实验3 任务6：光照、可燃气体、气压、PM2.5 数据采集

本文保留初次构建的工程说明。各版镜像和后续实板观察见 [固件版本说明](firmware/README.md)，当前任务记录见 [OpenSpec 总览](../../openspec/WORK_STATUS.md)。

本目录是任务6的交付物：四个可独立烧录的 OpenHarmony / LiteOS-M 固件、对应源码、构建日志、静态核验日志和 SHA-256。

> **未操作硬件**：没有连接 Jetson/开发板/串口，没有烧录、擦除、复位、供电或读写传感器。所有结果均为主机侧编译和静态核验；`hardware_tested=false`、`flash_approved=false`。

## 1. 四项独立固件

| 传感器 | 产品名 | 接口 / 引脚 | BIN 大小 | BIN SHA-256 |
| --- | --- | --- | ---: | --- |
| 光照度 | `course_light` | PA5 / ADC2_IN5 | 149,172 B | `e993505a9d8262830668469a61b7b57a39f2d45d69855810cb43e784f21f5954` |
| 可燃气体 | `course_gas` | PA4 / ADC2_IN4 | 149,180 B | `c5db5b9262f9580ff96ce76a0b2f35acb668c96acc81c1c6bbec557a015f9ab2` |
| 气压 | `course_bme280` | I2C3：PA8/SCL、PC9/SDA，BME280 0x76 | 153,740 B | `accfa056f8d65a7787aeae1065747711dff442e7fb08ce8110ee0e7ebebd63d1` |
| PM2.5 | `course_pm25` | PA6 / ADC2_IN6，PC8 驱动 LED | 149,412 B | `9d3fbcbeddbbc47bcc363e293d7353ca9009de28433a4c10897fc2f479bed4af` |

四个 BIN 均通过静态核验：

| 产品 | 构建 | 核验 |
| --- | --- | --- |
| `course_light` | 退出 0，`0:00:13` | 33/33 |
| `course_gas` | 退出 0，`0:00:10` | 33/33 |
| `course_bme280` | 退出 0，`0:00:13` | 39/39 |
| `course_pm25` | 退出 0，`0:00:11` | 35/35 |

## 2. 关键实现

- **内核堆**：采用任务3已验证的单行修复，`LOSCFG_SYS_HEAP_SIZE` 由链接器 `__heap_start/__heap_end` 差值决定，不再固定 200 KiB。
  - light/gas/PM2.5：`0x200018f0` → `0x20016000`，`0x14710` 字节；
  - BME280：`0x20001920` → `0x20016000`，`0x146e0` 字节。
- **日志串口**：USART1 PA9(TX)/PA10(RX)，115200 8N1，轮询发送，无 DMA、无 USART2。
  - PA9 复用推挽输出；
  - PA10 配置为**输入上拉**，接收器 `usart_receiver_enable(..., FALSE)`，不会把 RX 设为输出。
- **ADC**：ADC2 独立模式、12 位右对齐、软件触发、单通道；每次转换有超时哨兵，失败时打印 `invalid`，不输出伪造数据。
- **BME280**：I2C3 100 kHz，7 位地址 0x76；AT32 的 `i2c_7bit_address_send()` 需要 8 位地址字节，因此实际传入 `0x76 << 1 = 0xEC`。使用 Bosch 数据手册的温压补偿公式；校准值按有符号 16 位解析。初始化等待使用已校准的 `dwt_delay_ms()`，因为 `bme280_init()` 在 `LOS_Start()` 之前运行，此时 `osDelay()` 的弱 `HalDelay()` 是空实现。
- **PM2.5**：按课程给出的 GP2Y1010AU0F 时序：PC8 拉低 280 µs，采样 ADC2_IN6，23 µs 后拉高，再等 9,680 µs；换算 `0.17 * ADC - 0.1`。
- **气体通道**：课程文档的 `gas_init()` 配置 PA4，但 `gas_get_data()` 误读 `ADC_CHANNEL_5`（从光照示例复制）。本实现以初始化引脚为准，使用 **PA4 / ADC2_IN4**，详见 `REPORT.md`。

## 3. 目录

```text
exp_3/task6/
├── README.md                     # 本文件
├── REPORT.md                     # 详细构建、引脚、证据与边界
├── HARDWARE_REQUIREMENTS.md      # 硬件接线、烧录前检查和测试建议
├── SHA256SUMS                    # 交付文件逐文件 SHA-256
├── manifest.json                 # 机器可读清单（产品、源码、文档来源）
├── firmware/
│   ├── course_light.bin/.elf/.hex
│   ├── course_gas.bin/.elf/.hex
│   ├── course_bme280.bin/.elf/.hex
│   └── course_pm25.bin/.elf/.hex
├── artifacts/<product>/          # BIN/ELF/HEX/MAP/symbols/size/SHA
├── logs/                         # 构建、核验、反汇编、环境、自测日志
├── patches/                      # 堆修复、USART1 日志补丁
├── src-course/                   # 新增 demo、产品包装、I2C/ADC 支持
├── scripts/                      # 可复现准备、修复、构建、核验、打包脚本
├── tools/                        # docx 解包、产品配置/补丁生成工具
└── docs/                         # 由 zip XML 提取的四个 docx 文本和图片
```

## 4. 复现

前置条件（已有环境，本脚本不修改）：

- WSL Ubuntu 24.04；
- `~/ohos`（OpenHarmony 4.1 工作树，只读）；
- `~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10`、`~/ohos-tools/hc-gen`；
- `~/miniconda3/envs/jetson`（Python 3.10）；
- `exp_2/task2/附件` 真实课程 vendor/device。

```bash
bash /mnt/e/project_jetsonSmartCar/exp_3/task6/scripts/00_reproduce.sh
```

该脚本会：

1. 在 `~/ohos-task6-course` 创建/刷新隔离树（首次全量复制，之后只覆盖课程包和 task6 源码）；
2. 重新安装 `exp_2/task2/附件` 的 `vendor/device`；
3. 自动应用堆和 USART1 两处修复（幂等，带原始 SHA 校验）；
4. 只清理并重编 `out/slhsp104/course_{light,gas,bme280,pm25}`；
5. 运行 `04_verify.py`，要求 4 个产品全部通过；
6. 生成环境日志。

原始 `~/ohos`、`exp_2/task2/附件`、其他代理的 `~/ohos-task*` 目录均不会被写入。

> 说明：OpenHarmony 的 `hal_sys_param` 会把 `ohos_build_time` 编进镜像，因此**每次重新构建的 BIN 字节可能不同，SHA 也会随之变化**。本目录中的 SHA 对应本目录现有的四个 BIN；静态核验和源码修复不依赖该时间戳。若需要逐字节复现，需要额外固定 `ohos_build_time`（本交付未改构建系统）。

## 5. 证据与边界

- 详细引脚依据、反汇编证据和差异说明见 [`REPORT.md`](REPORT.md)。
- 接线、电平、供电和烧录前检查见 [`HARDWARE_REQUIREMENTS.md`](HARDWARE_REQUIREMENTS.md)。
- 逐文件校验：

```bash
cd /mnt/e/project_jetsonSmartCar/exp_3/task6
sha256sum -c SHA256SUMS
```

- 所有固件只做了主机侧构建、链接、符号/反汇编/字符串和镜像头核验；**未上板**。
- 百分比类输出（光照、气体）是 ADC 比例，不是经过标定的 lux 或 ppm；PM2.5 的 `0.17 * ADC - 0.1` 也是课程给定换算，不是现场标定。
- MQ-2 的 AOUT、GP2Y1010AU0F 的 VO 电压范围请按 `HARDWARE_REQUIREMENTS.md` 先测量，确认不超过 AT32 ADC 的 3.3 V 输入范围。
