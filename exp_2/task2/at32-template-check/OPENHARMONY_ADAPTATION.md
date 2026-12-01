# 课程附件替代方案核验

## 结论与证据边界

核验日期：2026-11-24。本轮仅在本机 / WSL 工作，没有连接或修改下位机。

可以复用官方裸机库中的芯片驱动、CMSIS 定义及部分时钟 / 串口代码，但仅靠这些不能直接补齐课程的 OpenHarmony 产品、内核和板级适配。更直接的基础已经找到并下载：雅特力公开的 OpenHarmony `vendor` 与 `device` 支持包。

官方 AN0289 第 3.3 节明确给出两个支持包仓库，说明把对应内容加入 OpenHarmony 4.1 源码的 `vendor`、`device` 后构建 `at32f403a_demo`，并说明默认打印串口为 USART1 PA9/PA10。

- [雅特力 AT32 OpenHarmony 开发环境说明](https://www.arterytek.com/file/download/3214)
- [官方 vendor 仓库](https://gitee.com/arterytek/vendor)
- [官方 device 仓库](https://gitee.com/arterytek/device)

这支持“从公开支持包改造成课程板适配”这条路线，不等于证明公开支持包就是老师原附件，也不等于小车所有功能已经适配。

## 已下载的原始支持包

| 仓库 | 本机固定提交 | 已核对内容 |
| --- | --- | --- |
| `vendor` | `46b4b13d8400538c20642e6a6fe371f38f420558` | `arterytek/at32f403a_demo/config.json` 声明 OpenHarmony 4.1、mini、LiteOS-M，包含产品构建、内核配置及示例 |
| `device` | `823ba6bb45ef4dd9484f726aa92a4a3848c36711` | 官方 AT-START-F403A 板配置、AT32F403A/407 芯片驱动、启动文件、链接布局、LiteOS-M 入口及 HAL 适配 |

给老师分发的 ZIP：`../附件/AT32_OpenHarmony_vendor_device_2026-11-24.zip`。

- 只含原始 `vendor/`、`device/` 两个顶层目录，保留上游 README / LICENSE，排除 `.git`。
- 共 447 个文件，1,093,697 字节。
- SHA-256：`4c4e2e374028e5a85bab5d624118ba0c617ecb83a94bf720474249e26eb151c4`。
- ZIP CRC 和每个文件的 SHA-256 均已校验；不含本项目改动、编译产物或原目录备份。

## 替换规模对照

| 层次 | 可直接参考 / 复用 | 仍需完成 |
| --- | --- | --- |
| 芯片外设 | 官方 GPIO、CRM、USART、TMR 等库 | 不能直接启用官方开发板引脚；小车 PD14/PD15 等接电机 |
| 系统启动 | 官方 OpenHarmony 支持包的启动、链接、`LOS_KernelInit`、`OHOS_SystemInit`、`LOS_Start` | 核对实际存储容量、向量和中断集成；不能拿裸机启动直接替换内核启动 |
| 时间基准 | 官方时钟配置和 `target_config.h` | 改时钟时必须同步 `OS_SYS_CLOCK`，不能只改裸机 PLL 参数 |
| 产品构建 | `at32f403a_demo` 的 config、GN、ohos.build、kernel config | 课程产品名、路径与显式链接库须统一修改 |
| 课程应用 | 仓库已有 task3 LED、task4 电机与编码器源码片段 | 补全头文件、声明和构建目标，核对 BSP API；不能认定片段是完整工程 |
| 板级外设 | 课程原理图、PC1 LED、USART1 PA9/PA10 接 CH340 | 逐项移植小车电机、编码器等 BSP，不能用官方 AT-START 示例替代小车功能验收 |

课程片段引用 `device/soc/artery/at32f4xx/util/util.gni` 与 `at32f4xxx_firmware`；上游使用 `device/soc/arterytek/at32f403a_407/util/util.gni` 与 `at32_firmware`。两者有相近的构建结构，但路径和模板名不一致，不能只改产品名称就宣称附件已恢复。

因此，这条方案保留 OpenHarmony / LiteOS-M，而不是退回纯裸机；工作范围是重建缺失的 SoC / 板级 / 产品适配，再接入课程应用。目标可以是功能等价，不应声称与未知原附件逐文件一致。

## 原目录备份及实际接入

备份位置：`backups/2026-11-24/openharmony-before-at32-support/`。

- `openharmony-original-vendor-device.tar.gz`：备份原始两个目录及其中符号链接。
- 归档 SHA-256：`7d3818d2d7bb71db200a1c39f0f49fed47d980d39cd4ec3917ca516e5cff379e`。
- `manifest.json`：逐文件 / 链接清单、校验结果、上游提交和新增路径。
- 首次校验未将 Git 符号链接分类，安全停止后修正校验方式；再次核验归档内容与当前源目录一致。
- 接入新增 443 个文件，仅增加 `vendor/arterytek`、`device/board/arterytek`、`device/soc/arterytek`；原 5,836 个文件 / 链接条目的指纹未变，没有删除其他厂商支持。

这相当于按官方说明补入支持目录，而不是把整个 `vendor` 和 `device` 清空。原课程 `HIHOPE-HH-SLHSP104` 尚未建立；目前先构建官方产品验证基础。

## 实际构建过程

已在原 `/home/chest/ohos` 工作树接入支持包并运行构建，不只是检查配置文件。补装了官方预编译 GN，使用系统 Ninja，并补齐 `libstdc++-arm-none-eabi-dev` 头文件包。使用 Conda 环境的可执行目录，确保 `genconfig` 可被找到。

```bash
cd ~/ohos
export PATH="$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PATH"
~/miniconda3/envs/jetson/bin/python build.py \
  --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name at32f403a_demo --ccache --no-prebuilt-sdk
```

- 产品识别、LiteOS-M 配置生成和 GN 生成已通过，输出 337 个目标；已经执行实际 ARM C/C++ 编译。
- 第一次进入编译时缺少 `<cstdarg>`；安装 ARM C++ 头文件包后已越过该错误。
- GCC 13 下曾退出 255：`json_utils.c:497` 的 `PRId64` 宏缺失。独立程序复现后定位到当前 Ubuntu ARM GCC / Newlib 组合；更换完整 ARM GCC 10.3 后已越过该错误，没有修改核心源文件。
- 后续补齐精确 Clang 15 / Ninja 1.11.0，再消除旧 pip hb 模块遮蔽后，**官方 OpenHarmony `at32f403a_demo` 已完整构建成功、退出 0，生成 BIN / HEX / ELF**。具体版本、独立问题及最终命令见 [工具链核对记录](TOOLCHAIN_AUDIT.md)。
- 尚未逐个编译 LED / 电机 / 编码器课程目标，没有烧录或运行验收；官方开发板镜像不是已适配的小车固件。之前成功的 UART BIN 仍然只是裸机产物，不能混淆。
- 包含 Conda PATH 和补齐 C++ 头文件后的两次原始构建日志另存于 `artifacts/ohos-support/`，不混入给老师的上游原包 ZIP。

## 教学附件公开检索

已使用 Web 与 Tavily 检索课程完整产品名、缩写、AT32 + HiHope / 润开鸿、Template + vendor/device，并核对公开代码仓及官方说明。Tavily 部分请求遇到传输失败，成功返回的结果也包含不同芯片的无关开发板，未作为附件证据。

实际检查了 [HiHope 文档仓库](https://gitee.com/hihope_iot/docs) 的 HEAD `99c62c56db5a848b6d259d298e8810594201cd42` 文件树：与小车相关的公开目录是 `Pegasus-Smart-Car`，其原理图名称对应 Hi3861，不能拿来替代 AT32 课程附件。没有在该次文件树检索中发现 AT32、SLHSP104 或 Template 对应材料。

[润和官方介绍](https://www.hoperun.com/news/newDetail/66013de8806684014b0d68e7)能确认其人工智能 ROS 无人车采用 AT32 开发平台、支持 OpenHarmony 轻量系统；该介绍不是课程源码下载页。

**当前准确结论是：找到可下载的同芯片官方 OpenHarmony 支持包；尚未找到并验证这门课程原版 `附件/Template` 的公开下载。** 未检索到不代表从未公开，后续仍可向老师或供应商核实原始交付包。
