# 任务三 LED 使用课程 vendor/device 重编译报告

> **后续审计（2026-12-08）**：本报告中的 `firmware/course_led.bin` 是修复前版本，存在 200 KiB 堆越界（详见 `logs/course_led.memory-audit.log`），**禁止烧录**。最小修复版为 `firmware/course_led_heapfix.bin`，见 `COURSE_LED_HEAPFIX.md`。本文原 18/18 仅为构建/链接检查，不构成可烧录结论。

## 1. 结论

已使用课程附件中的真实 `vendor/device`，在独立隔离的 WSL 工作树中重新编译任务三 LED 固件，未修改用户原始 `~/ohos` 源码，未操作硬件。

| 项目 | 结果 |
| --- | --- |
| 产品 | `HIHOPE-HH-SLHSP104` |
| 板级 | `hihope/slhsp104` |
| SoC | `artery/at32f4xx` |
| 内核 | LiteOS-M |
| 构建结果 | `835/835`，退出码 `0`，耗时 `0:00:13` |
| 新固件 | `firmware/course_led.bin` |
| 新固件大小 | `148,780` 字节 |
| 新固件 SHA-256 | `d767fc05dcc9ab8c4e4c80af68e4e74d4f8d8738a73fbb87a16ac60bcb45e427` |
| 旧固件 | `firmware/car_led.bin`，保留原文件 |
| 旧固件大小 / SHA-256 | `135,320` 字节 / `0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c` |
| 硬件操作 | 无（未连接、未烧录、未复位、未读写串口） |

静态检查 **18/18 通过**，详见 `logs/course_led.check.json`。这是主机侧编译与静态核验结果，不代表已经上板验证。

## 2. 输入来源与隔离边界

### 2.1 课程附件

本次构建只使用任务二交付的真实课程支持包：

- `exp_2/task2/附件/vendor`
- `exp_2/task2/附件/device`

隔离树中的这两个目录与上述附件逐文件、逐字节一致：

- vendor：603 个文件
- device：195 个文件
- 合计 798 个文件
- vendor+device 树 SHA-256：`204c9b0ca93fca8d08af1dbfdb271449bb4767e00fad9b74305d0238b25eb72c`

### 2.2 LED 源码的选择

课程附件已经包含完整的任务三 LED 实现：

```text
vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/
├── BUILD.gn
├── bsp_led.c
├── bsp_led.h
└── main.c
```

本次直接使用该目录中的源码，未做修改。关键文件 SHA-256：

| 文件 | SHA-256 |
| --- | --- |
| `bsp_led.c` | `b222303e4be6a6f2fc72bc6741c6ca12024c63a122d17177d671d8efa5d39165` |
| `bsp_led.h` | `72a38656081d948b18d8af13081c28b230aa4ce04fc8e5f385f4485b33441c17` |
| `main.c` | `16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1` |
| `BUILD.gn`（led_demo） | `958e42f9e6ea608164b8b8d906cc033c254ff13d5abd8c981bfd75fe07d05fc0` |

仓库中的 `exp_2/task3/src/vendor/hihope/HIHOPE-HH-SLHSP104/demo/thread_demo` **没有被本次构建使用，也没有被修改**。该目录是从文档摘录出的不完整片段：`bsp_led.c` 缺少自身头文件包含、`main.c` 缺少包含和函数声明，且 `demo/BUILD.gn` 指向 `led_demo:led_demo` 而实际目录名是 `thread_demo`，无法作为完整构建目标使用。课程附件里的 `demo/led_demo` 是同一任务逻辑的完整版本，因此以附件为准。

### 2.3 独立工作树

```text
/home/chest/ohos-task3-course
```

创建方式：

1. 从 `/home/chest/ohos` 复制 OpenHarmony 源码，但排除共享的 `out/`、`.repo/` 以及当前安装的 `vendor/`、`device/`；
2. 将 `exp_2/task2/附件/vendor`、`.../device` 安装到隔离树的 `vendor/`、`device/`；
3. 所有生成物只写入 `~/ohos-task3-course/out/`。

原始 `~/ohos` 只被读取，未写入。构建日志中的路径全部位于 `/home/chest/ohos-task3-course`，没有使用 `/home/chest/ohos/out`。

## 3. 编译过程

### 3.1 环境

