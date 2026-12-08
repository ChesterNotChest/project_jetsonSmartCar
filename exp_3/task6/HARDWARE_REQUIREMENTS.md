# 任务6 硬件需求与上板前检查

> 本文只记录硬件需求和测试建议。**本轮没有连接、烧录、复位、供电或读写任何硬件**；以下步骤均未执行。

## 1. 目标板

| 项目 | 值 |
| --- | --- |
| 课程产品 | `HIHOPE-HH-SLHSP104` |
| SoC | Artery AT32F403A（Cortex-M4F，LQFP100） |
| 内核 | OpenHarmony LiteOS-M |
| 链接脚本 | FLASH `0x08000000`，1000 KiB；RAM `0x20000000`，96 KiB |
| 实际 Flash/RAM | 以板上具体料号和课程原理图为准；四个 BIN 最大 153,740 B |
| 调试/烧录 | 课程提供的 AT32 ISP / 串口烧录工具；SWD 可选 |
| 日志串口 | 板载 CH340 ↔ USART1 PA9/PA10，115200 8N1 |

四个固件是独立产品，**一次只烧录一个**；不要同时烧录多个 BIN。

## 2. 接线与引脚

### 2.1 日志串口

| 板端 | 方向 | 外接 |
| --- | --- | --- |
| PA9 / USART1_TX | 输出 | CH340 RX（或 USB-TTL 的 RX） |
| PA10 / USART1_RX | 输入 | CH340 TX（本构建接收器关闭，可不接） |
| GND | — | USB-TTL GND，必须共地 |

- 115200 baud，8 数据位，1 停止位，无校验，无流控。
- PA9 配置为复用推挽输出；PA10 配置为输入上拉，**不会**配置成输出。
- 本构建只使用 TX 日志；PA10 不参与命令交互。

### 2.2 四个传感器

| 传感器 | 模块/网络 | 板端引脚 | 供电 | 备注 |
| --- | --- | --- | --- | --- |
| 光照度 | GL5528 + 560K 分压，LDR_ADC1 | PA5 / ADC2_IN5 | 3.3 V | 模拟分压，输出 0–3.3 V |
| 可燃气体 | MQ-2 模块 AOUT | PA4 / ADC2_IN4 | 5 V 加热，3.3 V 逻辑 | DOUT 未使用；AOUT 电压范围必须确认 ≤3.3 V |
| 气压 | BME280，I2C 地址 0x76 | PA8 / I2C3_SCL，PC9 / I2C3_SDA | 3.3 V | 模块上 4.7K 上拉；地址选择电阻默认 0x76 |
| PM2.5 | GP2Y1010AU0F，VO_ADC / LED PWM | PA6 / ADC2_IN6，PC8 / GPIO | 5 V | LED 低有效；VO 电压范围必须确认 ≤3.3 V |

### 2.3 供电与地

- 5 V 和 3.3 V 按课程底板/传感器模块要求提供；所有模块共地。
- MQ-2 加热丝电流较大，避免从 MCU 3.3 V 稳压器直接取电。
- PM2.5 模块按课程原理图在 5 V 侧加 220 µF 电解和 0.1 µF 去耦。
- BME280 使用 3.3 V；不要接 5 V。
- 上电顺序建议：先 3.3 V 逻辑/传感器，再 5 V 加热/风扇（如课程底板已有固定顺序则遵循底板）。

## 3. 上板前必须确认

1. **PA4–PA7/SPI1 复用**：课程 MCU 原理图页把 PA4–PA7 标为 SPI1_CS/SCLK/MISO/MOSI，而传感器文档把 PA4/PA5/PA6 当作 ADC2_IN4/5/6。两者不能同时使用同一组引脚；上板前必须按底板丝印、跳线或实际原理图确认传感器到底接在哪组引脚。本构建严格按四份传感器文档的引脚实现，没有改动 SPI1 配置。
2. **ADC 输入电压**：用万用表/示波器确认 MQ-2 AOUT、GP2Y1010AU0F VO 的最大电压不超过 3.3 V。若可能超过，必须加分压电阻、TVS/钳位或运放缓冲；否则会损坏 AT32 ADC 引脚。
3. **气体通道**：课程文档存在 `gas_init()` PA4 / `gas_get_data()` CH5 的矛盾。本固件使用 PA4/ADC2_IN4；如果实际底板把 MQ-2 AOUT 接到 PA5，需要改 `gas.c` 的 `GAS_ADC_PIN`/`GAS_ADC_CHANNEL` 后重编。
4. **PM2.5 LED 极性**：本固件按课程代码 PC8 低电平点亮 LED、高电平熄灭。若实际模块/三极管极性相反，需要改 `pm25.c` 的 `gpio_bits_reset/set` 顺序。
5. **I2C 上拉**：确认 PA8/PC9 有 4.7K 上拉（模块或底板）。没有上拉时 I2C 可能读不到 BME280。
6. **BME280 地址**：默认 0x76；若模块 SDO 接高电平则为 0x77，需要改 `BME280_I2C_ADDRESS`。
7. **串口电平**：CH340/USB-TTL 必须是 3.3 V 电平；不要用 5 V TTL 直接接 PA9/PA10。
8. **烧录工具**：确认使用课程指定的 AT32 ISP/烧录工具和正确芯片型号；不要擦除选项字节/保护位，除非明确知道后果。

