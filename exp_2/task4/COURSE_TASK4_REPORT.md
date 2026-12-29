# 课程任务 4：电机与编码器固件交付报告

> **2026-12-22 引脚修正：** 可工作 `iCar.bin` 的静态分析证实电机通道为
> TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1/PE9–10（CH1+CH2C），PB10/PB11
> 是普通 GPIO（车头大灯线索）而不是电机 PWM。本文 6.1/10 节中“以原理图为准、
> M2=PB10/PB11、不使用 TMR1”的旧结论已被 `PIN_MAPPING_AND_ALGORITHM.md` 与
> `src-course` 源码取代；正文历史数据保持原样，详见第 12 节。

## 1. 结论摘要

> **2026-12-08 交付后更正：** 当前最新静态镜像是
> `firmware/course_motor_run.bin` / `firmware/course_encoder_run.bin`；
> `*_serial.bin` 存在 TMR2/4/9 OEN 初始化阻断，不能作为最终运行镜像。
> 本文第 1、2、5、7、10 节中的产物、校验与复现数据仍对应
> base / heapfix 历史迭代。详见第 11 节和
> [`REPORT_CORRECTIONS.md`](REPORT_CORRECTIONS.md)。

本轮使用 **真实课程包** `exp_2/task2/附件`（798 个文件）在隔离的 WSL 工作区
`/home/chest/ohos-task4-course` 中完成了两个独立 OpenHarmony / LiteOS-M 产品的编译、链接和静态检查：

| 产物 | 产品名 | 大小 | SHA-256 | 构建结果 |
| --- | --- | ---: | --- | --- |
| `firmware/course_motor.bin` | `course_motor` | 152,060 B | `2b3224d3e09e258958682df14460e2cb56f95ab53a6fa3def3fe94b722eaa254` | 退出 0，静态检查全通过 |
| `firmware/course_encoder.bin` | `course_encoder` | 154,812 B | `18936531bb481e32ad9a00b1d6b50e3f01003a73aec881ea5c2e8e8107e89ae6` | 退出 0，静态检查全通过 |

- **没有操作硬件**：没有连接、烧录、擦除、解保护、复位或串口读写任何设备。
- `flash_approved=false`、`hardware_tested=false`；两个镜像都不是“已实板验收”的固件。
- 旧固件 `firmware/car_motor.bin`、`firmware/car_encoder.bin` **原样保留**，没有覆盖；task2/task3 的旧产物也未改动。
- 电机/编码器引脚按 **原理图** 落地；教程代码与原理图的差异、以及暂定算法，集中记录在
  [`PIN_MAPPING_AND_ALGORITHM.md`](PIN_MAPPING_AND_ALGORITHM.md)。
- 构建未修改 `~/ohos`，也未与其他代理的 `~/ohos-task3-course` 共用目录。

## 2. 交付物

```
exp_2/task4/
├── firmware/
│   ├── course_motor.bin          # 本轮电机固件
│   ├── course_encoder.bin        # 本轮编码器固件
│   ├── car_motor.bin             # 旧固件，保留
│   ├── car_encoder.bin           # 旧固件，保留
│   └── SHA256SUMS.txt
├── artifacts/
│   ├── course_motor/             # BIN/HEX/ELF/MAP/symbols/size
│   └── course_encoder/
├── logs/
│   ├── course_motor.build.log
│   └── course_encoder.build.log
├── src-course/                   # 本轮新增/修改的源码与产品包装
│   ├── device/soc/artery/at32f4xx/bsp/bsp_encoder/
│   ├── vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/
│   ├── vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/
│   ├── vendor/task4/course_motor/
│   ├── vendor/task4/course_encoder/
│   └── prepare_workspace.sh
├── verify_motor.json
├── verify_encoder.json
├── build_summary.json
├── verify_course_firmware.py
├── make_build_summary.py
├── PIN_MAPPING_AND_ALGORITHM.md
└── COURSE_TASK4_REPORT.md        # 本文件
```

`artifacts/*/*.elf` 是未剥离的 ELF，`*.map` 是构建系统生成的 MAP，`*.symbols.txt` 是用
`arm-none-eabi-nm -n` 导出的符号表，`*.size.txt` 是 `arm-none-eabi-size` 结果。

