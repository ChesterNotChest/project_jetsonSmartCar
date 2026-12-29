# Spec Delta

## Purpose

定义 `route_car` 单一固件产品的基础运行契约，覆盖单一入口与板级初始化、链接堆边界、252 KiB Flash 程序上限与末两页标定保留区、Flash 存储平台接口、固定生命周期线程与队列资源、USART1 双向底层通道、资源冲突表、独立可复现构建以及 USB 供电与 DTR/RTS 行为，为后续运动、串口、任务与采样能力提供稳定底座。

## ADDED Requirements

### Requirement: 单一 route_car 产品与入口

项目 SHALL 将 `route_car` 作为独立 OpenHarmony 4.1 / LiteOS-M 产品交付，产品目录 SHALL 按课程真实产品布局包含 `BUILD.gn`、`config.json`、`kernel_configs/`、`ohos.build` 与 `hals/` 适配目录，并使用单一应用入口、统一板级初始化、单份中断向量与统一复位流程；复位完成后四轮输出保持停车，状态 LED 与启动日志给出待机提示，课程独立演示入口不链接进综合镜像。

#### Scenario: 产品目录布局完整

- **WHEN** 检查 `firmware/product/route_car/` 与隔离树安装后的 `vendor/hihope/route_car/`
- **THEN** 目录包含 `BUILD.gn`、`config.json`（product_name 为 `route_car`、board `slhsp104`、kernel `liteos_m`）、`kernel_configs/`、`ohos.build` 与 `hals/`，课程原产品目录 `vendor/hihope/HIHOPE-HH-SLHSP104/` 保持原样

#### Scenario: 单一入口链接

- **WHEN** 检查 `route_car.elf` 的初始化段、入口符号与映射文件
- **THEN** 镜像包含唯一的 `route_car` 应用入口，板级初始化与四轮停车输出在启动阶段执行一次，状态 LED 进入待机指示

#### Scenario: 复位后待机

- **WHEN** 开发板在倒计时、运行或待机期间复位或重新上电
- **THEN** 固件重新执行统一板级初始化，四轮输出保持停车，串口发送启动标识，RAM 中路线、结果与会话为空；标定在初始化后从 Flash 最新有效保存记录自动加载，无有效记录时保持未校准默认值

#### Scenario: 独立演示入口不进入镜像

- **WHEN** 检查 `route_car.elf` 的符号表、初始化调用段与字符串
- **THEN** 课程独立 demo 入口、演示线程和独立串口日志初始化均不参与综合镜像链接

### Requirement: 链接堆边界与静态内存预算

系统 SHALL 将 LiteOS-M 堆大小定义为链接符号 `__heap_end - __heap_start` 的差值，并校验堆终点不越过链接栈限制与 96 KiB RAM 顶端；`route_car.map` SHALL 给出各段、堆、栈、线程栈与静态缓冲占用，为全部固定资源保留可核对余量。

#### Scenario: 堆边界正确

- **WHEN** 检查 `route_car.elf` 反汇编、链接映射与 `target_config.h`
- **THEN** `LOSCFG_SYS_HEAP_SIZE` 由 `__heap_start` 与 `__heap_end` 相减得到，镜像中不存在 `200*1024` 或 `0x32000` 固定堆常量

#### Scenario: MAP 与 RAM 预算

- **WHEN** 汇总 `route_car.map` 的 RAM 段、`__heap_start`、`__heap_end`、`__stack_limit`、栈与资源表
- **THEN** `__heap_end <= __stack_limit` 且栈顶不超过 96 KiB RAM 顶端，静态 RAM、固定线程栈、队列与堆占用总和保留记录在 `evidence/build/` 的记录中

#### Scenario: 资源超限链接阻断

- **WHEN** 固定线程栈、队列或静态缓冲使 RAM 或链接堆边界超限
- **THEN** 链接阶段报错并返回非零退出码，构建不产出可烧录镜像

### Requirement: Flash 程序上限与标定保留页

系统 SHALL 将 256 KiB Flash 末两个 2 KiB 页 `0x0803F000`/`0x0803F800` 保留给标定双页持久化，并将程序镜像链接与装载限制在 252 KiB（`0x08000000..0x0803F000`）；镜像越界或与保留页重叠时链接与构建检查 SHALL 失败并阻断产出；启动时 SHALL 在标定自动加载前初始化 Flash 存储后端。

#### Scenario: 程序镜像限制在 252 KiB

- **WHEN** 链接并生成 `route_car` 镜像
- **THEN** 映射文件与构建检查确认 `_flash_end <= 0x0803F000` 且全部装载段位于 `0x08000000..0x0803F000`，manifest 记录 252 KiB 上限与保留区地址

#### Scenario: 镜像越界或重叠阻断

