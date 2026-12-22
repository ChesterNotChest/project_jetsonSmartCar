# 证据摘要：task4

## 1. 产物与构建

| 产物 | 大小 | SHA-256 |
| --- | ---: | --- |
| `course_motor_run.bin` | 151,404 B | `901956d59f7d8d6981e2f52ab3de3229b9ac114109d57dd052e556a79ae56a2d` |
| `course_encoder_run.bin` | 154,276 B | `4023e9581cfdc1d74de3bd292aaf39b7aa225eda40c0ecb8ced488e200e2f8f1` |

- 构建经历 base → heapfix → serial → run；run 版静态检查 `all_checks_pass: true`。
- run ELF 中 `MotorEntry`/`MOTOR_Task`、`EncoderEntry`/`EncoderTask` 与四路 EXINT 强符号均存在。
- run 版堆：电机 `0x200018f8..0x20016000`（83,720 B）、编码器 `0x20001908..0x20016000`（83,704 B）。
- 历史 run 版 `motor_verify_timer` 读 CCTRL，无 `tmr_output_enable`，无 `BRK.OEN`（旧引脚映射历史产物；新源码 TMR1 使用主输出 OEN，TMR2/4/9 不调用）。

## 2. 串口证据

### 2.1 OEN 历史阻断（修复前）

会话 `20261208_160257_COM9`：

```text
[MOTOR] verify TMR2 NG: pr=3999 div=1 tmren=1 oen=0
[ENCODER] motor_init NG; no thread created, outputs stopped
```

说明：这是本次额外加入的 OEN 预检导致的错误阻断，不是 run 镜像行为；课程 PDF 也对 TMR2/4/9 调用 `tmr_output_enable`。

### 2.2 电机 run

会话 `20261208_161243_COM9`：

```text
[MOTOR] cmd=100 pulse=2100 (+M1/M2, -M3/M4) elapsed_ticks=50
[MOTOR] cmd=200 pulse=2200 (+M1/M2, -M3/M4) elapsed_ticks=50
[MOTOR] cmd=300 pulse=2300 (+M1/M2, -M3/M4) elapsed_ticks=50
[MOTOR] cmd=400 pulse=2400 (+M1/M2, -M3/M4) elapsed_ticks=51
[MOTOR] cmd=500 pulse=2500 (+M1/M2, -M3/M4) elapsed_ticks=50
```

串口只证明命令/线程在跑；用户观察四轮中三轮转、一轮停。

### 2.3 编码器 run

会话 `20261208_161632_COM9`：

```text
[ENCODER] raw=0,-239,0,0 elapsed_ticks=1001 elapsed_ms=1001 tick_hz=1000
[ENCODER] rps_milli=0,-193,0,0 (1/1000 r/s)
```

时间：2026-12-08T08:19:34.842Z。第二通道（数组下标 1）有响应，其余通道多为 0；更早还有 `0,-237`、`0,-629`、`0,955` 等第二通道读数。

## 3. 用户实板事实

- 两个 run 镜像已实际烧录/运行并抓到串口。
- 四轮中三轮转动、一轮停转。
- 旧映射下停转根因未定位（2026-12-22 已定位为引脚映射错误，见第 5 节）；M2/M3 的 A/B 相接与原理图相反，会影响方向。
- 旧软件状态：三轮转动、一路停转；2026-12-22 引脚根因已定位，修正源码需重编后实板逐轮确认。

## 4. 未决项

- 停转轮根因：旧映射下未定位，2026-12-22 由 iCar 分析定位为引脚映射错误（待重编与实板复核）；其他电源/接线/机械因素仍需实板确认。
- 其余编码器通道无响应/计数异常。
- 1232 计数/圈、四路方向、PWM 实际频率、死区/饱和/刹车。
- 完整 MCU 型号、Flash 容量、原固件备份。
- 持续运行稳定性与高负载实时性。

## 5. 2026-12-22 iCar 引脚修正证据（静态分析/源码更新）

- 证据来源：对可工作 `下位机刷机/iCar.bin` 的 GPIO/IOMUX/CCR 静态分析，加上用户确认 iCar 可控制四轮、旧综合固件 FR→M2→PB10/PB11 实测闪车头大灯。
- iCar 通道表：id0=TMR4 CCR4/CCR3（PD15/PD14）、id1=TMR9 CCR1/CCR2（PE5/PE6）、id2=TMR2 CCR2/CCR1（PA1/PA0）、id3=TMR1 CCR2(CH2C)/CCR1（PE10/PE9）；PB10/PB11 为普通 GPIO 翻转，不是电机 PWM。
- 定时器观测：TMR1 CCTRL `0x41`（CH1+CH2C）并使用主输出 OEN；TMR2 `0x11`、TMR4 `0x1100`、TMR9 `0x11`；不启用 `TMR2_MUX_10`，启用 `TMR1_MUX_11`/`TMR4_MUX`/`TMR9_MUX`。
- 源码修正：`exp_2/task4/src-course/.../motor.c`、`motor.h`、`motor_demo.c` 与 `PIN_MAPPING_AND_ALGORITHM.md` 已更新；`src-motor`/`src-encoder`/`openharmony-car` 历史副本同步引脚/OEN 一致性；旧 `course_*_run.bin` 与旧 run 验证 JSON 作为旧映射历史保留，未覆盖。
- 边界：本次只做静态源码/文档修正；未重新编译、未烧录、未打开串口，修正后四轮与编码器实板表现仍待重编后逐轮确认（见 tasks.md 第 7 节）。