> MAP 说明：课程包的 `device/soc/artery/at32f4xx/liteos_m/BUILD.gn` 把 MAP 文件名硬编码为
> `bin/HIHOPE-HH-SLHSP104.map`，聚合镜像链接可能覆盖它。本交付保留该 MAP，但 **以未剥离 ELF 的符号和
> `.isr_vector` 解析结果为准**（见 `verify_*.json`）。

## 3. 隔离构建环境

### 3.1 为什么隔离

`~/ohos` 是用户已配置的 OpenHarmony 4.1 工作树，里面有 task2 已经接入的课程包和
`out/slhsp104` 构建产物。本轮需要新增目录、GN 目标和两个产品；如果直接写 `~/ohos`，会：

- 修改用户原始源码树；
- 与可能同时工作的其他代理（例如已有的 `~/ohos-task3-course`）争用 `out/`；
- 让“旧固件/旧产物保留”的边界变得不可审计。

因此本轮完整复制 `~/ohos`（排除 `.repo`、`.git`、`out`）到 `/home/chest/ohos-task4-course`，
再覆盖真实课程包的 `device/`、`vendor/` 和本轮 `src-course/`。复制脚本会拒绝把 `~/ohos` 本身当工作区。

### 3.2 真实课程包

- 来源：`exp_2/task2/附件`
- 文件数：798
- 安装到工作区的 `device/`、`vendor/` 后，`vendor/hihope`、`device/board/hihope`、
  `device/soc/artery` 共 121 个文件与 `~/ohos` 中已有版本逐文件一致；本轮再用附件覆盖一次，确保以附件为准。
- 原始 `HIHOPE-HH-SLHSP104` 产品、`demo/BUILD.gn`、`led_demo` 均未修改；本轮只新增
  `vendor/task4/course_motor`、`vendor/task4/course_encoder` 两个产品包装，以及电机/编码器 demo 目录。

### 3.3 产品包装

| 产品 | 产品目录 | 链接的应用库 | 说明 |
| --- | --- | --- | --- |
| `course_motor` | `vendor/task4/course_motor` | `motor_ctrl`、`motor_demo` | 复用课程包 board/SoC/kernel，不含 LED demo |
| `course_encoder` | `vendor/task4/course_encoder` | `motor_ctrl`、`bsp_encoder`、`encoder_demo` | 复用课程包 board/SoC/kernel，不含 LED/motor demo |

两个产品都使用 `device/board/hihope/slhsp104/liteos_m` 和 `device/soc/artery`，都从
`//device/soc/artery/at32f4xx/util/util.gni` 的 `at32f4xxx_firmware` 链接。
应用库通过 `-Wl,--whole-archive` 链接，确保 `SYS_RUN`/`APP_FEATURE_INIT` 和四个 EXINT 强符号不会被丢弃。

### 3.4 工具链

| 项目 | 版本 / 路径 |
| --- | --- |
| ARM GCC | `arm-none-eabi-gcc (GNU Arm Embedded Toolchain 10.3-2021.10) 10.3.1 20210824`，`~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin` |
| 构建 Python | Conda `jetson` 环境 3.10.20 |
| GN | `2021 (1cdd270b)`，`prebuilts/build-tools/linux-x86/bin/gn` |
| Ninja | `1.11.0`，`prebuilts/build-tools/linux-x86/bin/ninja` |
| WSL | Ubuntu 24.04，`6.6.87.2-microsoft-standard-WSL2` |
| 源码 | OpenHarmony 4.1 Release 工作树（task2 既有），课程包产品配置写的是 OpenHarmony 3.2 / LiteOS-M 3.0.0 |

构建时设置：

```bash
export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PWD/prebuilts/build-tools/linux-x86/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1
```

`CCACHE_DISABLE=1` 是为了避免不同代理/不同源码版本之间复用缓存；构建日志中的 ccache 命中率为 0。

## 4. 构建命令与结果

### 4.1 电机

```bash
cd /home/chest/ohos-task4-course
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_motor --ccache --no-prebuilt-sdk
```

