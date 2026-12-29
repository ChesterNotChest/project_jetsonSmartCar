# Task4 电机初始化 OEN 阻断修复记录

> **历史说明（2026-12-22 更新）：** 本报告记录的 `course_motor_run.bin`/
> `course_encoder_run.bin` 是按旧原理图映射（M2=TMR2 PB10/PB11、不使用 TMR1）
> 编译的历史镜像；`motor_oen_fix.patch` 也只对应旧源码。`src-course/motor.c`
> 现已按可工作 `iCar.bin` 修正为 TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、
> TMR1 CH2C/CH1 PE10–PE9，并且只对高级定时器 TMR1 使用主输出 OEN；新映射与
> 新构建需按 `PIN_MAPPING_AND_ALGORITHM.md` 与 openspec 的最新修正记录复核，
> 不能再用旧 run 镜像或旧二进制校验直接代表修正后的引脚实现。

## 1. 问题与修复

课程示例原有对 TMR2/4/9 的 `tmr_output_enable()` 调用（见
[`电机示例`](../16.机器人外设之电机转动.md)）。`motor_verify_timer()` 是本次整理工程时
额外加入的预检；要求这三路 OEN 为 1 的判断是我们的实现错误，它直接导致了初始化阻断。

上一版串口固件中，`motor_verify_timer()` 对 **TMR2/TMR4/TMR9** 读取
`tmr->brk_bit.oen`（结构体偏移 **+0x44**），并且 `motor_tmr_init()` 调用了
`tmr_output_enable()`。

AT32 的该驱动明确说明：`tmr_output_enable()` / `BRK.OEN` 只适用于高级定时器
**TMR1/TMR8**。TMR2/4/9 是通用定时器，没有这个 OEN 门控，`+0x44` 回读为 0，
于是 `motor_verify_timer()` 必然返回 -1，`motor_init()` 拒绝启动；encoder 固件也因
调用 `motor_init()` 受影响。

本次只改 `vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c`：

- 删除 `tmr_output_enable(TMR2/4/9, TRUE)` 三处调用。
- 删除 `brk_bit.oen` 的读取、判断和日志。
- 保留并校验有效的 `PR`、`DIV`、`TMREN`。
- 改用 **CCTRL（偏移 +0x20）的实际通道使能位**：
  - TMR2：CH1/CH2/CH3/CH4 → `0x1111`
  - TMR4：CH3/CH4 → `0x1100`
  - TMR9：CH1/CH2 → `0x0011`
- `tmr_output_channel_config()` 的 `oc_output_state = TRUE` 仍保留，通道使能位由它设置；
  验证函数逐定时器检查对应 CxEN 位，未放松初始化校验。
- 电机控制函数、USART1 PA9/PA10 日志、heap 修复均未改。

## 2. 交付 BIN

| 文件 | 字节 | SHA-256 |
| --- | ---: | --- |
| `exp_2/task4/firmware/course_motor_run.bin` | 151404 | `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d` |
| `exp_2/task4/firmware/course_encoder_run.bin` | 154276 | `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1` |

公开仓库中的 ELF/HEX/MAP 统一保存在 [`firmware/`](../firmware/)，校验以
[`manifest.json`](../firmware/manifest.json) 为准。构建时的原始输出目录为：

- `exp_2/task4/artifacts/course_motor_run/`
- `exp_2/task4/artifacts/course_encoder_run/`

| 产物 | 字节 | SHA-256 |
| --- | ---: | --- |
| `course_motor_run.elf` | 1472416 | `a910265aaca795a6bd845fda78c3dd897a3fcd7bd3db72355c5cd95fd47f300a` |
| `course_motor_run.hex` | 425940 | `dce7a7706d2809b07360c735fd20f5be8ba311fda5c1dd77246006fe0963ae35` |
| `course_encoder_run.elf` | 1486976 | `c90f02198630819ea600c70ad16c82f0e015b4b6717ed9c47208d066552730a7` |
| `course_encoder_run.hex` | 434011 | `79da9bf3b2664c722acd5d39ceb63495eda1933dcda466bbf60214968c749118` |

**没有覆盖任何旧文件。** 旧 `course_motor_serial.bin`、`course_encoder_serial.bin`、
`*_heapfix.bin`、`course_*.bin`、`car_*.bin` 全部保留，hash 均未变（见验证报告）。

## 3. 构建日志

- `exp_2/task4/runfix/logs/course_motor_run.build.log`
- `exp_2/task4/runfix/logs/course_encoder_run.build.log`

两个产品构建退出码均为 0，日志末尾分别为 `course_motor build success`、
`course_encoder build success`。这是编译日志，不是实板串口日志。

## 4. 静态验证结果

报告：

- `exp_2/task4/runfix/verify_motor_run.json`
- `exp_2/task4/runfix/verify_encoder_run.json`

两个报告均 `all_checks_pass: true`。

### 4.1 OEN 阻断已消除

- 新 `motor_verify_timer` 反汇编中 **没有** `[r?, #68]`/`; 0x44` 访问。
- 旧 `course_motor_serial.elf` 的同一函数中确实存在 `[r3, #68]` + `ubfx #15`。
- 新 `motor_verify_timer` 读取 **CCTRL `[r?, #32]`**，并用 `ands`/`cmp` 检查通道掩码。
- 新 `motor_tmr_init` 中没有 `tmr_output_enable` 调用；旧版本有 3 处。
- 新 ELF 中 `tmr_output_enable` 符号已不存在。
- 新 `motor_init` 传入的掩码为 `0x1111`、`0x1100`、`0x0011`，并调用
  `motor_verify_timer` 三次。
