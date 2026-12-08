# Task4 日志串口修复记录（USART2 PD5/PD6 → USART1 PA9/PA10）

## 1. 结论

已在独立隔离树 `/home/chest/ohos-task4-serial` 中，将 printf 日志路径从课程 BSP 原来的
USART2 PD5/PD6 + DMA + USART2 中断，改为 **USART1 PA9(TX) / PA10(仅输入，RX 关闭)，
115200 8N1，同步轮询 TX**。

- **PA9**：`GPIO_MODE_MUX` + 推挽，作为 USART1_TX。
- **PA10**：`GPIO_MODE_INPUT` + 无上下拉，保持高阻输入；**不驱动该引脚**，避免与板载
  CH340 的 TX 争用。
- USART1 接收器关闭（`usart_receiver_enable(..., AT_FALSE)`），不使能 USART 中断、
  DMA 和 NVIC 中断；`fputc()` 先轮询 `TDBE` 再写 `USART1->dt`，最后轮询 `TDC`。
- 未修改电机/编码器源码与行为函数；上一轮的单行 heap 修复保留。
- 未操作硬件、未打开串口、未烧录、未修改 `~/ohos`、原附件、现有 BIN/日志或 task3 文件。

## 2. 交付 BIN

| 文件 | 字节 | SHA-256 |
| --- | ---: | --- |
| `exp_2/task4/firmware/course_motor_serial.bin` | 151428 | `b1c84cefb727ac50214db5d57ef8ffc8e94631cebf308bd8211e9bad4cd6857a` |
| `exp_2/task4/firmware/course_encoder_serial.bin` | 154300 | `e049bed2f3e924922bc5907e481644d6f194bfa555341b8464e4fbf8f117888e` |

之前迭代版本 `*_serial.bin` 只存在于隔离构建目录，**没有写入/交付到 `firmware/`**，因此本次
直接使用既定文件名，未使用 `_v2`；`firmware/` 中所有旧 BIN 均保留且 hash 未变。

新 ELF/HEX/MAP 另存于：

- `exp_2/task4/artifacts/course_motor_serial/`
- `exp_2/task4/artifacts/course_encoder_serial/`

## 3. 改动范围

补丁：`exp_2/task4/serialfix/usart1_log_path.patch`（保留 CRLF，可在原课程树根目录用
`patch -p1 < ...` 应用；已用 pristine 副本实测可干净应用并与隔离树 hash 一致）。

仅改两个文件：

- `device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h`
  - `PRINT_UART` → `USART1`，时钟 → `CRM_USART1_PERIPH_CLOCK`
  - TX → `GPIO_PINS_9`（PA9），RX → `GPIO_PINS_10`（PA10），GPIO → `GPIOA`
- `device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c`
  - `uart_print_init()` 改为 USART1 PA9/PA10 初始化
  - 清除 `USART1_MUX`（该 remap 会把 USART1 移到 PB6/PB7），保持 PA9/PA10
  - 两次独立 `gpio_init()`：PA9 MUX 推挽；PA10 输入、无上下拉
  - `usart_init(USART1, 115200, 8BIT, 1STOP)`、无 parity、无硬件流
  - 仅 `usart_transmitter_enable(TRUE)`；`usart_receiver_enable(FALSE)`
  - 删除 USART2 DMA 发送、USART2 中断处理、DMA 时钟/NVIC 使能
  - `fputc()`：`USART_TDBE_FLAG` → `usart_data_transmit()` → `USART_TDC_FLAG`

电机、编码器、编码器 EXINT、PWM 源码和 heap 修复均未改。

## 4. 构建

在隔离树中构建，两个产品均成功：

```bash
cd /home/chest/ohos-task4-serial
export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PWD/prebuilts/build-tools/linux-x86/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_motor --ccache --no-prebuilt-sdk
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_encoder --ccache --no-prebuilt-sdk
```

退出码均为 0；日志末尾分别为 `course_motor build success`、
`course_encoder build success`。新日志：

- `exp_2/task4/serialfix/logs/course_motor_serial.build.log`
- `exp_2/task4/serialfix/logs/course_encoder_serial.build.log`

