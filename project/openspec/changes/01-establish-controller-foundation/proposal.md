# Proposal

## Why

课程固件按演示功能拆分为独立产物，固定 200 KiB 堆越过 AT32F403A 的 96 KiB RAM 边界，USART1 接收器关闭且日志发送使用阻塞轮询，各演示分别持有入口、线程和中断配置；现有 01 基线构建允许 1000 KiB Flash 上限，未为标定持久化保留页。路线自主执行需要形成单一 `route_car` 产品，使启动、堆、串口、线程队列、Flash 程序上限与保留页、引脚资源具有确定边界和可复现构建。

## What Changes

- 建立 `route_car` 独立产品与单一入口，按课程真实产品布局提供 `BUILD.gn`、`config.json`、`kernel_configs/`、`ohos.build` 与 `hals/` 适配目录，统一板级初始化、启动流程和复位停车状态；仓库 `exp_2/`、`exp_3/` 课程源码与历史固件保持原样。
- 将 LiteOS-M 堆大小改为链接符号 `__heap_end - __heap_start`，核对链接堆、栈和 96 KiB RAM 余量并审计 MAP。
- 在启动阶段一次性创建并持续复用运动、串口、采样等固定线程、队列、互斥锁与信号量，运行期停止动态创建、删除和堆分配；登记静态资源表。
- 为标定持久化建立平台 Flash 存储接口并保留 256 KiB Flash 末两个 2 KiB 页 `0x0803F000`/`0x0803F800`（页 0/页 1）；将程序镜像链接范围限制在 252 KiB（`0x08000000..0x0803F000`），链接脚本与构建检查在镜像越界或与保留页重叠时失败并阻断产出；启动流程在标定自动加载前初始化 Flash 存储后端。
- 改造 USART1 PA9/PA10 为 115200 8N1 双向底层通道：开启 PA10 RX 与接收中断，RX 写入有界环形缓冲并统计溢出，TX 提供有界发送与完成计数，缩短关中断区间。
- 建立资源冲突表，按 iCar id0..id3 固定 TMR4/9/2/1 电机 PWM（含 TMR1 高级定时器 OEN 与 CH2C）、四路 EXINT 编码器、USART1、ADC2/PC8 采样、TMR3 脉冲定时、PC1 状态 LED 与 SysTick 的归属，移除 PB10/PB11 与 `TMR2_MUX_10` 占用。
- 提供 WSL 隔离树准备、补丁应用、`route_car` 交叉编译与打包脚本，输出 `dist/firmware/route_car.{bin,elf,hex,map}`、`dist/firmware/manifest.json`、`dist/firmware/SHA256SUMS` 与 `evidence/build/{resource_table,foundation_check}.json`，manifest 字段与 07 综合交付保持一致，记录输入 hash、工具版本、补丁顺序、RAM/Flash、堆范围与资源表。
- 记录 GND 档运行、VDD 档集中烧录最终综合固件后切回 GND 复位、电池独立供电、USB 插拔及 DTR/RTS 对复位影响的实板测量，形成窗口串口配置与历史 USB 回归测试输入；默认 USB 保持连接，脱线运行为可选验收。

## Capabilities

### New Capabilities

- `controller-foundation`: 单一 `route_car` 产品入口、链接堆边界、252 KiB Flash 程序上限与末两页保留区、Flash 存储平台接口、固定生命周期线程/队列/锁、USART1 双向底层通道、资源表冲突核对、可复现独立构建及 USB 供电与 DTR/RTS 行为。

### Modified Capabilities

无。

## Impact

- 依赖起点：无；为 02、03、04、05、06 提供单一构建入口、线程/队列/锁资源、串口底层与资源表。
- 源码与脚本：`firmware/product/route_car/`、`firmware/src/app/`、`firmware/src/platform/`（含 `flash_store` 与链接保留区检查）、`firmware/src/serial/uart1_port.*`、`firmware/scripts/`；测试：`tests/foundation/`、`tests/build/`；证据：`evidence/build/`、`evidence/hardware/foundation/`。
- 合同建议：串口底层与 03 协议层的接口边界写入实现说明，资源表与 Flash 保留页/程序上限作为各 change 共享输入，Flash 记录格式遵循 `docs/contracts.md` 扩展节。
