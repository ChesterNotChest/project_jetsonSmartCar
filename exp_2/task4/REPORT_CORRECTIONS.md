# Task4 交付核对与报告更正

生成时间：2026-12-08
范围：仅做静态核对；未打开串口、未烧录、未复位、未修改任何 BIN/ELF。

## 1. 结论

1. `course_motor_serial.bin` 与 `course_encoder_serial.bin` **都不是空 BIN**，
   且 `MotorEntry` / `EncoderEntry` 已经链接进镜像并出现在 initcall 表中。
   没有发现“demo 目录结构导致产物为空或应用未进入固件”的证据。
2. 但 `*_serial.bin` 存在一个**确定的运行期初始化阻断**：
   `motor_verify_timer()` 对 TMR2/TMR4/TMR9 读取 `BRK.OEN`（结构体偏移
   `+0x44`）并检查 bit15；这三路是通用定时器，OEN 回读为 0，因此
   `motor_init()` 必然返回 -1，电机和编码器 demo 都不会创建线程。
   这属于“已链接但应用初始化失败”，不是空 BIN，也不是应用没链接。
3. 同一工作区随后生成了 `*_run.bin`（16:07）：删除了 TMR2/4/9 的
   `tmr_output_enable()` 和 `BRK.OEN` 检查，改用 CCTRL 通道使能位；
   heap 修复和 USART1 日志保留，应用入口/initcall 仍存在，静态检查通过。
   当前静态上最完整的是 `*_run.bin`，但**仍未实板验证**。
4. `course_motor` / `course_encoder` 产品通过自己的 GN 直接依赖
   `demo/motor:motor_demo`、`demo/encoder:encoder_demo`，没有使用只列出
   `led_demo` 的 `demo:demo_group`。因此根 `demo/BUILD.gn` 未加入新 demo
   不是本次构建的缺陷；没有做目录/链接“修复”，也没有为迎合假设生成 BIN。
5. 需要更正的是报告：`COURSE_TASK4_REPORT.md` 仍以 base
   `course_motor.bin` / `course_encoder.bin` 为主交付，第 7 节复现步骤也没有
   包含 heapfix、serialfix、runfix 三步。

## 2. Demo 目录与链接证据

### 2.1 教程目录与交付目录

课程 DOCX、PDF、MD 对目录的要求一致（PDF 抽取文本中同样出现
`demo/motor`、`main.c`、`ExampleEntry`、`SYS_RUN`，以及
`bsp_encoder`、`User_main_task_create`、`APP_FEATURE_INIT`）：

- 电机：`vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor`
- 编码器 BSP：`device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.c`
- 编码器应用入口：`APP_FEATURE_INIT(...)`

交付实际目录：

- `src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/`
- `src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/`
- `src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/`
- `src-course/vendor/task4/course_motor/`
- `src-course/vendor/task4/course_encoder/`

目录一致。差异只在教程文件名/入口名与交付命名：

| 教程（DOCX/PDF/MD） | 交付 | 说明 |
| --- | --- | --- |
| `demo/motor/main.c`，`ExampleEntry`，`SYS_RUN` | `demo/motor/motor_demo.c`，`MotorEntry`，`SYS_RUN` | 同目录、同宏，改名避免与 BSP 的 `main.c` 混淆 |
| `bsp_encoder.c`，`User_main_task_create`，`APP_FEATURE_INIT` | `bsp_encoder.c`，`EncoderEntry`，`APP_FEATURE_INIT` | 同目录、同宏，仅入口名不同 |
| 教程没有产品包装 | `vendor/task4/course_motor|course_encoder` | 交付新增的独立产品包装 |

这不是目录不一致，也不是“应用没进固件”的原因。

### 2.2 根 demo/BUILD.gn 的真实作用

课程附件 `vendor/hihope/HIHOPE-HH-SLHSP104/demo/BUILD.gn` 只有：

```gn
lite_component("demo_group") {
  features = [ "led_demo:led_demo" ]
}
```

它只服务原 `HIHOPE-HH-SLHSP104` 产品。Task4 的两个产品没有走
`demo:demo_group`，而是直接写：

- `course_motor`：`//vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor:motor_demo`
- `course_encoder`：`//vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder:encoder_demo`

并且 `at32f4xxx_firmware` 模板对 `explicit_libs` 使用
`-Wl,--whole-archive`（`device/soc/artery/at32f4xx/util/util.gni:92`），
所以应用对象不会被归档丢弃。

