# 任务6 光照、可燃气体、气压、PM2.5 构建与核验报告

本报告记录初次构建时的工程与静态检查。后续固件修正和实板现象见 [固件版本说明](firmware/README.md)。

## 1. 结论

在独立工作树 `/home/chest/ohos-task6-course` 中，使用 `exp_2/task2/附件` 的真实课程 `vendor/device`，完成了四个独立 OpenHarmony / LiteOS-M 产品的编译、链接和静态核验：

| 产品 | 传感器 | BIN 大小 | BIN SHA-256 | 构建 | 静态核验 |
| --- | --- | ---: | --- | --- | --- |
| `course_light` | 光照度 | 149,172 B | `e993505a9d8262830668469a61b7b57a39f2d45d69855810cb43e784f21f5954` | 退出 0，`0:00:13` | 33/33 |
| `course_gas` | 可燃气体 | 149,180 B | `c5db5b9262f9580ff96ce76a0b2f35acb668c96acc81c1c6bbec557a015f9ab2` | 退出 0，`0:00:10` | 33/33 |
| `course_bme280` | 气压 | 153,740 B | `accfa056f8d65a7787aeae1065747711dff442e7fb08ce8110ee0e7ebebd63d1` | 退出 0，`0:00:13` | 39/39 |
| `course_pm25` | PM2.5 | 149,412 B | `9d3fbcbeddbbc47bcc363e293d7353ca9009de28433a4c10897fc2f479bed4af` | 退出 0，`0:00:11` | 35/35 |

源码级检查 7/7 通过；`ALL_PASSED=True`（见 `logs/verify_all.json`）。

- **没有操作硬件**：未连接、烧录、擦除、解保护、复位、供电或读写串口/传感器。
- `flash_approved=false`、`hardware_tested=false`。
- 原始 `~/ohos`、`exp_2/task2/附件`、其他代理的 `~/ohos-task3-*`、`~/ohos-task4-*` 目录均未被写入或删除。
- 原始 `vendor/hihope/HIHOPE-HH-SLHSP104` 课程产品、`demo/led_demo` 未被修改；新增内容全部在 `exp_3/task6/src-course` 和隔离树中。

## 2. 输入与隔离边界

### 2.1 课程文档

四个 docx 位于：

```text
实验3/任务6--智能小车数据采集能力实现--光照、可燃气体、气压、PM2.5数据采集/
├── 08.AT32芯片外设驱动_车身传感器之光照度数据采集.docx
├── 10.AT32芯片外设驱动_车身传感器之可燃气体数据采集.docx
├── 11.AT32芯片外设驱动_车身传感器之气压数据采集.docx
└── 12.AT32芯片外设驱动_车身传感器之PM2.5数据采集.docx
```

按任务要求使用 **zip + XML** 读取，不依赖 Word/COM：`tools/extract_docx.py` 读取 `word/document.xml`，按段落和表格单元格提取；`tools/extract_media.py` 读取 `word/media/*`。提取文本保存在 `docs/*.txt`，原理图图片保存在 `docs/media/`。

### 2.2 课程支持包

```text
exp_2/task2/附件/vendor   603 个文件
exp_2/task2/附件/device   195 个文件
合计                      798 个文件
```

隔离树首次创建时从 `~/ohos` 复制 OpenHarmony 源码（排除 `out/`、`.repo/`、`.git/`、`vendor/`、`device/`），然后**只**安装上述附件中的 `vendor/device`。`01_prepare_workspace.sh` 每次刷新都会重新安装附件并立即重新应用两处平台修复，避免课程包覆盖修复。

### 2.3 新增源码

`src-course/` 共 38 个文件：

```text
vendor/hihope/HIHOPE-HH-SLHSP104/demo/sensor_adc/   # 共用 ADC2 初始化/读取
vendor/hihope/HIHOPE-HH-SLHSP104/demo/light_ill/    # 光照 demo
vendor/hihope/HIHOPE-HH-SLHSP104/demo/gas/          # 可燃气体 demo
vendor/hihope/HIHOPE-HH-SLHSP104/demo/bme280/       # 气压 demo + 最小 I2C 主机
vendor/hihope/HIHOPE-HH-SLHSP104/demo/PM25/         # PM2.5 demo
vendor/task6/course_light/                           # 独立产品包装
vendor/task6/course_gas/
vendor/task6/course_bme280/
vendor/task6/course_pm25/
```