这些是**编译日志**，不是实板串口日志。

## 5. 静态验证证据

验证脚本：`exp_2/task4/serialfix/verify_serial_firmware.py`
报告：`verify_motor_serial.json`、`verify_encoder_serial.json`（`all_checks_pass: true`）。

关键证据（两个镜像相同）：

- `main` 以 `mov.w r0, #115200` 调用 `uart_print_init`。
- `uart_print_init` 字面量含 `0x40013800`（USART1）和 `0x40010800`（GPIOA）。
- 两次 `gpio_init`：先 `#512`（PA9），后 `#1024`（PA10）；**没有**合并的 `0x600`。
- 源码中 PA9 为 `GPIO_MODE_MUX`，PA10 为 `GPIO_MODE_INPUT`（board.c:139/146）。
- `usart_receiver_enable` 调用前 `r1 = r4`，`r4 = 0`，即接收器关闭。
- `fputc` 使用 USART1 基址，轮询 `0x80`（TDBE）和 `0x40`（TDC），无 DMA。
- `Usart2_send_byte` / `Usart2_send_data` / `Usart2_dma_channel_config` 均不存在；
  `USART2_IRQHandler` 只剩启动文件的 weak 默认项，不是本 BSP 的 strong handler。
- 启动/周期字符串存在：`[MOTOR] ...`、`[ENCODER] init OK`、`[ENCODER] raw=...`、
  `[ENCODER] rps_milli=...` 等。
- heap 修复保留：
  - motor：`__heap_start=0x200018f8`，`__heap_end=0x20016000`，
    `__heap_lenth=0x14708`（83720 B）
  - encoder：`__heap_start=0x20001908`，`__heap_end=0x20016000`，
    `__heap_lenth=0x146f8`（83704 B）
  - `OsMemSystemInit` 中仍是 `subs r2, r2, r0`，源配置仍是
    `__heap_end - __heap_start`，不是 `200*1024`。
- 行为函数反汇编逐指令一致（忽略链接地址）：
  - motor：`Motor_Command_To_Pulse`、`Motor_Set_Pwm`、`Motor_Stop`
  - encoder：`Motor_Stop`、`encoder_read_and_clear`、`encoder_milli_rps`、`encoder_init`
- 原始 6 个 BIN、4 个旧构建日志、原始课程源码关键文件 hash 均未变。

反汇编证据保存在 `exp_2/task4/serialfix/evidence/`，包括带源码交错的
`uart_print_init.*.disasm.source.txt`。

## 6. 复现/验证命令

```bash
cd /home/chest/ohos-task4-serial
python3 /mnt/e/project_jetsonSmartCar/exp_2/task4/serialfix/verify_serial_firmware.py \
  --build-dir /home/chest/ohos-task4-serial/out/slhsp104/course_motor \
  --product course_motor --kind motor \
  --baseline-elf /mnt/e/project_jetsonSmartCar/exp_2/task4/artifacts/course_motor_heapfix/course_motor_heapfix.elf \
  --baseline-bin /mnt/e/project_jetsonSmartCar/exp_2/task4/firmware/course_motor_heapfix.bin \
  --build-log /home/chest/ohos-task4-serial/serialfix/course_motor_serial.build.log \
  --report /mnt/e/project_jetsonSmartCar/exp_2/task4/serialfix/verify_motor_serial.json
```

encoder 把 `course_motor` 换成 `course_encoder`、`--kind encoder`、baseline 换成
`course_encoder_heapfix.*` 即可。

## 7. 限制与风险

- 本轮**没有**实板运行、串口监视或烧录，故 COM9 上的实际输出、启动时序和周期字符串
  尚未实测；只完成了编译和静态 ELF/源码核验。
- 轮询发送仍是同步阻塞；课程 `printf` 的 `dputs()` 会持有 `LOS_IntLock()`，115200 下
  一条 256 字节日志最坏约 22 ms 关中断。行为函数指令未变，但重日志下的实时性影响
  需后续实板确认。
- 按要求未排查/修复可能的 OEN 初始化失败；本固件用于后续串口诊断。
- 未操作/打开 COM9，未修改 task3 目录或文件。
