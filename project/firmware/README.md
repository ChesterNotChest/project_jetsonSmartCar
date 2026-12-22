# route_car 综合固件

基础设施阶段贡献：**yggdts**；综合集成与后续功能：**chester**。分项署名和原始实现见 [贡献记录](../docs/contributions.md)。

平台为课程 AT32F403A 适配、OpenHarmony 4.1 / LiteOS-M。单一镜像包含统一启动、固定线程与队列、四轮 PWM/编码器与速度闭环、路线任务状态机、MQ-2/PM2.5 定点采样、USART1 双向协议，以及双页 Flash 标定保存和启动加载。

## 文件组织

| 目录 | 内容 |
| --- | --- |
| `product/route_car/` | 产品配置、内核配置、HAL 适配和链接目标 |
| `src/app/` | 唯一应用入口 |
| `src/platform/` | 板级初始化、资源表、失败停车、状态灯和双页标定存储 |
| `src/serial/` | USART1 字节收发、CRC 帧、会话、请求去重和控制响应 |
| `src/motion/` | 四轮驱动、强编码器向量、实际 dt 闭环、里程计和标定动作 |
| `src/mission/` | 路线上传事务、任务状态机、倒计时、采样交接和结果分页 |
| `src/sampling/` | 共享 ADC2、TMR3 微秒时基、MQ-2 和 PM2.5 |
| `patches/` | 课程 BSP 的堆边界、串口桥接、空文本打印和 Flash 保留区补丁 |
| `scripts/` | 隔离树准备、构建、打包和 ELF 检查 |

## 环境与构建

在 WSL Ubuntu 中使用 Miniconda `jetson` 环境的 Python 和 ARM GCC 10.3-2021.10。默认课程源码输入为 `~/ohos`，独立构建目录为 `~/ohos-route-car`，课程适配来自仓库 `exp_2/task2/附件/vendor` 和 `device`。

```bash
cd /mnt/e/project_jetsonSmartCar/project
bash firmware/scripts/prepare_workspace.sh
bash firmware/scripts/build_route_car.sh
```

准备脚本复制基础树并排除旧构建输出与版本库元数据，再安装课程适配和 `route_car` 产品。补丁依次为链接堆边界、USART1 双向桥接、252 KiB 程序区与两页参数保留区；输入文件和补丁前后 hash 随准备报告保存。应用源使用 `-Os`，保留独立参数页的链接容量门槛。

主产物位于 `project/dist/firmware/`：`route_car.bin`、`route_car.elf`、`route_car.hex`、`route_car.map`、`manifest.json` 和 `SHA256SUMS`。每次交付记录源码输入、编译器版本、补丁顺序、内存分布与检查结果；历史固件保留各课程目录。

## USB 操作与软件验证

运行串口为 USART1 PA9 TX / PA10 RX，115200、8N1、无流控。RX 中断收字节，协议线程校验并排队，有界 TX 通道发送；运动线程独立推进控制、任务与持久化操作。Windows 从 `project/start_ui.cmd` 打开操作窗口，首次通过向导测量并保存标定，后续开机自动恢复。

对象在启动创建并跨任务复用，资源调整同步平台资源表与内存验证。保留区为 `0x0803F000..0x0803FFFF`，SAVE 在停车后擦写非当前页并最后提交；LOAD 与 DEFAULTS 更新 RAM。固件更新时保留参数需要在烧录器中选择相应擦除范围，重新整片擦除后由 UI 导入已保存的标定 JSON。

```bash
python3 tests/run_all.py
```

以上在 WSL 运行基础、运动、存储、采样、协议、任务、真实 C/Python 互操作与构建工具检查，结果写入 `evidence/host/integrated/result.json`。Windows 原生 Tk 测试另运行：

```powershell
.venv\Scripts\python.exe tests\editor\run_host_tests.py --evidence-dir evidence\host\editor
```

实板步骤见 [验收方案](../docs/acceptance.md)。烧录后使用 GND 档运行，复位检查启动日志、待机灯与停车输出；串口日志分析采用仓库 Agent Log CLI。