- 退出码：0
- 日志：`logs/course_motor.build.log`
- 日志末尾：`course_motor build success`
- 耗时：约 25 s（本机、禁用 ccache）
- 产物：`out/slhsp104/course_motor/bin/course_motor.bin` 152,060 B

### 4.2 编码器

```bash
cd /home/chest/ohos-task4-course
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_encoder --ccache --no-prebuilt-sdk
```

- 退出码：0
- 日志：`logs/course_encoder.build.log`
- 日志末尾：`course_encoder build success`
- 耗时：约 17 s（含一次增量重编）
- 产物：`out/slhsp104/course_encoder/bin/course_encoder.bin` 154,812 B

两个构建日志里都有 OpenHarmony 上游源码的既有 warning（HDF、init、security 等），
但 **本轮新增的 `motor.c`、`motor_demo.c`、`bsp_encoder.c`、`encoder_demo.c` 没有产生 warning/error**。

## 5. 静态检查结果

检查脚本：`verify_course_firmware.py`；报告：`verify_motor.json`、`verify_encoder.json`。
检查使用同一套 ARM GCC 10.3 binutils，不接触硬件。

| 检查 | course_motor | course_encoder |
| --- | --- | --- |
| BIN 存在、非空、≤1000 KiB | 通过 | 通过 |
| ELF `Machine: ARM` | 通过 | 通过 |
| 硬浮点 ABI（`Tag_ABI_VFP_args: VFP registers`） | 通过 | 通过 |
| 初始栈 `0x20018000`，在 96 KiB RAM 内且 8 字节对齐 | 通过 | 通过 |
| 初始栈等于链接脚本 `_estack` | 通过 | 通过 |
| 复位向量 Thumb、位于镜像内、等于 `Reset_Handler|1` | 通过（`0x0800cc9d`） | 通过（`0x0800d245`） |
| `main`/`LOS_KernelInit`/`LOS_Start`/`OHOS_SystemInit` | 通过 | 通过 |
| 应用入口与线程符号 | `MotorEntry`、`MOTOR_Task`、`motor_init`、`Motor_Set_Pwm`、`Motor_Stop`、`Motor_Log_Config` | `EncoderEntry`、`EncoderTask`、`encoder_init`、`encoder_read_and_clear`、`encoder_log_config`、`motor_init`、`Motor_Stop` |
| 禁止符号 | 无 `EncoderTask`/`encoder_init`/`encoder_read_and_clear`/`LED_Task`/`bsp_led_init` | 无 `MOTOR_Task`/`LED_Task`/`bsp_led_init` |
| 入口反汇编调用初始化 | `MotorEntry` 调用 `motor_init` | `EncoderEntry` 调用 `encoder_init`、`motor_init` |
| EXINT 向量 | 四路仍是弱 `Default_Handler`（`0x0800cce5`），说明没有误链编码器 | 四路均为强符号，向量表项逐项匹配 |
| EXINT 强符号 | 不适用 | `EXINT2`/`EXINT0`/`EXINT15_10`/`EXINT9_5` 类型均为 `T` |

编码器向量表实测：

| 处理函数 | IRQ | 向量下标 | 表项 |
| --- | ---: | ---: | --- |
| `EXINT2_IRQHandler`（M1，PA2） | 8 | 24 | `0x0800298d` |
| `EXINT0_IRQHandler`（M2，PB0） | 6 | 22 | `0x080029d1` |
| `EXINT15_10_IRQHandler`（M3，PB13） | 40 | 56 | `0x08002a15` |
| `EXINT9_5_IRQHandler`（M4，PB9） | 23 | 39 | `0x08002a5d` |

电机镜像的四路 EXINT 仍是启动文件的弱默认处理函数，说明电机产品没有把编码器库误链进来。

### 5.1 大小

| 镜像 | text | data | bss | dec |
| --- | ---: | ---: | ---: | ---: |
| `course_motor` | 150,616 | 1,432 | 7,016 | 159,064 |
| `course_encoder` | 153,368 | 1,432 | 7,032 | 161,832 |

（`arm-none-eabi-size` 结果，完整内容见 `artifacts/*/*.size.txt`。）

## 6. 引脚差异与暂定算法（摘要）

完整表格和证据链见 [`PIN_MAPPING_AND_ALGORITHM.md`](PIN_MAPPING_AND_ALGORITHM.md)。最重要的差异：