四个产品都复用课程 `device/board/hihope/slhsp104`、`device/soc/artery` 和 LiteOS-M 内核；只链接各自的 demo，不链接 `led_demo`，所以四个镜像互不包含其他传感器的代码。

## 3. 引脚与数据来源

### 3.1 引脚/通道

| 功能 | 网络/信号 | MCU 引脚 | 外设 | 课程依据 |
| --- | --- | --- | --- | --- |
| 光照度 | LDR_ADC1 | PA5 | ADC2_IN5 | doc08：`GPIO_PINS_5`、`ADC_CHANNEL_5` |
| 可燃气体 | MQ-2 AOUT | PA4 | ADC2_IN4 | doc10：`gas_init()` 的 `GPIO_PINS_4` |
| 气压 | I2C SCL / SDA | PA8 / PC9 | I2C3，BME280 0x76 | doc11：`GPIOA PIN8`、`GPIOC PIN9` |
| PM2.5 | VO_ADC / LED PWM | PA6 / PC8 | ADC2_IN6 / GPIO 输出 | doc12：`GPIOA PIN6`、`GPIOC PIN8` |
| 日志 | USART1 TX / RX | PA9 / PA10 | USART1，115200 8N1 | 与任务3串口状态版对齐；课程原始控制台是 USART2 PD5/PD6 |

### 3.2 课程文档中的不一致

**可燃气体**：doc10 的 `gas_init()` 把 PA4 配成模拟输入，但 `gas_get_data()` 读取 `ADC_CHANNEL_5`（与光照示例相同），两者矛盾。AT32F403A 上 PA4 对应 ADC2_IN4、PA5 对应 ADC2_IN5；同一份文档不可能同时把气体接在 PA4 又读 PA5。本实现以初始化引脚为准：**PA4 / ADC2_IN4**。该选择不引入第二个引脚、不引入标定常数，并在 `gas.c` 注释和本报告中明确记录。

**PM2.5**：doc12 的 `pm25_get_data()` 调用了未定义的 `get_sensors_value()`，且 `pm25.h` 的 include guard 写成 `#define ___PM25_H__`。本实现使用统一的 `sensor_adc_read()`，保留课程给出的通道、GPIO 时序和换算公式。

**气压**：doc11 的 BME280 代码把校准值声明为 `uint32_t`，并把 I2C 地址以 `(addr << 1)` 传给官方 `i2c_application`。本实现按 Bosch 数据手册使用有符号 16 位校准值，并把 8 位地址 `0xEC` 传给 AT32 的 `i2c_7bit_address_send()`；静态反汇编已核对 `movs r2, #236 ; 0xec`。

**引脚复用提示**：课程 MCU 原理图页（doc08 的 image6）把 PA4–PA7 标成 SPI1_CS/SCLK/MISO/MOSI，而四份传感器文档又把 PA4/PA5/PA6 当作 ADC2_IN4/5/6。两者不能同时占用同一组引脚。本实现严格按传感器文档的引脚，不配置 SPI1；上板前需按底板实际丝印/跳线确认传感器走线，见 `HARDWARE_REQUIREMENTS.md`。

### 3.3 数据换算

| 传感器 | 换算 | 说明 |
| --- | --- | --- |
| 光照度 | `adc / 4095 * 100`，输出 `%` | 课程公式，表示 ADC 比例；不是标定 lux |
| 可燃气体 | `adc / 4095 * 100`，输出 `%` | 课程公式，表示 ADC 比例；不是标定 ppm |
| PM2.5 | `0.17 * adc - 0.1`，输出 `ug/m3` | 课程公式；LED 低 280 µs、采样、23 µs 后高、等 9,680 µs |
| 气压 | Bosch BME280 补偿公式，输出 `hPa` | 16x 过采样、IIR 16、0.5 ms standby、normal 模式 |

ADC 读取失败时返回哨兵值，主程序打印 `light:invalid` / `gas_value:invalid` / `pm25_value:invalid`，不会把失败值当成有效测量。

## 4. 实现要点

### 4.1 独立产品

