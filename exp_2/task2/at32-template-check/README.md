# AT32 官方裸机模板编译核验

后续已转向保留 OpenHarmony 的适配路线，官方 `at32f403a_demo` 已完成本机构建：见 [公开支持包与接入记录](OPENHARMONY_ADAPTATION.md)、[工具链核对及独立故障记录](TOOLCHAIN_AUDIT.md)。下文的 BIN 表格均为较早的裸机构建结果，与后续 OpenHarmony 产物分开保存，均尚未烧录小车。

## 本次结果

已使用 Windows Git 下载雅特力官方固件库，再在 WSL Ubuntu 中使用 ARM GCC 13.2.1 编译官方 AT-START-F403A 模板。随后另外构建了 UART Hello World 校验程序。没有新增 PC1 闪灯程序，也没有修改原有 OpenHarmony 源码或官方模板源文件。

- 来源：[ArteryTek/AT32F403A_407_Firmware_Library](https://github.com/ArteryTek/AT32F403A_407_Firmware_Library)。
- 固定提交：`29f8bfd95b190fa38070d2e0fbbb9f3871b0b3f5`。
- 工程：`project/at_start_f403a/templates/at32_ide`。
- 按官方 `.project` 的链接资源列表编译全部源文件；复用官方启动文件及 `AT32F403AxG_FLASH.ld`。
- 芯片宏：官方模板默认的 `AT32F403AVGT7`，尚未确认与实物的完整芯片后缀一致。
- 本次是命令行构建，未运行 AT32 IDE；提供的脚本按官方工程清单、芯片宏、ARM/FPU 参数、链接脚本及 newlib 配置执行编译和链接，不声明与 IDE 的全部构建选项逐字节一致。

| 检查 | 实际结果 |
| --- | --- |
| 编译、链接、生成 ELF/HEX/BIN | 成功 |
| ELF 架构 | ARM，Cortex-M4 / ARMv7E-M，Thumb，硬浮点 ABI |
| BIN 大小 | 9,576 字节 |
| Flash 基址 | `0x08000000` |
| 初始栈指针 | `0x20018000` |
| Reset 向量 | `0x08001305`，Thumb 地址位正确，位于镜像范围内 |
| BIN SHA-256 | `430f9a3834bedefd75199a8f431b286ba359e97b8881800c67f0e14da72e34b7` |
| 编译输入文件前后 SHA-256 | 一致 |
| 实板烧录、启动及功能验证 | 未执行 |

原始构建日志、完整命令、输入文件指纹、静态检查与镜像位于本目录的 `artifacts/`。该目录为生成产物，不纳入 Git。

## UART 校验镜像

`uart_smoke_test.c` 替代原模板的 `main.c`，并排除官方开发板 BSP 和外部时钟初始化代码；仍复用官方启动代码、驱动及链接脚本。使用复位后的内部 HICK 时钟，仅配置 PA9 / USART1 发送端，启动打印 `TASK2 UART SMOKE TEST: Hello World`，随后约每秒打印 `TASK2 UART SMOKE TEST: alive`。不初始化电机引脚或 LED。它会替换底盘原应用，不保留原小车控制功能。

| 检查 | 实际结果 |
| --- | --- |
| 编译、链接、ELF/HEX/BIN 静态检查 | 成功；不等于实板通过 |
| BIN 大小 | 3,044 字节 |
| Flash 基址 / 初始 SP / Reset 向量 | `0x08000000` / `0x20018000` / `0x0800025d` |
| BIN SHA-256 | `483a0a8d8b1be99eb096bbe1d32961463ff57fb69da661623abc140edc76d01d` |
| 镜像、日志、构建清单 | `artifacts/uart-smoke/` |
| 芯片完整型号、Flash 备份、烧录、串口输出验证 | 未完成 |

该镜像仍使用模板的 `AT32F403AVGT7` 宏及 1 MB Flash / 96 KB RAM 链接布局。烧录前必须根据实物和 Bootloader ID 确认型号及容量，不能由编译通过反推匹配。

## 与课程附件的对应关系

这个固件库提供芯片驱动、官方开发板 BSP、启动代码和裸机模板。它没有提供课程产品 `HIHOPE-HH-SLHSP104`，因此编译成功不代表已经补齐课程 `附件/Template`，也不代表完成了 OpenHarmony 编译。

原样模板存在已查明的板级差异：

| 项目 | 官方模板 | 课程小车资料 |
| --- | --- | --- |
| LED | PD13、PD14、PD15 | PC1 |
| PD14、PD15 | 被初始化为 LED 输出，并交替切换 | 电机引脚，见 `exp_2/task4/src-motor/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c` |
| PA0 | 按键输入及外部中断 | 电机引脚之一 |
| 时钟 | 默认外部 8 MHz 晶振，经 PLL 配至 240 MHz | 课程原理图 Y2 标注 8 MHz；未测实物 |
| 打印 | USART1，PA9/PA10，115200 | 课程原理图 PA9/PA10 经 R65/R69 接 CH340_RX/TX；板端映射尚待 Bootloader 响应确认 |
| 内存 | 1 MB Flash、96 KB RAM | 完整芯片型号与选项字节配置尚未读取 |

原样镜像不能作为已适配小车的待烧录固件。下一步应先核对板级接口及恢复方式，再使用匹配的配置生成镜像，最后进入 task2 的 1.2.3 下载、校验和复位验证阶段。当前搜索范围内尚未找到可恢复用的 `iCar.bin`，也尚未从芯片读取完整 Flash 备份。

板级原理图依据：`exp_2/task4/media/16.机器人外设之电机转动/media/image7.png`。2026-11-24 用户断开设备后，工作限制为本机准备，不再重连或执行板端操作。离线工具、只读识别脚本和后续门槛见 [本机准备清单](LOCAL_PREPARATION.md)。

## 复现

本次下载时显式关闭 Git 代理，使用 Windows Git。下面命令适用于当前 Windows PowerShell 环境；下载目录已经存在时直接复用，不要覆盖其他人的工作目录。

```powershell
$sdkCheckout = Join-Path $env:TEMP 'jetson-at32-official-sdk'
git -c http.proxy= -c https.proxy= -c http.https://github.com.proxy= clone --depth 1 --filter=blob:none --no-checkout https://github.com/ArteryTek/AT32F403A_407_Firmware_Library.git $sdkCheckout
git -C $sdkCheckout -c http.proxy= -c https.proxy= -c http.https://github.com.proxy= sparse-checkout set --no-cone '/libraries/cmsis/cm4/' '/libraries/drivers/' '/project/at_start_f403a/templates/' '/project/at32f403a_407_board/' '/LICENSE'
git -C $sdkCheckout -c http.proxy= -c https.proxy= -c http.https://github.com.proxy= checkout 29f8bfd95b190fa38070d2e0fbbb9f3871b0b3f5
```

在 WSL 中执行：

```bash
~/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_2/task2/at32-template-check/build_template.py \
  --sdk /mnt/c/Users/chest/AppData/Local/Temp/jetson-at32-official-sdk \
  --output ~/ohos-research/at32-official-template-build
```

需要已安装 `git`、`gcc-arm-none-eabi`、newlib（包含 `nano.specs` 和 `nosys.specs`）。构建脚本只编译并检查镜像，不包含串口、擦除、烧录或复位操作。

单独构建 UART 校验镜像：

```bash
~/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_2/task2/at32-template-check/build_template.py \
  --sdk /mnt/c/Users/chest/AppData/Local/Temp/jetson-at32-official-sdk \
  --output ~/ohos-research/at32-uart-smoke-build \
  --uart-smoke-test
```
