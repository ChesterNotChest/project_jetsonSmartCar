# Jetson 智能车实验

课程实验包含 Jetson 上位机使用记录，以及 AT32F403A 下位机的 OpenHarmony 4.1 / LiteOS-M 工程、构建脚本和固件。

## 实验与固件

| 任务 | 内容 | 入口 |
| --- | --- | --- |
| 任务二 | 轻量系统编译与烧录 | [课程说明](exp_2/task2/01.OpenHarmony基础-轻量系统编译与烧录.md)、[固件](exp_2/task2/firmware/) |
| 任务三 | LED 单灯控制 | [固件版本说明](exp_2/task3/firmware/README.md)、[构建脚本](exp_2/task3/course_build/) |
| 任务四 | 电机与编码器 | [固件版本说明](exp_2/task4/firmware/README.md)、[课程源码](exp_2/task4/src-course/)、[引脚映射](exp_2/task4/PIN_MAPPING_AND_ALGORITHM.md) |
| 任务五 | AHT20 温湿度采集 | [实验工程](exp_3/task5/README.md)、[温湿度固件](exp_3/task5/firmware/course_tem_hum.bin) |
| 任务六 | 光照、可燃气体、气压、PM2.5 | [实验工程](exp_3/task6/README.md)、[固件版本说明](exp_3/task6/firmware/README.md) |
| 任务七 | GPS / 北斗 | [UART7 源码](exp_3/task5/tem_hum/task7/uart7_gps/)、[GPS 固件](exp_3/task5/firmware/course_gps.bin) |
| 任务八 | 线程、等待、互斥锁、信号量、消息队列 | [实验工程](exp_3/task8/README.md)、[固件版本说明](exp_3/task8/firmware/README.md)、[串口预期](exp_3/task8/SERIAL_EXPECTED.md) |

[OpenSpec 工作状态](openspec/WORK_STATUS.md) 按任务记录实现、编译、实板观察和待处理问题。[下位机独立项目思考稿](docs/proposals/lower-controller-project.md) 讨论后续集成方向。

[下位机综合项目](project/README.md) 支持自定义路线行驶、标定和轨迹回读。实车实验使用 [R3 固件](project/dist/firmware-r3/route_car.bin) 和 [Windows 控制台](project/start_ui.cmd)。[路线编辑截图](image.png) 和 [结果回读截图](after.png) 记录了同一条五点路线的设置与运行结果。

## 构建与校验

构建在 WSL Ubuntu 中进行，使用课程匹配的 `vendor/device`、ARM GCC 10.3-2021.10、GN/Ninja，以及 Miniconda 的 `jetson` 环境。各任务目录保存对应源码、适配补丁和脚本；脚本中的本机路径需要按实际位置调整。

课程附件单独提供，放在 `exp_2/task2/附件/vendor` 和 `exp_2/task2/附件/device`。下载的完整 OpenHarmony 源码、课程原始附件和工具安装包保存在本地。雅特力 [公开外设库索引](https://at32.wisemcu.cn/AT32F403A_407/files.html) 可用于查询基础驱动和示例，板级工程使用课程匹配的适配。

每个 `firmware/` 目录保留烧录 BIN、已有 ELF/HEX/MAP 的唯一副本，以及相对路径校验清单。旧 BIN 原样保留，选择前查看版本说明。

```powershell
python tools/firmware_manifest.py --check
```

重新构建或增加固件后，用 `python tools/firmware_manifest.py --write` 更新清单。构建时间戳可能使重新编译后的字节和哈希发生变化。

## 串口与协作

- 本项目使用的观察流程：VDD 烧录，完成后切回 GND，释放烧录软件的串口，再以 115200、8N1、无流控打开串口并按 RESET。
- [串口共享工具](SERIAL_SHARE.md)：通过 Windows 热点共享下位机串口，支持双向读写及远程串口参数控制。
- [串口日志 CLI 设计参考](docs/proposals/serial-monitor-agent-log-cli.md)：配套 VS Code 扩展的设计材料；日志分析方式见 [AGENTS.md](AGENTS.md)。
- [飞书报告预写模板](exp_3/report-drafts/) 保存任务六至八的排版素材；在线报告已由用户继续补图和整理。

本机备份、编辑器配置、串口凭据、原始采集日志、重复产物、反汇编和临时飞书快照留在本地。提交保留源码、脚本、简要验证记录与编译产物。