### 6.1 电机（2026-12-08 历史记录；已被第 12 节 iCar 修正取代）

原理图（AT32F403A 第 3/6 页）给出：

| 电机 | 原理图网络 | MCU 引脚 | TMR/通道 | 教程代码 |
| --- | --- | --- | --- | --- |
| M1 | M1A/M1B | PA0/PA1 | TMR2_CH1/CH2 | TMR4_CH4/CH3 → **不符** |
| M2 | M2A/M2B | PB11/PB10 | TMR2_CH4/CH3 | TMR2_CH1/CH2 → **通道/引脚不符** |
| M3 | M3A/M3B | PD15/PD14 | TMR4_CH4/CH3 | TMR1_CH1/CH2 → **不符** |
| M4 | M4A/M4B | PE5/PE6 | TMR9_CH1/CH2 | TMR9_CH1/CH2 → 一致 |

关键点：

- M1 和 M2 共用 TMR2，必须启用 `TMR2_MUX_10` 才能同时得到 PA0/PA1 和 PB10/PB11；教程 16 的电机片段漏了它。
- 教程 16 用 `TMR1_MUX_11` 把 M3 指向 PE10，但 PE10 是 `TMR1_CH2C`（互补输出），不是普通 CH2；原理图上 PE9/PE10 也没有接电机。本轮不使用 TMR1。
- PWM 模式 B + active low：CCR=0 为低，CCR=4000 为高，高电平时间 = CCR；这与 AM2857 的 IN_A/IN_B 真值表一致。
- 停止：`Motor_Stop(0)` 两路低 → Stop/Hi-Z；`Motor_Stop(1)` 两路高 → Brake。
- `oc_idle_state` 改为低电平，初始化阶段默认滑行而不是刹车；这是相对教程的安全改动，仍需实测。

### 6.2 编码器

| 电机 | 原理图网络 | A/C1 | B/C2 | EXINT | IRQ | 教程代码 |
| --- | --- | --- | --- | --- | --- | --- |
| M1 | M1_C1/C2 | PA2 | PA3 | EXINT2 | `EXINT2_IRQn`（8） | 教程当作 M2 |
| M2 | M2_C1/C2 | PB0 | PB1 | EXINT0 | `EXINT0_IRQn`（6） | 教程当作 M3 |
| M3 | M3_C1/C2 | PB13 | PB12 | EXINT13 | `EXINT15_10_IRQn`（40） | 教程用 PB14/PB15、EXINT14 → **不符** |
| M4 | M4_C1/C2 | PB9 | PB8 | EXINT9 | `EXINT9_5_IRQn`（23） | 一致 |

关键点：

