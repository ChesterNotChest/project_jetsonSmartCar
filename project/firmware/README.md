# route_car 基础固件

平台为课程 AT32F403A 适配、OpenHarmony 4.1 / LiteOS-M。基础阶段提供统一启动、电机 GPIO 低电平停车、PC1 待机心跳、固定生命周期线程和队列，以及 USART1 双向字节通道。

## 文件组织

| 目录 | 内容 |
| --- | --- |
| `product/route_car/` | 产品配置、内核配置、HAL 适配和链接目标 |
| `src/app/` | 唯一应用入口 |
| `src/platform/` | 板级初始化、资源表、失败停车和状态灯 |
| `src/serial/` | USART1 字节收发、环形缓冲、错误与完成计数 |
| `patches/` | 课程 BSP 的堆边界与串口桥接补丁 |
| `scripts/` | 隔离树准备、构建、打包和 ELF 检查 |

## 环境与构建

在 WSL Ubuntu 中使用 Miniconda `jetson` 环境的 Python 和 ARM GCC 10.3-2021.10。默认课程源码输入为 `~/ohos`，独立构建目录为 `~/ohos-route-car`，课程适配来自仓库 `exp_2/task2/附件/vendor` 和 `device`。

```bash
cd /mnt/e/project_jetsonSmartCar/project
bash firmware/scripts/prepare_workspace.sh
bash firmware/scripts/build_route_car.sh
```

准备脚本复制基础树并排除旧构建输出与版本库元数据，再安装课程适配和 `route_car` 产品。补丁依次为链接堆边界、USART1 双向桥接；输入文件和补丁前后 hash 随准备报告保存。

主产物位于 `project/dist/firmware/`：`route_car.bin`、`route_car.elf`、`route_car.hex`、`route_car.map`、`manifest.json` 和 `SHA256SUMS`。每次交付记录源码输入、编译器版本、补丁顺序、内存分布与检查结果；历史固件保留各课程目录。

## 串口与后续接入

运行串口为 USART1 PA9 TX / PA10 RX，115200、8N1、无流控。RX 中断收字节，有界 TX 通道发送；后续 change 03 接入分帧、CRC、路线事务与命令响应。

后续运动控制使用本阶段预留的运动线程与资源，采样使用独立工作线程。对象在启动创建并跨任务复用，资源调整同步平台资源表与内存验证。

实板步骤见 [验收方案](../docs/acceptance.md)。烧录后使用 GND 档运行，复位检查启动日志、待机灯与停车输出；串口日志分析采用仓库 Agent Log CLI。