如果构建/烧录的是**原 HIHOPE 产品**，镜像里只有 `led_demo`，没有 Task4 的
`[MOTOR]` / `[ENCODER]` 应用；这是“选错镜像”，不是“demo 目录写错”。

### 2.3 构建日志

- `logs/course_motor.build.log:785` 编译
  `demo/motor/libmotor_demo.motor_demo.o`
- `logs/course_motor.build.log:794` 编译
  `demo/motor/libmotor_ctrl.motor.o`
- `logs/course_motor.build.log:799/801` 归档
  `libmotor_ctrl.a` / `libmotor_demo.a`
- `logs/course_encoder.build.log:103/104` 编译并归档
  `libbsp_encoder.a`
- base、serial、run 三组日志末尾均为
  `course_motor build success` / `course_encoder build success`
  （serial/run 日志在 `serialfix/logs`、`runfix/logs`）

## 3. BIN / ELF 证据

### 3.1 serial 镜像

| 项目 | `course_motor_serial.bin` | `course_encoder_serial.bin` |
| --- | ---: | ---: |
| BIN 字节 | 151,428 | 154,300 |
| BIN SHA-256 | `b1c84cefb727ac50214db5d57ef8ffc8e94631cebf308bd8211e9bad4cd6857a` | `e049bed2f3e924922bc5907e481644d6f194bfa555341b8464e4fbf8f117888e` |
| ELF SHA-256 | `41744d15eb2730b8650845d20a6a564de48a6be0862077e9a7ea0fdbc2a9b032` | `9be039cb589038d7fc2ef75eb7678a6472296b6ff4cda3960a1278cf9fd71a59` |
| 初始 SP | `0x20018000` | `0x20018000` |
| 应用入口 | `MotorEntry` `0x08002b90` | `EncoderEntry` `0x080030fc` |
| 应用线程 | `MOTOR_Task` `0x08002a88` | `EncoderTask` `0x08002f84` |
| initcall 表项 | `0x08002b91` | `0x080030fd` |

### 3.2 run 镜像（OEN 修复后）

| 项目 | `course_motor_run.bin` | `course_encoder_run.bin` |
| --- | ---: | ---: |
| BIN 字节 | 151,404 | 154,276 |
| BIN SHA-256 | `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d` | `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1` |
| ELF SHA-256 | `a910265aaca795a6bd845fda78c3dd897a3fcd7bd3db72355c5cd95fd47f300a` | `c90f02198630819ea600c70ad16c82f0e015b4b6717ed9c47208d066552730a7` |
| 初始 SP | `0x20018000` | `0x20018000` |
| 应用入口 | `MotorEntry` `0x08002b7c` | `EncoderEntry` `0x080030e8` |
| 应用线程 | `MOTOR_Task` `0x08002a74` | `EncoderTask` `0x08002f70` |
| initcall 表项 | `0x08002b7d` | `0x080030e9` |

（`__zinitcall_run_MotorEntry` 符号本身在 `0x0801cca4`，
`__zinitcall_app_feature_EncoderEntry` 在 `0x0801d3dc`；表中存的是函数指针。）

具体核对：

- 两版 `objcopy -O binary ELF` 均与交付 BIN **逐字节相同**；
  BIN 不是截断/空文件。
- `main` 反汇编先调用 `LOS_KernelInit`，再调用 `OHOS_SystemInit`，
  最后 `LOS_Start`；`OHOS_SystemInit` 遍历 initcall 表，表中包含
  `MotorEntry` / `EncoderEntry`。
- BIN 字符串中存在 `[MOTOR] ...`、`[ENCODER] ...` 启动/周期日志；
  电机 BIN 中没有 `LED_Task`/`EncoderTask`，编码器 BIN 中没有 `LED_Task`，
  没有发现交叉误链。
- 因此可以排除“非空但缺应用”。如果实板上看不到应用，优先检查是否烧录了
  原 HIHOPE 镜像、base 镜像或旧的 `car_*.bin`，而不是 demo 目录。

## 4. “已链接但启动失败”的区分

### 4.1 base BIN：已链接，但存在静态堆越界风险

`course_motor.bin` / `course_encoder.bin` 的 `OsMemSystemInit` 直接使用
`204800` 字节，并把堆尾设到 `0x20033cf0` 左右，高于
`_estack = 0x20018000`；这是课程包
`LOSCFG_SYS_HEAP_SIZE=200*1024` 与 96 KiB RAM 链接布局矛盾导致的。
这类镜像**属于“已链接但不应启动”**；实板若挂死/复位，堆越界是合理解释。

