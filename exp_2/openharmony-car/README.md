# OpenHarmony 小车实验：本机编译准备

## 当前结果

2026-11-25：官方 `at32f403a_demo` 干净、禁用 ccache 的 809 步构建成功后，以下四个**课程适配版**也分别完成 OpenHarmony 4.1 / LiteOS-M 编译、链接和打包，退出码均为 0。它们不是裸机工程，也不是声称找回了老师原附件。

| 产物 | 对应内容 | BIN 字节数 | 当前验收范围 |
| --- | --- | ---: | --- |
| `car_boot.bin` | task2 后续启动验证：新增 UART Hello / 每秒存活计数 | 135160 | 本机编译、向量及内核/应用符号检查 |
| `car_led.bin` | task3：PC1 高电平亮灯，亮灭各 500 ms | 135320 | 同上，未连接实板观察 LED |
| `car_motor.bin` | task4 电机转动：四路 PWM、正反转与速度递增 | 136648 | **仅编译试验，原教程通道映射存在矛盾，禁止直接烧录** |
| `car_encoder.bin` | task4 编码器：四路外部中断、周期输出原始计数 | 137888 | **仅编译试验，同样受电机映射和计数标定阻塞** |

> **2026-12-22 引脚修正：** `apps/motor.c` 与 `apps/encoder.c` 已按可工作 `iCar.bin` 的实车电机通道（TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1/PE9–10）和原理图编码器映射（M3=PB13/PB12 EXINT13）同步修正；仅对 TMR1 使用主输出 OEN，PB10/PB11 不再作为电机；本目录历史 `car_motor.bin`/`car_encoder.bin` 未重新构建，仍为旧映射历史产物。

没有连接 Jetson，没有串口操作，没有烧录、擦除或复位。所有产物的 `flash_approved`、`hardware_tested` 均为 `false`；启动/LED 产物也尚未获实板验收。

## 文件与复现

- `apps/`：可阅读、可修改的适配源码；保留仓库原有 `task3/src`、`task4/src-motor`、`task4/src-encoder` 不动。
- `build_examples.py`：在 WSL 新增 `~/ohos/vendor/course_car/car_*` 产品，复用已验证的官方 AT32 SoC、内核与工具链；不会替换、修改官方 `vendor/arterytek` 或 `device/**/arterytek`。
- `artifacts/build-summary.json`：构建退出码、源码指纹、静态检查及上游 443 个支持文件未变的检查结果。
- `artifacts/car_*.build.log`：各产品完整构建日志。
- `artifacts/car_*/`：BIN、HEX、未剥离 ELF、链接 MAP、符号表、大小、`main` 反汇编和 `firmware-check.json`。产物目录已忽略 Git；源码和说明可单独分发。

Windows PowerShell：

```powershell
wsl -e /home/chest/miniconda3/envs/jetson/bin/python /mnt/e/project_jetsonSmartCar/exp_2/openharmony-car/build_examples.py
```

仅重编 LED：在命令末尾加 `--examples led`。仅生成工程而不编译：加 `--prepare-only --output /home/chest/ohos-research/car-prepare-only`，避免覆盖完整构建记录。

默认源码 `~/ohos`，默认完整 ARM GCC `~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin`，可用 `--ohos`、`--compiler`、`--output` 显式设置。必须用已准备好的 Conda `jetson` Python 运行；脚本在进程内设置 PATH / PYTHONPATH，禁用 ccache，不改全局工具链。

首次构建使用新的独立产品输出目录，不复用官方示例的目标文件；再次执行是普通增量构建，不应称为又一次干净全编。脚本识别自己创建的产品；如生成目录被手动修改，会停止而不是覆盖修改。

## 相对教程的必要适配

1. **构建入口**：原教程缺失的 `HIHOPE-HH-SLHSP104` / `artery/at32f4xx` 不存在于官方包；新增独立产品并使用官方 `arterytek/at32f403a_407`，没有把别的 BIN 改名伪装成原产品。
2. **板级初始化隔离**：官方 `main()` 会调用初始化 PD13/14/15 LED、PA0 按键的 `at32_board_init()`，与小车引脚冲突。仅在这些新产品链接时使用 `--wrap=at32_board_init`，转到空的 `board_guard.c`；不修改上游文件。静态检查确认 `main` 调用 guard，且官方 LED/按键初始化符号未进入最终 ELF。启动、内核、时钟、USART1 打印仍用官方实现。
3. **LED**：补齐原片段缺少的头文件、开关灯操作和声明顺序；线程入口使用 CMSIS 的 `void (*)(void *)`，不靠强制转换掩盖错误。`osDelay` 以 tick 为单位，统一按 `osKernelGetTickFreq()` 转换毫秒。
4. **电机**：补齐原片段缺失的 `motor_init()` 和包含关系，使用头文件中的零起始枚举覆盖四路；将缺失的死区函数显式实现为“非零命令加/减 2000，饱和至 ±4000”。这是可检查的**暂定策略**，不是找到原附件中的算法。电机通道选择和 TMR1 互补输出配置仍保留教程逻辑供核对，不能据编译通过认为接线正确。
5. **编码器**：使用 LiteOS-M `LOS_HwiCreate` 注册四路处理函数。当前官方 `target_config.h` 设置 `LOSCFG_USE_SYSTEM_DEFINED_INTERRUPT=1`，内核初始化会换到 RAM 向量表，仅提供 Flash 向量表中的同名处理函数不够。读出和清零四路计数置于短临界区，避免丢失刚到达的增量；打印原始脉冲、实际 tick 间隔和频率，不将未标定的整数除法伪称为真实转速。

新增应用启用 `-Wall -Wextra`，并将隐式函数声明、错误返回类型和不兼容函数指针视为错误。最终 ELF 检查 OpenHarmony / LiteOS 内核符号、应用符号、栈顶/Thumb 复位向量及 guard；boot/LED 还检查电机驱动未链接。这些是**本机静态检查，不是板上运行测试**。

## 实板前必须解决的事项

- 确认芯片完整后缀、Flash 容量及可恢复的原固件备份。目前沿用官方 `AT32F403AVGT7`、Flash 起始 `0x08000000` / 1 MiB、RAM 96 KiB、8 MHz 外部晶振与 240 MHz 系统时钟，只能称为构建配置，不能当作读出了实板型号。
- 教程电机头文件/原理图将 M1/2/3/4 指向 TMR2/1/4/9，但 `Motor_Set_Pwm()` 的 M1/2/3 指向 TMR4/2/1。不能直接把示例下标视为实车的轮子编号；原理图 PE10 标为 TMR1_CH2C，教程 TMR1 第 2 通道也只启用互补输出，必须核对对应芯片的复用定义与正反转控制方式。
- 编码器教程将 PB14/15、PA2/3、PB0/1、PB9/8 分别计为 l1/l2/l3/l4；这与电机编号也需一起核对。A 相双边沿计数与 PPR=11、减速比 56 的换算存在倍频口径问题，实际方向和每轮计数均待测。
- 先用启动固件验证 UART、内核调度，再做 PC1 LED；电机/编码器必须先修正上述映射并架空车轮，不能将这两份编译试验固件直接烧到落地小车。

老师分发的原始上游支持包仍是 `../task2/附件/AT32_OpenHarmony_vendor_device_2026-11-24.zip`，没有混入本目录的课程适配或构建产物。工具链根因与版本锁定见 `../task2/at32-template-check/TOOLCHAIN_AUDIT.md`。