| 项目 | 版本 / 路径 |
| --- | --- |
| 系统 | Ubuntu 24.04.3 LTS（WSL2，内核 `6.6.87.2-microsoft-standard-WSL2`） |
| Python | `3.10.20`，Conda 环境 `jetson` |
| ARM GCC | `arm-none-eabi-gcc 10.3.1 20210824`（GNU Arm Embedded 10.3-2021.10） |
| OpenHarmony 源码 | `~/ohos` 中已配置源码树；任务二文档将其描述为 OpenHarmony 4.1 |
| 课程产品配置 | `config.json` 声明 `ohos_version: OpenHarmony 3.2`、`version: 3.0` |
| 隔离树 | `/home/chest/ohos-task3-course`，复制后约 6.4 GB |

### 3.2 命令

```bash
cd /home/chest/ohos-task3-course

export PATH="$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1

"$HOME/miniconda3/envs/jetson/bin/python" build.py \
  --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name HIHOPE-HH-SLHSP104 \
  --ccache --no-prebuilt-sdk
```

说明：

- 命令保留了任务书中的 `--ccache --no-prebuilt-sdk`；
- 同时设置 `CCACHE_DISABLE=1`，因此 ccache 实际未读写缓存（构建日志中 cache hit/miss 均为 0），结果不依赖其他代理的缓存；
- 没有修改产品 `config.json`，没有裁剪 XTS、security、updater 等课程配置中的组件；
- 没有修改 `device/`、`vendor/` 中的任何课程文件。

### 3.3 结果

```text
[835/835] STAMP obj/build/core/gn/images.stamp
[OHOS INFO] HIHOPE-HH-SLHSP104 build success
[OHOS INFO] Cost time:  0:00:13
BUILD_EXIT_CODE=0
```

- 编译器 `error:`：0 条
- 编译器 `warning:`：0 条
- 构建系统提示：`target_cpu` 使用默认值、一个 GN `--args` 参数无效果、若干依赖校验提示；均未阻断构建。
- 完整日志：`logs/course_full_build.log`
- 构建摘要：`logs/course_led.build-summary.txt`

## 4. 固件静态核验

### 4.1 镜像头

| 检查 | 结果 |
| --- | --- |
| 格式 | ARM Cortex-M firmware |
| 初始 MSP | `0x20018000`（96 KiB RAM 顶端） |
| 复位向量 | `0x0800c4bd`（Thumb） |
| 复位处理入口 | `0x0800c4bc` |
| 镜像内复位入口 | 在 `0x08000000 + 148780` 范围内 |
| ELF 机器类型 | ARM |

### 4.2 链接符号

使用未剥离的 `unstripped/bin/HIHOPE-HH-SLHSP104` 核验：

| 符号 | 地址 | 说明 |
| --- | --- | --- |
| `bsp_led_init` | `0x08002274` | LED 初始化 |
| `bsp_led_on` | `0x080022b4` | 点亮 |
| `bsp_led_off` | `0x080022f0` | 熄灭 |
| `LED_Task` | `0x0800232c` | 500 ms 翻转任务 |
| `VTask_Create` | `0x08002370` | 线程创建封装 |
| `MainEntry` | `0x08002408` | `APP_FEATURE_INIT` 入口 |
| `gpio_bits_set` | `0x0800cdc8` | GPIO 置位 |
| `gpio_bits_reset` | `0x0800cdd0` | GPIO 复位 |
| `osDelay` | `0x08003086` | CMSIS 延时 |

### 4.3 行为核验

`LED_Task` 的反汇编显示：

```text
bl  bsp_led_on
bl  printf                 ; "led on"
mov r0, #500
bl  osDelay
bl  bsp_led_off
bl  printf                 ; "led off"
mov r0, #500
bl  osDelay
b   LED_Task+0x10          ; 循环
```

`target_config.h` 中 `LOSCFG_BASE_CORE_TICK_PER_SECOND = 1000`，所以 `osDelay(500)` 为 500 ms；亮、灭各 500 ms。

`MainEntry` 的反汇编显示：

```text
bl  bsp_led_init
...
mov r2, #1024              ; stack size
mov r3, #24                ; osPriorityNormal
bl  VTask_Create           ; "LED_Task"
```

### 4.4 PC1 / GPIOC 核验

- `GPIOC` 基地址：`0x40011000`
- `GPIO_PINS_1`：掩码 `2`（bit 1，即 PC1）
- `bsp_led_on`：`gpio_bits_set(0x40011000, 2)`
- `bsp_led_off`：`gpio_bits_reset(0x40011000, 2)`
- `bsp_led_init`：配置后 `gpio_bits_reset(0x40011000, 2)`
- `led_gpio_config`：调用 `crm_periph_clock_enable` 开启 GPIOC 时钟，再调用 `gpio_init(0x40011000, ...)` 配置输出