- **WHEN** 程序段或静态数据延伸进入 `0x0803F000..0x08040000` 或链接结果超过 252 KiB
- **THEN** 链接/构建检查返回非零退出码并停止产出可烧录镜像，报告越界地址或重叠段

#### Scenario: 保留页符号与后端校验

- **WHEN** 检查 ELF 与源码
- **THEN** `__calibration_start`/`__calibration_end` 分别等于 `0x0803F000`/`0x08040000`，`flash_store` 后端拒绝越出保留区的读写擦除，启动流程先初始化后端再执行自动加载

### Requirement: 固定生命周期的线程、队列与锁

系统 SHALL 在启动阶段一次性创建并持续复用编号固定的线程、消息队列、互斥锁与信号量，运行期通过资源表管理所有权、优先级、栈大小与容量；运行路径 SHALL 停止动态创建、删除内核对象和堆分配，启动创建失败时保持四轮停车并报告初始化失败。

#### Scenario: 启动创建并持续复用

- **WHEN** `route_car` 完成启动初始化
- **THEN** 运动、串口接收/命令、串口发送与采样线程及各自有界队列和锁均已创建并登记在资源表中，连续执行多个任务时这些句柄保持不变

#### Scenario: 运行期无堆分配释放

- **WHEN** 连续上传、提交、执行和回读多个任务
- **THEN** 启动完成后不调用动态内存分配或释放，不创建或删除线程、队列与互斥锁，内核堆空闲量与资源表一致

#### Scenario: 启动失败安全停车

- **WHEN** 任一线程、队列、互斥锁或信号量创建失败
- **THEN** 固件停止电机输出并保持停车，通过启动日志与状态 LED 报告资源初始化失败，任务接口保持不可执行状态

### Requirement: USART1 双向底层通道

系统 SHALL 将 USART1 PA9/PA10 配置为 115200 8N1、无流控的双向底层通道：PA9 为复用推挽 TX，PA10 为输入上拉 RX，接收中断把字节写入 1024 字节有界环形缓冲并统计溢出，发送路径提供有界容量、完成计数与错误计数，关中断区间保持短时。

#### Scenario: 引脚与参数

- **WHEN** 检查初始化后的 USART1 寄存器与 GPIO 配置
- **THEN** 波特率为 115200、8 数据位、1 停止位、无校验、无硬件流控，PA9 为复用推挽输出，PA10 为输入上拉，发送与接收均使能，USART1 保持 PA9/PA10 默认映射

#### Scenario: 接收有界缓存与溢出恢复

- **WHEN** 连续输入超过环形缓冲容量的字节或触发 USART1 接收溢出标志
- **THEN** 驱动保留已接收的完整字节、累加溢出计数、丢弃超限部分并清除错误标志，后续字节序列仍可被完整接收

#### Scenario: 发送不阻塞控制路径

- **WHEN** 控制线程或编码器中断运行期间发送队列达到容量上限
- **THEN** 发送接口返回有界失败或累加丢弃计数，已完成字节数可查询，运动控制周期与编码器计数保持运行

#### Scenario: 临界区边界

- **WHEN** 触发 USART1 中断或执行字节收发
- **THEN** 临界区仅包含寄存器读写与游标更新，格式化和长时间等待位于临界区之外

### Requirement: 资源冲突表与引脚归属

系统 SHALL 在资源表中登记每个外设、定时器、中断向量、GPIO 引脚与 RTOS 对象的唯一所有者，覆盖 TMR1/2/4/9 电机 PWM（TMR1 为高级定时器，仅其使用主输出 OEN）、四路 EXINT 编码器、USART1、ADC2 通道与 PC8、TMR3 脉冲定时、PC1 状态 LED 和 SysTick；构建检查 SHALL 验证不存在重复初始化与重复中断处理。

#### Scenario: 资源表覆盖全部外设

- **WHEN** 核对资源表与 `route_car` 源码
- **THEN** TMR4 CH3/4 PD14/PD15（M1/id0）、TMR9 CH1/2 PE5/PE6（M2/id1）、TMR2 CH1/2 PA0/PA1（M3/id2，默认映射且无 `TMR2_MUX_10`）、TMR1 CH1/CH2C PE9/PE10（M4/id3，`TMR1_MUX_11` 与 OEN）、M1/id0 PB14/PB15、M2/id1 PB8/PB9、M3/id2 PA2/PA3、M4/id3 PB0/PB1（对应 EXINT15_10 line14、EXINT9_5 line8、EXINT2 line2、EXINT0 line0，按 iCar.bin id0..id3 通道对）、USART1 PA9/PA10、ADC2 CH4 PA4、ADC2 CH6 PA6、PC8、PC1、TMR3 与 SysTick 各有唯一归属和初始化入口，PB10/PB11 与旧编码器 PB13/PB12 不登记为当前占用