### 4.2 serial BIN：堆已修，但 OEN 检查会阻断 `motor_init()`

- `course_motor_serial.elf` 的 `OsMemSystemInit` 传递
  `0x200018f8`、`0x20016000`，堆长 `0x14708`（83,720 B）；
  编码器为 `0x20001908`、`0x20016000`，堆长 `0x146f8`（83,704 B）。
  反汇编中不再出现 `204800`。
- 但 `motor_verify_timer()` 对 TMR2/TMR4/TMR9 读取 `+0x44` 并检查
  `ubfx #15`；`_serial` ELF 中 `tmr_output_enable` 符号仍存在，
  `motor_tmr_init()` 也调用了它。AT32 的 `BRK.OEN` /
  `tmr_output_enable()` 只适用于高级定时器 TMR1/TMR8；TMR2/4/9 是通用
  定时器，OEN 回读 0，`motor_init()` 必然走 NG 分支。
- 后果：`MotorEntry` 和 `EncoderEntry` 虽然被调用，但
  `motor_init()` 返回 NG 后直接 `return`，不会创建 `MOTOR_Task` /
  `EncoderTask`。这就是“应用已链接、串口可能启动，但电机/编码器不工作”
  的根因。
- 证据：
  - `serialfix` 的 `motor_verify_timer` 反汇编：`ldr r3, [r3, #68]`
    + `ubfx #15`（两处）。
  - `runfix/evidence/old_motor_verify_timer.disasm.txt`、
    `runfix/evidence/old_motor_tmr_init.disasm.txt`。
  - `runfix/RUN_FIX_REPORT.md` §1、§4.1。

### 4.3 run BIN：OEN 阻断已消除，静态检查通过

- `course_motor_run.elf` / `course_encoder_run.elf` 的
  `motor_verify_timer()` 改为读取 CCTRL `[r3, #32]`，用 `ands`/`cmp`
  检查通道使能掩码；`tmr_output_enable` 符号已不存在。
- 应用入口/initcall、heap 修复、USART1 PA9/PA10 日志均保留；
  `runfix/verify_motor_run.json`、`verify_encoder_run.json` 的
  `all_checks_pass` 为 `true`。
- 仍**没有实板验证**：没有串口日志、没有烧录/复位记录；USART1/CH340
  路径、PWM 引脚、电机方向/死区仍待实测。

### 4.4 当前分类

- 空 BIN：排除。
- 非空但缺应用：排除；ELF 符号、initcall、BIN 字符串均证明应用在镜像内。
- 已链接但初始化失败：`_serial` 属此类（OEN 阻断）；`_run` 已移除该
  静态阻断，但仍需实板确认。
- 选错镜像：原 HIHOPE 镜像只有 `led_demo`，`car_*.bin` 是旧
  `openharmony-car` 应用，都不是本次 Task4 课程应用。

## 5. 报告更正清单

`COURSE_TASK4_REPORT.md` 需要做以下更正（本次只在文末加“交付后更正”
指针，未重写正文历史数据）：

1. **主交付物**：第 1、2、10 节仍把 `course_motor.bin` /
   `course_encoder.bin` 当主交付；应明确当前静态镜像是
   `course_motor_run.bin` / `course_encoder_run.bin`，其次是
   `*_serial.bin`；base 与 heapfix 是历史迭代，避免读者烧错。
2. **复现步骤**：第 7.1–7.3 只运行 `prepare_workspace.sh`、构建 base 产品、
   跑 base 校验；它**不能复现** `_serial` / `_run`。需要增加：
   - `heapfix/apply_heapfix.py`（或覆盖 `heapfix/target_config.h`）
   - `serialfix/apply_serialfix.py`
   - `runfix/apply_runfix.py`（或 `patch -p1 < runfix/motor_oen_fix.patch`）
   - 用 `runfix/verify_run_firmware.py` / `serialfix/verify_serial_firmware.py`
     及对应 JSON 校验
3. **源码覆盖层范围**：`src-course/` 不包含
   `target_config.h`、`at32f403a_407_board.c/h`，也不包含
   `runfix` 的 `motor.c` 修改；这些只在 `heapfix/`、`serialfix/`、
   `runfix/` 中。第 2 节目录树应补上这些目录和 `artifacts/*_run/`。
