# task4 源码覆盖层

本目录是 `exp_2/task2/附件` 真实课程包之上的**新增源码与产品包装**。它不替换课程包已有的任何文件；`prepare_workspace.sh` 会把 `device/`、`vendor/` 合并到隔离工作区。

## 目录

```
device/soc/artery/at32f4xx/bsp/bsp_encoder/
  bsp_encoder.c / bsp_encoder.h / BUILD.gn
    四路编码器 BSP：PA2、PB0、PB13、PB9 的 A 相 EXINT；
    Flash 向量强符号；32 位计数；LOS_IntLock 临界区。

vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/
  motor.c / motor.h / BUILD.gn
    TMR2（M1/M2）、TMR4（M3）、TMR9（M4）的 PWM 初始化、方向、停止、日志。
  motor_demo.c
    0..2000 渐速、50 ms、M1/M2 正转、M3/M4 反转的演示线程。

vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/
  encoder_demo.c / encoder_demo_config.h / BUILD.gn
    1 s 采样、原始计数、实际 tick 周期、milli-r/s 输出；
    默认 COURSE_ENCODER_DRIVE_PULSE=0（电机滑行，手转车轮）。

vendor/task4/course_motor/
  BUILD.gn / config.json / ohos.build / kernel_configs/debug.config
    独立产品 course_motor，链接 motor_ctrl + motor_demo。

vendor/task4/course_encoder/
  BUILD.gn / config.json / ohos.build / kernel_configs/debug.config
    独立产品 course_encoder，链接 motor_ctrl + bsp_encoder + encoder_demo。

prepare_workspace.sh
  从 ~/ohos 复制隔离工作区，覆盖真实课程包，再覆盖本目录。
```

## 说明

- 两个产品都不链接 `led_demo`，避免 LED 的 `APP_FEATURE_INIT` 进入最终镜像。
- `motor_ctrl` 与 `bsp_encoder` 都作为静态库被 `-Wl,--whole-archive` 链接。
- 编码器默认镜像不驱动电机；要台架驱动，修改 `encoder_demo_config.h` 的
  `COURSE_ENCODER_DRIVE_PULSE`（例如 400 = 10% 原始高电平时间），并确认车轮架空、限流、可立即断电后重编。
- 引脚差异与暂定算法见上级目录的 `PIN_MAPPING_AND_ALGORITHM.md`。
- 未操作硬件；`flash_approved=false`、`hardware_tested=false`。