因此链接结果对应任务要求：**PC1 高电平点亮、低电平熄灭**。

### 4.5 链接与字符串

- `libs/libled_demo.a` 包含 `bsp_led_init`、`bsp_led_on`、`bsp_led_off`、`LED_Task`、`MainEntry`；
- 固件链接命令包含 `./libs/libled_demo.a`；
- 打包后的 `course_led.bin` 中存在 `led on`、`led off`、`LED_Task` 字符串；
- `LED_Task` 中引用的字符串地址为 `0x0801c6cc`、`0x0801c6d4`，与镜像字符串偏移一致。

注意：`bin/HIHOPE-HH-SLHSP104.map` 会被独立的 kernel 链接覆盖，实际是 kernel map，不包含应用符号；因此符号核验使用 `unstripped/bin/HIHOPE-HH-SLHSP104`，不要用该 map 判断 LED 是否链接。

## 5. 交付物

```text
exp_2/task3/
├── COURSE_LED_REBUILD.md              # 本报告
├── SHA256SUMS                         # 交付文件校验和
├── firmware/
│   ├── course_led.bin                 # 本次新固件（交付目标）
│   ├── course_led.hex                 # 同一镜像的 HEX
│   ├── course_led.elf                 # 未剥离 ELF，便于复核
│   ├── car_led.bin                    # 旧固件，原样保留
│   └── README.md
├── logs/
│   ├── course_full_build.log          # 完整构建日志（已去 ANSI 颜色）
│   ├── course_led.build-summary.txt   # 构建与 18 项检查摘要
│   ├── course_led.check.json          # 机器可读检查报告
│   ├── course_led.header.txt          # file/readelf/od/strings
│   ├── course_led.symbols.txt         # nm 符号表
│   ├── course_led.disassembly.txt     # LED 相关反汇编
│   ├── course_led.size.txt            # size 输出
│   ├── build_environment.txt          # 环境与命令
│   └── README.md
└── course_build/
    ├── README.md
    ├── scripts/                       # 隔离、构建、检查、打包脚本
    └── source/
        ├── vendor/hihope/HIHOPE-HH-SLHSP104/  # 与附件一致的完整产品源码
        ├── course_vendor_device.tar.gz        # 本次使用的 vendor/device 快照
        ├── scripts/                           # 脚本副本
        ├── SHA256SUMS
        └── README.md
```

## 6. 复现步骤

前置条件：WSL Ubuntu 中已有配置好的 `~/ohos`、`~/ohos-tools` 和 Conda `jetson` 环境，`exp_2/task2/附件` 存在。

```bash
# 1. 创建隔离树（目标已存在时会拒绝覆盖）
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/01_prepare_isolated.sh

# 2. 编译并写完整日志
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/02_build_course.sh

# 3. 可选：人工检查反汇编
bash /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/03_inspect.sh

# 4. 生成交付物、检查报告和校验和
/home/chest/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/scripts/08_finalize.py

# 5. 校验
cd /mnt/e/project_jetsonSmartCar/exp_2/task3
sha256sum -c SHA256SUMS
```

如果 `~/ohos-task3-course` 已存在，`01` 会停止而不是覆盖；确认该目录可删除后，再由人工清理并重跑，避免误删其他工作树。

## 7. 边界与未验证项

1. **未上板**：没有连接 Jetson、串口、ISP 或开发板；没有烧录、擦除、复位、供电或串口读写。`course_led.bin` 是编译产物，不是已验收的实板固件。
2. **串口路径**：课程 `device` 的板级代码把 `printf` 重定向到 **USART2 + DMA**，不是任务文档中提到的 USART1 PA9/PA10。本次没有抓取串口输出，不能用 `led on/led off` 日志证明实板运行。
3. **版本声明**：课程产品 `config.json` 声明 OpenHarmony 3.2 / version 3.0；实际使用的是 `~/ohos` 中已配置的源码树（任务二文档描述为 OpenHarmony 4.1）。本次构建在该树上成功，但没有把课程包回退到 3.2 验证。
4. **运行时余量**：只做了链接、符号、反汇编和镜像头检查；堆栈、实际 LED 极性、500 ms 节奏和 Flash 容量均未在实板测量。
5. **旧固件**：`car_led.bin` 未被覆盖，仍保持原有大小和 SHA-256；新旧固件是不同构建来源，不能把 `course_led.bin` 当作旧固件的增量更新。