- 课程包 `target_config.h` 的 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT = 0`，所以本轮用 **Flash 向量 + 强符号 ISR**，不调用 `LOS_HwiCreate()`。旧 `openharmony-car` 适配对应的是相反配置，不能照搬。
- 四路 ISR 在 `--whole-archive` 的静态库里；否则弱向量引用不会把对象从归档中拉出。
- 计数用 `int32_t`，在 `LOS_IntLock`/`LOS_IntRestore` 短临界区内读清零；不是教程的 `int16_t`。
- A 相双边沿，`A==B → +1`、`A!=B → -1`；`g_encoder_sign[4]` 默认全 `+1`，是每轮方向标定旋钮。
- 每输出轴圈计数暂定 `56 × 11 × 2 = 1232`。教程用 616 作分母，但它的 ISR 又是双边沿，存在 2 倍口径矛盾；本轮统一用 1232 并明确标注待标定。
- 速度用实际 tick 差：`milli_rps = delta × tick_hz × 1000 / (1232 × elapsed_ticks)`，输出 1/1000 r/s，低转速不会被截断为 0。
- 交付的编码器镜像默认 `COURSE_ENCODER_DRIVE_PULSE=0`：电机滑行，车轮可手动转动；需要台架驱动时把它改成 400 等小值并重编，同时确认架空、限流、可立即断电。

### 6.3 其它差异

- 串口：课程包 BSP 的 `printf` 走 **USART2 PD5/PD6**（`USART2_GMUX_0001`），原理图 CH340 接 **PA9/PA10（USART1）**。本轮没有改 BSP；如果实板日志从 CH340 收不到，需要先解决这条路径。
- 蜂鸣器：原理图候选 `BEL = PC2`，经 Q5（SS8050 NPN）驱动；但蜂鸣器类型/极性/电流未确认，本轮 **没有实现、没有驱动 PC2**，满足“引脚未确认不实现”的门禁。
- LED：PC1，与电机/编码器无冲突。
- PA2/PA3 既是编码器 M1，又是 USART2 默认引脚；BSP 已把 USART2 重映射到 PD5/PD6，软件上不冲突。

### 6.4 已确认的堆/栈布局风险（重要）

课程包的堆配置与链接布局不一致，**两个交付镜像都原样继承了该风险**：

- `device/soc/artery/at32f4xx/liteos_m/include/target_config.h:97-99`
  ```c
  #define LOSCFG_SYS_EXTERNAL_HEAP        1
  #define LOSCFG_SYS_HEAP_ADDR            (void *)(UINTPTR)(&__heap_start)
  #define LOSCFG_SYS_HEAP_SIZE            200*1024
  ```
  即内核堆大小写死为 **200 KiB = 204,800 B**。
- `device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld`
  - 第 25 行：`_estack = 0x20018000;`
  - 第 35 行：`RAM (xrw) : ORIGIN = 0x20000000, LENGTH = 96K`（98,304 B）
  - 第 209-214 行：`__stack_limit = _estack - 0x1C00`，`__heap_start = _end + 0x400`，`__heap_end = __stack_limit - 0x400`，`__heap_lenth = __heap_end - __heap_start`
- 两个 ELF 的链接符号实测：

  | 符号 | course_motor | course_encoder |
  | --- | --- | --- |
  | `__heap_start` | `0x20001cf8` | `0x20001d08` |
  | `__heap_end` | `0x20016000` | `0x20016000` |
  | `__heap_lenth` | `0x14308` = 82,696 B | `0x142f8` = 82,680 B |
  | `__stack_limit` | `0x20016400` | `0x20016400` |
  | `_estack` | `0x20018000` | `0x20018000` |

- 矛盾点：`LOSCFG_SYS_HEAP_SIZE` 的 200 KiB **大于整个 96 KiB RAM**，也大于链接脚本实际预留的约 80.8 KiB 堆区。
  如果内核按 200 KiB 从 `__heap_start` 使用堆，Motor 的理论结束地址是 `0x20001cf8 + 0x32000 = 0x20033cf8`，Encoder 是 `0x20001d08 + 0x32000 = 0x20033d08`；两者都远高于 `_estack = 0x20018000`，会越过 RAM 顶端并与主栈/任务栈区域重叠。
- 这是 **课程包原有的配置/链接布局缺陷**，不是本轮新增代码引入的；本轮没有修改 `target_config.h` 或链接脚本，也没有改动已有固件。两个 BIN 的静态检查只验证初始 SP、复位向量、符号和中断向量，**不能验证运行时堆边界**。
- 结论：在修正 `LOSCFG_SYS_HEAP_SIZE`（改成不超过链接脚本实际 `__heap_lenth` 的值）或重新设计链接布局并重新构建之前，**不得烧录或运行这两个镜像**。该风险应列为实板门禁的第一优先级，高于引脚和编码器标定。

## 7. 复现步骤

### 7.1 准备隔离工作区

推荐直接运行交付的脚本（只读 `~/ohos`，不会写入它）：

```bash
bash /mnt/e/project_jetsonSmartCar/exp_2/task4/src-course/prepare_workspace.sh
```

脚本行为：

1. 若 `/home/chest/ohos-task4-course` 不存在，用 `rsync -a --exclude=.repo --exclude=.git --exclude=out` 从 `~/ohos` 复制；
2. 用 `exp_2/task2/附件/device`、`vendor` 覆盖工作区；
3. 用 `exp_2/task4/src-course` 覆盖本轮新增源码；
4. 如果 `WS` 等于 `OHOS_SRC` 则拒绝执行。

可覆盖的变量：`OHOS_SRC`、`WS`、`PKG`、`SRC`。
首次复制约 6.5 GB；已有工作区时只做增量覆盖。

### 7.2 构建

```bash
cd /home/chest/ohos-task4-course
export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PWD/prebuilts/build-tools/linux-x86/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1