- 源码中不含 `tmr_output_enable`、`brk_bit.oen`；仍保留 8 次
  `tmr_output_channel_config(TMR...)` 和 3 次 `tmr_counter_enable`。

### 4.2 入口和日志已链接

| 产品 | 入口/注册 | 日志 |
| --- | --- | --- |
| motor | `MotorEntry` @0x8002b7c、`MOTOR_Task` @0x8002a74、`__zinitcall_run_MotorEntry` @0x801cca4 | `uart_print_init` @0x800cd50、`fputc` @0x800cd20、`printf` @0x800d050 |
| encoder | `EncoderEntry` @0x80030e8、`EncoderTask` @0x8002f70、`__zinitcall_app_feature_EncoderEntry` @0x801d3dc | `uart_print_init` @0x800d2f8、`fputc` @0x800d2c8、`printf` @0x800d5f8 |

启动/周期字符串存在：`[MOTOR] init OK`、`[MOTOR] cmd=`、
`[MOTOR] create MOTOR_Task OK`、`[ENCODER] init OK`、`[ENCODER] raw=`、
`[ENCODER] rps_milli=`、`[ENCODER] create EncoderTask OK`。

### 4.3 USART1 日志和 heap 修复保留

- `uart_print_init`、`fputc` 反汇编与上一版串口固件逐指令一致（忽略链接地址）。
- USART1 基址 `0x40013800`、GPIOA `0x40010800`、PA9 `#512`、PA10 `#1024`、
  接收器关闭均保留。
- heap 仍为 `__heap_end - __heap_start`：
  - motor：`0x200018f8`..`0x20016000`，`0x14708`（83720 B）
  - encoder：`0x20001908`..`0x20016000`，`0x146f8`（83704 B）

### 4.4 其他电机/编码器行为未变

与上一版串口固件逐指令一致：

- motor：`Motor_Command_To_Pulse`（51/51）、`Motor_Set_Pwm`（42/42）、
  `Motor_Stop`（60/60）
- encoder：`Motor_Stop`（60/60）、`encoder_read_and_clear`（47/47）、
  `encoder_milli_rps`（147/147）、`encoder_init`（133/133）

原始课程源码关键文件 hash 未变；隔离树中只有 `motor.c` 相对于上一版发生变化，
board.c/h（USART1）、encoder 源码、heap 配置均未变。

## 5. 复现

从上一版串口修复树（或等价状态）开始，在隔离树根目录应用补丁：

```bash
cd /home/chest/ohos-task4-serial
patch -p1 < /mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/motor_oen_fix.patch

export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PWD/prebuilts/build-tools/linux-x86/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_motor --ccache --no-prebuilt-sdk
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_encoder --ccache --no-prebuilt-sdk
```

补丁已在 pristine `motor.c` 副本上实测可干净应用，应用后 hash 与隔离树当前文件一致
（`65c4b0df379404f57296127b91a30e8da1aef2441a149826034715c5cda1a41d`）。

验证命令（motor 示例）：

```bash
python3 /mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/verify_run_firmware.py \
  --build-dir /home/chest/ohos-task4-serial/out/slhsp104/course_motor \
  --product course_motor --kind motor \
  --baseline-elf /mnt/e/project_jetsonSmartCar/exp_2/task4/artifacts/course_motor_serial/course_motor_serial.elf \
  --baseline-bin /mnt/e/project_jetsonSmartCar/exp_2/task4/firmware/course_motor_serial.bin \
  --build-log /mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/logs/course_motor_run.build.log \
  --report /mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/verify_motor_run.json
```

## 6. 限制

- 未连接硬件、未打开串口、未烧录；`motor_init()` 的实际运行时成功仍需实板确认。
- 本修复只针对 TMR2/4/9 的 OEN 误用；其他初始化失败（若有）需实板日志继续诊断。
- 轮询日志的关中断时间与上一版相同；重日志下实时性仍需实板观察。

## 7. 2026-12-22 iCar 引脚修正备注

- iCar 实车通道：TMR4 CH4/CH3 PD15/PD14（id0）、TMR9 CH1/CH2 PE5/PE6（id1）、
  TMR2 CH2/CH1 PA1/PA0（id2）、TMR1 CH2C/CH1 PE10/PE9（id3）；PB10/PB11 为
  普通 GPIO（车头大灯），不启用 `TMR2_MUX_10`。
- 新源码 `src-course/motor.c` 直接采用该映射：TMR1 使用 `TMR1_MUX_11`、CH1+CH2C
  与主输出 OEN（CCTRL `0x41`）；TMR2/4/9 只校验 CCTRL 通道使能位
  （`0x11`/`0x1100`/`0x11`），不再对 TMR2/4/9 调用 `tmr_output_enable` 或读取 OEN。
- 旧 `motor_oen_fix.patch`、`verify_*_run.json` 与旧 run BIN 仍保留为历史证据；
  本次 iCar 引脚/OEN 源码修正的差异补丁见 `runfix/motor_pin_mapping_fix.patch`；
  未重新编译/烧录/串口操作；新映射构建与四轮实板验证仍待执行。