每个产品目录包含 `config.json`、`BUILD.gn`、`ohos.build` 和 `kernel_configs/debug.config`。`config.json` 除 `product_name` 外与课程 `HIHOPE-HH-SLHSP104` 完全一致；`BUILD.gn` 通过 `at32f4xxx_firmware` 链接 `bootstrap`、`broadcast` 和对应的 demo 库。四个 demo 库都以 `-Wl,--whole-archive` 进入镜像，保证 `APP_FEATURE_INIT` 入口不被丢弃。

### 4.2 堆边界修复

`device/soc/artery/at32f4xx/liteos_m/include/target_config.h`：

```diff
-#define LOSCFG_SYS_HEAP_SIZE                                200*1024
+#define LOSCFG_SYS_HEAP_SIZE                                ((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))
```

四个镜像的堆范围：

| 产品 | `__heap_start` | `__heap_end` | 堆大小 |
| --- | --- | --- | ---: |
| `course_light` | `0x200018f0` | `0x20016000` | `0x14710` = 83,728 B |
| `course_gas` | `0x200018f0` | `0x20016000` | `0x14710` = 83,728 B |
| `course_bme280` | `0x20001920` | `0x20016000` | `0x146e0` = 83,680 B |
| `course_pm25` | `0x200018f0` | `0x20016000` | `0x14710` = 83,728 B |

`__heap_lenth` 与 `__heap_end - __heap_start` 逐产品相等；`OsMemSystemInit` 反汇编显示 `subs r2, r2, r0` 后调用 `LOS_MemInit`，函数内没有固定 `0x32000` 常量。

### 4.3 USART1 日志

`at32f403a_407_board.h`：

```c
#define PRINT_UART USART1
#define PRINT_UART_CRM_CLK CRM_USART1_PERIPH_CLOCK
#define PRINT_UART_TX_PIN GPIO_PINS_9
#define PRINT_UART_RX_PIN GPIO_PINS_10
#define PRINT_UART_GPIO GPIOA
#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK
#define PRINT_UART_BAUDRATE 115200
```

`at32f403a_407_board.c` 的 `uart_print_init()`：

1. 开 USART1 和 GPIOA 时钟，`usart_reset(USART1)`；
2. PA9 配成复用推挽输出；
3. PA10 配成**输入上拉**，接收器显式关闭；
4. 115200、8 数据位、1 停止位、无校验、无流控；
5. `fputc()` 逐字节调用轮询 `Usart1_send_byte()`，无 DMA、无 USART2 中断。

反汇编核对：`uart_print_init` 使用 `0x40013800`（USART1）和 `0x40010800`（GPIOA），TX 掩码 `0x200`、RX 掩码 `0x400`，`usart_receiver_enable` 的实参为 0；`fputc` 调用 `Usart1_send_byte`。镜像中 `Usart2_send_byte` 不存在，`USART2_IRQHandler` 只有启动文件的弱默认符号（类型 `W`）。

### 4.4 ADC

`sensor_adc.c` 统一配置 ADC2：独立模式、12 位右对齐、单通道、非连续、非扫描、软件触发；使能后做校准初始化/启动，再等待校准完成。每次读取设置通道和 28.5 周期采样时间，软件触发并带 1,000,000 次循环超时；超时返回 `0xFFFF` 哨兵。

### 4.5 BME280 / I2C

`i2c_application.c` 是从 AT32F403A/407 官方 `i2c_application` 轮询路径裁剪出的最小 7 位主机实现，只保留 `i2c_memory_read`、`i2c_memory_write` 及其等待/地址/停止辅助函数；DMA、中断、从机和 10 位地址路径均未引入。