## 4. 建议的上板测试顺序

每次只烧一个产品，烧录后复位，打开 115200 8N1 串口日志。

### 4.1 光照 `course_light`

期望启动日志：

```text
course_light boot
sensor=light adc=ADC2_CH5 PA5 uart=USART1 PA9/PA10 115200 8N1
[MainEntry] create Sensor_TASK OK
light:xx%
```

- 遮挡/照亮 LDR，观察百分比变化。
- 持续出现 `light:invalid` 说明 ADC 转换超时或通道配置异常。

### 4.2 可燃气体 `course_gas`

```text
course_gas boot
sensor=gas adc=ADC2_CH4 PA4 uart=USART1 PA9/PA10 115200 8N1
[MainEntry] create Sensor_TASK OK
gas_value:xx%
```

- 先用清洁空气预热 MQ-2（按模块手册），不要用明火直接熏传感器。
- 百分比是 ADC 比例，不是 ppm；不要把它当作安全浓度读数。
- 持续 `gas_value:invalid` 检查 PA4 接线和 ADC。

### 4.3 气压 `course_bme280`

```text
course_bme280 boot
sensor=bme280 i2c=I2C3 PA8/PC9 addr=0x76 uart=USART1 PA9/PA10 115200 8N1
bme280: chip id 0x60
bme280: init done
[MainEntry] create Sensor_TASK OK
bme280:pressure:1013.xx hPa temperature:25.xx C
```

- `chip id` 不是 0x60 会打印 warning；0x58 可能是 BMP280，压力仍可用，但湿度不可用。
- 持续 `bme280:invalid` 检查 I2C 上拉、地址、PA8/PC9 接线。
- 气压随海拔/天气变化，绝对值应接近当地实际气压；不要用固定期望值判断故障。

### 4.4 PM2.5 `course_pm25`

```text
course_pm25 boot
sensor=pm25 adc=ADC2_CH6 PA6 led=PC8 uart=USART1 PA9/PA10 115200 8N1
[MainEntry] create Sensor_TASK OK
pm25_value:0.xx
```

- 模块需要 5 V 和预热时间；读数会随灰尘/烟雾变化。
- 持续 `pm25_value:invalid` 检查 PA6、PC8 和 ADC。
- 用示波器可检查 PC8 约 10 ms 周期、低电平约 280 µs 的脉冲；本轮未做。

## 5. 验收建议

| 项目 | 通过条件 |
| --- | --- |
| 启动 | 115200 串口出现对应 `course_* boot` 和 `uart=USART1 PA9/PA10 115200 8N1` |
| 任务 | 出现 `[MainEntry] create Sensor_TASK OK`，之后周期打印 |
| 数据 | 不出现 `invalid`；数值随物理量变化，且在合理范围内 |
| 稳定性 | 连续运行 ≥10 分钟无 panic/watchdog/复位 |
| 独立性 | 每个 BIN 只打印自己的传感器日志，不出现其他传感器前缀 |
| 气压 | BME280 ID 0x60（或明确记录 0x58），压力约为当地大气压 |

## 6. 明确未执行的操作

- 未把任何 BIN 写入 Flash；
- 未连接 Jetson、CH340、USB-TTL、ISP 或传感器；
- 未复位/擦除/解保护；
- 未打开 COM 口、未抓取串口日志；
- 未用万用表/示波器测量电压或时序。

因此本交付的 `hardware_tested` 为 **false**，`flash_approved` 为 **false**。