4. **串口结论**：第 6.3、8.7 仍写 USART2 PD5/PD6 未解决；serialfix 已改为
   USART1 PA9(TX)/PA10(输入，RX 关闭) 同步轮询，静态检查通过，但实板仍未
   验证。应把“未解决”改成“已静态迁移、待实板确认”。
5. **校验报告**：第 5 节表格对应 base `verify_*.json`；应补充
   `serialfix/verify_*_serial.json` 与 `runfix/verify_*_run.json`。
6. **哈希清单**：`firmware/SHA256SUMS.txt` 原先只列了 4 个 base/旧 BIN；
   已补列 `*_serial.bin` / `*_run.bin`，并与 `serialfix/SHA256SUMS.txt`、
   `runfix/SHA256SUMS.txt` 一致。
7. **MAP 说明**：`*.map` 可能被聚合镜像链接覆盖；本次实测同一个 ELF 的
   `__heap_start` 与 MAP 中的值不一致（ELF `0x200018f8`，MAP
   `0x20001858`）。不能用 MAP 中“没有应用符号”判断应用未链接，必须以
   ELF 的 `nm`/initcall 表为准。
8. **不要把 `_serial` 写成“静态检查全通过即可运行”**：`_serial` 的
   OEN 检查会在运行期阻断 `motor_init()`；`_run` 才移除该阻断。
   `serialfix/SERIAL_FIX_REPORT.md` 为保持其 `SHA256SUMS.txt` 完整性而
   未改动，其中第 7 节已注明“未排查 OEN”，后续修复见
   `runfix/RUN_FIX_REPORT.md`。

## 6. 原 PDF 与当前交付目录的差异

工作区内只有两份课程 PDF，没有生成过“报告 PDF”。课程 DOCX/PDF/MD 与交付
目录的差异是**文件名/入口名**，不是目录：

- 教程 `demo/motor/main.c` → 交付 `demo/motor/motor_demo.c`
- 教程 `ExampleEntry` → 交付 `MotorEntry`
- 教程 `User_main_task_create` → 交付 `EncoderEntry`

如果“原 PDF”指的是更早导出的报告 PDF，那么它若引用
`src-motor/`、`src-encoder/`，需要改为当前的 `src-course/`：
`src-motor`、`src-encoder` 是 2026-11-17 的历史快照，不是本次构建输入。
当前 `prepare_workspace.sh` 的 `SRC` 默认值是
`exp_2/task4/src-course`。

## 7. 未改动项

- 本次核对未修改任何源码、BIN、ELF、HEX、MAP、构建日志，也未生成新 BIN。
- `*_run.bin` 是同一工作区 16:07 的 runfix 产物，不是本次核对生成的，
  也没有覆盖旧文件；其 hash 与 `runfix/SHA256SUMS.txt` 一致。
- 旧 BIN 的 SHA-256 与 `firmware/SHA256SUMS.txt`、
  `serialfix/SHA256SUMS.txt`、`runfix/SHA256SUMS.txt` 一致，未被覆盖；
  本次逐项复核 `serialfix` 42 项、`runfix` 47 项、`src-course` 20 项，
  全部匹配。
- 未打开串口、未烧录、未连接硬件。

## 8. 2026-12-22 iCar 引脚修正补充

- 停转轮根因线索：旧 `src-course` 按原理图把 M2 接到 TMR2 CH3/CH4（PB10/PB11），
  但可工作 `iCar.bin` 证明 PB10/PB11 是普通 GPIO（车头大灯），四路电机实际为
  TMR4/PD14–15、TMR9/PE5–6、TMR2/PA0–1、TMR1/PE9–10（CH2C/CH1）。
- 2026-12-22 起 `src-course` 的 `motor.c`/`motor.h` 与 `motor_demo.c` 已按 iCar
  通道修正，`PIN_MAPPING_AND_ALGORITHM.md` 同步更新；旧 `course_*_run.bin`
  和 `runfix` 历史报告仍按旧映射保留，不再代表当前源码。
- `src-motor`、`src-encoder`、`openharmony-car` 历史副本仅做引脚/OEN 一致性
  修补（encoder PB13/PB12/EXINT13；TMR1 以外不调用 `tmr_output_enable`）；
  它们不是当前构建输入，历史 BIN 未覆盖。
- 本次未重新编译/烧录/串口操作；新映射需重编后再做实板逐轮确认。