- `i2c_lowlevel_init()`：PA8/PC9 复用开漏、上拉，I2C3 100 kHz，7 位地址模式。
- BME280 复位 `0xE0=0xB6`，读 ID `0xD0`，读 24 字节校准 `0x88..0x9F`，配置 `0xF2=0x05`、`0xF5=0x10`、`0xF4=0xB7`，100 ms 后读 `0xF7..0xFC`。
- 初始化等待使用 `dwt_delay_ms()`（10 ms 复位、100 ms 启动），因为 `bme280_init()` 在 `APP_FEATURE_INIT` 阶段、`LOS_Start()` 之前运行；此时 `osDelay()` 走弱 `HalDelay()`，该函数为空，不会真正延时。线程循环中的 1 s 周期仍在调度器启动后使用 `osDelay()`。
- 地址字节为 `0x76 << 1 = 0xEC`；读地址由 `i2c_7bit_address_send()` 置最低位为 `0xED`。
- 校准值为 `int16_t`（T2/T3/P2..P9），T1/P1 为 `uint16_t`；使用 `int32_t t_fine` 和 double 补偿。
- 如果校准值全 0/全 0xFF 或 I2C 失败，`bme280_calib_valid=0`，`bme280_read()` 返回 -1，主程序打印 `bme280:invalid`，不输出伪造气压。
- 芯片 ID 不是 0x60 时打印 warning 但继续（BMP280 0x58 共用压力/温度寄存器）；ID 读失败则停止。

### 4.6 PM2.5

`pm25_init()` 配置 PA6 模拟输入、PC8 推挽输出并先置高（LED 灭）。`pm25_get_data()`：

```text
PC8 = 0
dwt_delay_us(280)
adc = sensor_adc_read(ADC_CHANNEL_6)
dwt_delay_us(23)
PC8 = 1
dwt_delay_us(9680)
return 0.17 * adc - 0.1
```

`dwt_delay_us()` 由 `at32_board_init()` 中的 `dwt_delay_init()` 校准；`main()` 在 `OHOS_SystemInit()` 之前调用 `at32_board_init()`，应用线程启动时 DWT 已初始化。反汇编核对了 PC8 掩码 `0x100`、延时 280/23/9680、ADC 通道 6 和换算常数。

## 5. 构建与核验结果

### 5.1 环境

| 项目 | 值 |
| --- | --- |
| 系统 | Ubuntu 24.04.3 LTS（WSL2，`6.6.87.2-microsoft-standard-WSL2`） |
| Python | Conda `jetson`，3.10.20 |
| ARM GCC | `arm-none-eabi-gcc 10.3.1 20210824`（GNU Arm Embedded 10.3-2021.10） |
| GN / Ninja | GN `2021 (1cdd270b)` / Ninja `1.11.0` |
| 源码 | `~/ohos` 已配置 OpenHarmony 4.1 工作树；课程产品配置声明 OpenHarmony 3.2 / 3.0.0 |
| 隔离树 | `/home/chest/ohos-task6-course`，约 6.5 GB |
| ccache | `CCACHE_DISABLE=1`，构建日志中命中/未命中均为 0 |

### 5.2 构建命令

```bash
cd /home/chest/ohos-task6-course

export PATH="$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1

for p in course_light course_gas course_bme280 course_pm25; do
  "$HOME/miniconda3/envs/jetson/bin/python" build.py \
    --python-dir "$HOME/miniconda3/envs/jetson/bin" \
    --product-name "$p" --ccache --no-prebuilt-sdk
done
```

每个产品日志末尾均为 `build success`、`BUILD_EXIT_CODE=0`。四个构建均为 836/836 目标完成；课程/上游已有的 HDF、HUks、syscap 依赖警告仍存在，但不阻断构建，也没有来自本轮新增源码的 warning/error。

### 5.3 镜像大小

| 产品 | text | data | bss | dec | BIN |
| --- | ---: | ---: | ---: | ---: | ---: |
| `course_light` | 147,728 | 1,432 | 5,984 | 155,144 | 149,172 |
| `course_gas` | 147,736 | 1,432 | 5,984 | 155,152 | 149,180 |
| `course_bme280` | 152,296 | 1,432 | 6,032 | 159,760 | 153,740 |
| `course_pm25` | 147,968 | 1,432 | 5,984 | 155,384 | 149,412 |

### 5.4 静态核验

`04_verify.py` 使用同一套 ARM binutils，逐产品检查：