python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_motor --ccache --no-prebuilt-sdk
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_encoder --ccache --no-prebuilt-sdk
```

需要干净重编时，只删除工作区内的两个产品输出目录：

```bash
rm -rf out/slhsp104/course_motor out/slhsp104/course_encoder
```

不要在 `~/ohos` 下执行该删除；那里的 `out/slhsp104` 是 task2 的既有产物。

### 7.3 静态检查

```bash
cd /home/chest/ohos-task4-course
python3 /mnt/e/project_jetsonSmartCar/exp_2/task4/verify_course_firmware.py \
  --build-dir out/slhsp104/course_motor --product course_motor --kind motor \
  --report /mnt/e/project_jetsonSmartCar/exp_2/task4/verify_motor.json
python3 /mnt/e/project_jetsonSmartCar/exp_2/task4/verify_course_firmware.py \
  --build-dir out/slhsp104/course_encoder --product course_encoder --kind encoder \
  --report /mnt/e/project_jetsonSmartCar/exp_2/task4/verify_encoder.json
```

两个命令都应输出 `all static checks passed`。

### 7.4 重新生成摘要

```powershell
python exp_2\task4\make_build_summary.py
```

### 7.5 参考哈希

本次交付的参考值：

```
2b3224d3e09e258958682df14460e2cb56f95ab53a6fa3def3fe94b722eaa254  course_motor.bin
18936531bb481e32ad9a00b1d6b50e3f01003a73aec881ea5c2e8e8107e89ae6  course_encoder.bin
```

如果换了工作区路径、编译器或 OpenHarmony 源码版本，BIN 可能因为调试/构建信息不同而变化；
此时应以 `verify_*.json` 的符号、向量和内存检查为准，不要只比对哈希。

## 8. 未验证项与风险

**最高优先级（已确认）：** 课程包 `LOSCFG_SYS_HEAP_SIZE=200 KiB` 与 96 KiB RAM / 链接脚本约 80.8 KiB 实际堆区不一致；按 200 KiB 使用会越过 `_estack=0x20018000` 并与栈重叠。详见 6.4。修正并重新构建前，两个镜像都不得烧录或运行。

1. **完整 MCU 型号/Flash 容量/选项字节**：原理图写 AT32F403A-LQFP100，但完整后缀和 Flash 容量未从实板读回。
2. **原固件备份**：目前只有历史编译产物，不是从实板读出的原固件；烧录门禁不满足。
3. **引脚连续性**：M1..M4、编码器 A/B、AM2857 IN_A/IN_B 均未用万用表/示波器核对。
4. **PWM 实际频率**：15 kHz 仅在 TMRxCLK=APB1（120 MHz）时成立；若 TMRxCLK=2×APB1，则为 30 kHz。
5. **方向与停止**：M1/M2 正转、M3/M4 反转、`Motor_Stop` 的滑行/刹车效果均未实测。
6. **编码器方向/倍频**：`A==B → +1`、每轮 1232 计数、四路符号均为暂定；教程的 616 口径本身矛盾。
7. **串口路径**：`printf` 走 USART2 PD5/PD6，CH340 在 PA9/PA10（USART1），未实板验证。
8. **默认编码器镜像不驱动电机**：这是有意的安全默认值；要观察动态占空比需改宏重编。
9. **栈/实时性**：线程栈 2048/4096 字节、1 s 采样、15 kHz PWM 的实际占用和抖动未测。
10. **蜂鸣器**：PC2 只是原理图候选，未实现。
11. **MAP**：构建系统的 MAP 名称硬编码，可能对应聚合镜像；符号/向量检查以 ELF 为准。
12. **A 相单边中断的方向采样窗口**：只在 A 相双边沿读 B；高速时 B 可能在读之前已变化。本轮沿用教程的 2 倍频方案，没有实现 A/B 双相 4 倍频解码；若高速方向误判，应改为双相中断或定时器编码器模式。

## 9. 与 OpenSpec 要求的对应

| 要求 | 证据 |
| --- | --- |
| 以真实课程包为基线 | 798 文件包；121 个相关文件与 `~/ohos` 一致；`build_summary.json` |
| 外部 API/单位/失败处理 | `PIN_MAPPING_AND_ALGORITHM.md`；`motor_init`/`encoder_init` 读回检查与 NG 路径 |
| 原理图到 M1..M4 映射 | `PIN_MAPPING_AND_ALGORITHM.md` 表 1；源码 `g_motor_map` |
| 独立工程与父级构建 | `vendor/task4/course_motor|course_encoder`；`src-course`；构建日志 |
| PWM 初始化/真实频率 | `motor_tmr_init`；`Motor_Log_Config` 打印时钟/PR/DIV/两种假设 |
| 速度单位/死区/饱和/停止 | `Motor_Command_To_Pulse`、`Motor_Set_Pwm`、`Motor_Stop`；文档 3.1/3.2 |
| 渐速到 2000、50 ms | `motor_demo.c`；tick 换算和实际 elapsed 日志 |
| 产物/哈希/历史证据隔离 | `artifacts/`、`build_summary.json`、`firmware/SHA256SUMS.txt`；旧固件未覆盖 |
| 烧录门禁/恢复 | 未烧录；文档第 8 节；`flash_approved=false` |
| 架空低速/停止机制 | 代码默认/文档；**未实板验证** |
| 观察报告 | 本文件 + `verify_*.json` + 构建日志 |
| 蜂鸣器思考题 | 候选 PC2，未实现；文档 3.5 |
| 四路 AB/EXINT/IRQ | `bsp_encoder.c`；`verify_encoder.json` 四路向量 |
| 系统定义中断开/关 | 课程包为 0；源码 `#if` 门禁 + Flash 强符号；文档 2 |
| 读清零临界区/32 位/溢出 | `encoder_read_and_clear`；`int32_t`；文档 3.3 |
| 双边沿/方向 | `encoder_edge`；`g_encoder_sign`；文档 3.3 |
| 56/11/2 与 616 口径 | `ENCODER_COUNTS_PER_OUTPUT_REV=1232`；文档 3.4 |
| 真实采样周期/非截断速度 | `encoder_milli_rps` 用实际 tick 差和 int64 中间值；文档 3.4 |
| 动态占空比 | `COURSE_ENCODER_DYNAMIC_DUTY` 可选；默认关闭；文档 3.4 |
| 独立编码器工程/产物 | `vendor/task4/course_encoder`；构建日志/artifacts |
| 编码器烧录门禁/低速 | 未烧录；默认滑行；文档 3.4/8 |