#### Scenario: 中断向量唯一

- **WHEN** 检查 ELF 向量表与强符号定义
- **THEN** `EXINT0_IRQHandler`、`EXINT2_IRQHandler`、`EXINT9_5_IRQHandler`、`EXINT15_10_IRQHandler`、`USART1_IRQHandler` 与 SysTick/LiteOS tick 处理各只有一个强符号定义，向量表项指向对应处理函数

#### Scenario: 引脚与定时器复用无冲突

- **WHEN** 汇总 GPIO 复用与定时器使用配置
- **THEN** 电机、编码器、串口、ADC、LED 与脉冲定时所用引脚和定时器互不重叠，TMR2/4/9 使用 CCTRL 通道使能/极性位校验且不调用 `tmr_output_enable`，TMR1 使用 `TMR1_MUX_11`、CH1+CH2C 配置、CCTRL 与主输出 OEN 校验，TMR3 保留给 PM2.5 脉冲时序

### Requirement: 独立可复现构建

项目 SHALL 通过 `firmware/scripts/` 的准备与构建脚本在独立 WSL 隔离树中安装课程 `vendor/device`、按真实产品布局安装 `vendor/hihope/route_car/`、叠加 `firmware/src/` 并按记录顺序应用补丁，产出 `dist/firmware/route_car.{bin,elf,hex,map}`、manifest、`SHA256SUMS` 与 `evidence/build/` 检查报告；manifest SHALL 记录输入 hash、补丁、工具版本、退出码、产物 SHA-256、RAM/Flash/保留区、堆与资源表，发布构建不含测试钩子符号，`exp_2/`、`exp_3/` 保持原样。

#### Scenario: 从干净隔离树构建

- **WHEN** 在不含 `out`、`.repo`、`vendor`、`device` 的新隔离树执行准备与构建脚本
- **THEN** 脚本复制基础源码树、安装课程 `vendor/device`、按课程布局安装 `route_car` 产品目录与源码、按顺序应用补丁并调用 `build.py --product-name route_car`，构建退出码为 0 且生成 BIN、ELF、HEX、MAP

#### Scenario: 输出校验与追溯

- **WHEN** 检查 `dist/firmware/manifest.json`、`SHA256SUMS` 与 `evidence/build/` 报告
- **THEN** manifest 记录输入树 hash、补丁列表及顺序、ARM GCC 10.3-2021.10 与 OpenHarmony 4.1 版本、构建退出码、每个产物 SHA-256、RAM/Flash、252 KiB 程序上限与标定保留区、堆边界、线程/队列资源表与测试/实板索引，`resource_table.json`、`foundation_check.json` 与 manifest 一致，全部 SHA-256 复核通过

#### Scenario: 历史资料保持原样

- **WHEN** 比较准备构建前后的 `exp_2/`、`exp_3/` 目录 hash 与既有固件清单
- **THEN** 课程源码、历史固件与校验清单保持原样，综合产物全部使用 `route_car` 前缀

### Requirement: USB 插拔、供电与 DTR/RTS 行为

固件 SHALL 在 GND 档运行、软件验证完成后按 VDD 档集中烧录最终综合镜像并切回 GND 复位，默认支持 USB 保持连接完成全流程，并支持电池独立供电下的可选脱线执行；实板验收 SHALL 量测 USB 插拔、串口打开关闭与 DTR/RTS 电平对 MCU 供电、复位和标定自动加载的影响，将端口打开参数和供电结论写入 `evidence/hardware/foundation/`，供窗口打开串口时禁用自动复位并区分同次上电与复位。

#### Scenario: 电池独立供电

- **WHEN** 在可选脱线验收中开发板由电池供电、USB 串口线拔出且已收到执行受理
- **THEN** 固件保持原有倒计时与任务运行，电机与编码器继续由电池供电工作，串口断开不改变任务状态与倒计时截止时间；默认验收保持 USB 连接完成同一任务

#### Scenario: USB 插拔与复位量测

- **WHEN** 依次插拔 USB、打开和关闭串口并改变 DTR/RTS 电平
- **THEN** 记录各操作后的电源电压、MCU 是否复位、会话 token 是否变化、复位后四轮停车行为及 Flash 标定自动加载结果，形成窗口打开串口的端口参数、历史 USB 回归测试用例与复测记录

#### Scenario: 烧录与运行档位

- **WHEN** 执行烧录与运行验证
- **THEN** 软件主机测试、ARM 构建与 DSH 复查完成后仅集中烧录最终综合镜像一次，烧录在 VDD 档完成，运行前切回 GND 档并复位，串口运行参数记录为 USART1 PA9/PA10、115200、8N1、无流控