- BIN 非空、≤1000 KiB；ELF 为 ARM；硬浮点 ABI `Tag_ABI_VFP_args: VFP registers`；
- 初始 SP `0x20018000`，8 字节对齐；复位向量 Thumb、位于镜像内；
- 必需符号存在，其他传感器的符号不存在（四个镜像互相独立）；
- 堆边界符号与 `__heap_lenth` 一致，`OsMemSystemInit` 读取两端边界且无固定 200 KiB 常量；
- `uart_print_init` 使用 USART1/GPIOA，不使用 USART2；`fputc` 调用 `Usart1_send_byte`；`Usart2_send_byte` 不存在；
- 各产品反汇编中的 ADC 通道、PM2.5 延时/PC8 操作、BME280 I2C 地址 `0xEC`；
- BIN 中预期的启动/日志字符串存在，LED demo 字符串不存在。

结果：`course_light` 33/33、`course_gas` 33/33、`course_bme280` 39/39、`course_pm25` 35/35；源码检查 7/7。完整机器可读结果在 `logs/*.verify.json` 和 `logs/verify_all.json`。

## 6. 复现

```bash
bash /mnt/e/project_jetsonSmartCar/exp_3/task6/scripts/00_reproduce.sh
```

只做构建和静态核验，不接触硬件。脚本先准备/刷新隔离树，重新安装课程附件，自动应用两处修复，只清理本任务的四个输出目录，再重编、核验、记录环境。

单独执行补丁（在隔离树根目录）：

```bash
patch -p1 --binary < /mnt/e/project_jetsonSmartCar/exp_3/task6/patches/0001-liteos-heap-size-from-linker.patch
patch -p1 --binary < /mnt/e/project_jetsonSmartCar/exp_3/task6/patches/0002-uart1-pa9-pa10-log.patch
```

课程文件是 CRLF，因此 `patch` 需要 `--binary`；`02_apply_platform_fixes.py` 是实际使用的幂等应用脚本，带原始 SHA 和多处标记校验。`02a/02b` 自测脚本分别验证修复脚本和两个补丁。

## 7. 与旧产物/其他目录的边界

- 隔离树是 `~/ohos-task6-course`，不是 `~/ohos`；构建日志中的路径可核对。
- 未修改/覆盖 `exp_2/task2/附件`、`exp_2/task3`、`exp_2/task4` 的任何文件。
- 只删除过 `out/slhsp104/course_light`、`course_gas`、`course_bme280`、`course_pm25` 四个本任务目录（`03a_clean_task6_outputs.sh` 有前缀检查），没有清理整个 `out/`。
- 原始课程 `HIHOPE-HH-SLHSP104` 产品和 `led_demo` 仍在隔离树中，未被修改或链接进这四个镜像。

## 8. 未验证项与风险

1. **未上板**：没有烧录、复位、供电、串口抓取或传感器读取；所有结论都是主机侧静态结果。
2. **SHA 的字节级复现**：OpenHarmony 的 `hal_sys_param` 会把 `ohos_build_time` 编进镜像，所以每次重新构建的 BIN 字节可能不同；本报告记录的是本目录现有 BIN 的 SHA。源码、编译选项和静态核验可复现，但逐字节复现需要额外固定构建时间。
3. **气体通道**：课程文档存在 PA4 初始化/CH5 读取的矛盾；本实现选 PA4/CH4，若实际硬件把 MQ-2 AOUT 接到 PA5，需要改 `GAS_ADC_CHANNEL` 和 `GAS_ADC_PIN` 后重编。上板前必须用原理图/万用表确认。
4. **模拟电压**：MQ-2 AOUT 和 GP2Y1010AU0F VO 的输出范围必须确认不超过 AT32 ADC 的 3.3 V；必要时加分压/限幅。详见 `HARDWARE_REQUIREMENTS.md`。
5. **数据标定**：光照/气体百分比是 ADC 比例，不是 lux/ppm；PM2.5 公式是课程给定换算，未做现场标定。
6. **I2C 实现**：`i2c_application.c` 是从官方轮询代码裁剪的最小实现，未在实板验证 BME280 时序；上板时需先看 ID/`bme280:init done` 日志。
7. **PM2.5 时序**：280/23/9680 µs 依赖 DWT 校准和实际主频；未用示波器测量。
8. **USART1 RX**：本构建只做日志，PA10 为输入且接收器关闭；不能作为双向命令串口使用。
9. **固件容量**：四个 BIN 均在 154 KB 以内，低于 AT32F403A 的 256 KB Flash；但未在实际芯片上做整片擦写/校验。