## 10. 结论

本轮完成了“用真实课程包 vendor/device 编译电机与编码器固件”的离线部分：

- 两个产品均从真实课程包构建成功，产物、日志、源码、ELF/HEX/MAP、符号、哈希齐全；
- 引脚以原理图为准（2026-12-22 已按可工作 iCar 实车通道修正，见第 12 节），教程代码中的 M1/M2/M3 电机映射、M1/M2/M3 编码器映射和 TMR1_CH2C 问题已记录；
- 中断路径按课程包实际的 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=0` 选择，并做了向量级静态校验；
- 暂定算法（死区抬升、1232 计数、A==B 方向、实际 tick 速度）已明确标注为待实板标定；
- 旧固件完整保留，`~/ohos` 未被修改，没有进行任何硬件操作。

在两轮映射、时钟、串口路径、原固件备份和架空低速停止测试完成之前，这两个 BIN 只能作为**编译与静态检查产物**，不能作为烧录或实板验收依据。

更优先的是 6.4 已确认的堆/栈布局缺陷：课程包把内核堆设为 200 KiB，而链接脚本只有 96 KiB RAM、实际堆区约 80.8 KiB；按 200 KiB 使用会越过 `_estack=0x20018000` 并与栈重叠。该问题未修正、未重新构建前，`course_motor.bin` 和 `course_encoder.bin` **不得烧录或运行**。

## 11. 交付后核对与更正（2026-12-08）

当前静态上最完整的镜像是：

- `firmware/course_motor_run.bin`
- `firmware/course_encoder_run.bin`

`*_serial.bin` 仍保留，但存在下述 OEN 初始化阻断，不应作为最终运行镜像。
本文第 1、2、5、7、10 节中的产物、校验与复现数据是 base / heapfix 历史迭代；
第 7 节的复现步骤没有包含 heapfix、serialfix、runfix 三步，不能直接复现
`*_serial.bin` / `*_run.bin`。详细的 BIN/ELF/符号/initcall 证据、demo 目录
结论和报告更正清单见 [`REPORT_CORRECTIONS.md`](REPORT_CORRECTIONS.md)。

- **demo 目录/链接无缺陷**：两个产品 GN 直接依赖 `demo/motor:motor_demo`、
  `demo/encoder:encoder_demo`，并 `--whole-archive` 链接；没有为此修改源码或
  生成新 BIN。
- **base 镜像仍不安全**：`course_motor.bin` / `course_encoder.bin` 仍按
  200 KiB 初始化堆，不得烧录。
- **serial 镜像有运行期阻断**：`motor_verify_timer()` 对 TMR2/4/9 读取
  `BRK.OEN`（`+0x44` bit15）；这三路是通用定时器，OEN 恒为 0，
  `motor_init()` 必然返回 NG，电机/编码器线程都不会创建。`*_serial.bin`
  虽然已修堆、改 USART1，但仍会在 `motor_init()` 处停下。
- **run 镜像已消除 OEN 阻断**：删除 TMR2/4/9 的 `tmr_output_enable()` 和
  `BRK.OEN` 检查，改用 CCTRL 通道使能位；heap 修复、USART1 PA9/PA10 日志、
  应用入口/initcall 均保留，静态检查 `all_checks_pass: true`。仍未实板验证。
- **教程命名差异**：教程的 `main.c`/`ExampleEntry` 对应交付的
  `motor_demo.c`/`MotorEntry`；`User_main_task_create` 对应 `EncoderEntry`。
  这是文件/入口改名，不是目录不一致。

## 12. 2026-12-22 iCar 引脚修正

根据对可工作 `iCar.bin` 的 GPIO/IOMUX 与 CCR 路由静态分析（用户验证 iCar 能控制
四轮；旧综合固件 FR→M2→PB10/PB11 实测闪车头大灯），四路电机通道修正为：

| 逻辑编号 | iCar 编号 | 正脉冲 CCR（引脚） | 负脉冲 CCR（引脚） | TMR/通道与复用 |
| --- | --- | --- | --- | --- |
| M1 | id0 | TMR4 CCR4 → PD15 | TMR4 CCR3 → PD14 | TMR4 CH4/CH3；`TMR4_MUX` |
| M2 | id1 | TMR9 CCR1 → PE5 | TMR9 CCR2 → PE6 | TMR9 CH1/CH2；`TMR9_MUX` |
| M3 | id2 | TMR2 CCR2 → PA1 | TMR2 CCR1 → PA0 | TMR2 CH2/CH1；默认映射，无 `TMR2_MUX_10` |
| M4 | id3 | TMR1 CCR2(CH2C) → PE10 | TMR1 CCR1 → PE9 | TMR1 CH2C/CH1；`TMR1_MUX_11` + TMR1 主输出 OEN |

- PB10/PB11 移出电机映射，保留为待确认的灯类 GPIO 网络；不再启用 `TMR2_MUX_10`。
- TMR1 是高级定时器：CCTRL `0x41`（C1EN+C2CEN）并启用 OEN；TMR2/4/9 只用
  CCTRL 通道使能位校验（TMR2 `0x11`、TMR4 `0x1100`、TMR9 `0x11`），不得读取/
  调用 BRK.OEN / `tmr_output_enable`。
- `src-course` 的 `motor.c`/`motor.h`、`motor_demo.c` 与
  `PIN_MAPPING_AND_ALGORITHM.md` 已更新；旧的 `course_motor*.bin` /
  `course_encoder*.bin` 及 `runfix` 报告对应旧映射，作为历史产物原样保留，
  不作为修正后引脚映射的验证依据。
- 本次只做源码/文档静态修正；未重新编译、未烧录、未打开串口。修正后的四轮
  实际响应、车头大灯是否不再闪、编码器对应关系仍需重新构建后按实板流程确认。
