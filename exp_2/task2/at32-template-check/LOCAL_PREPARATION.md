# 本机准备与重连后的执行顺序

## 当前边界

记录日期：2026-11-24。用户已断开设备，本轮不继续 SSH、不操作串口、不复位、不擦除、不烧录。以下命令是后续重连时的操作依据，不是已执行记录。

- 原课程 OpenHarmony 无替换构建停在找不到 `HIHOPE-HH-SLHSP104` 产品；缺少的 `附件/Template` 尚未补齐。
- 官方原样模板和独立 UART Hello World 均已在本机编译、检查镜像格式。前者存在电机引脚冲突，禁止直接烧入小车。
- UART 镜像只供后续验证，尚未完成实板型号匹配及运行验收。
- 之前 Jetson 的 `/dev/myserial -> ttyUSB0` 已收到有效底盘反馈帧；这不是已经读出了 AT32 芯片 ID。重连后必须重新枚举。
- 尚无可确认恢复的底盘原固件；未执行 Flash 回读或任何擦写。

## 离线材料

生成文件均位于本目录被 Git 忽略的 `artifacts/` 中。

| 材料 | 本机位置 / 状态 |
| --- | --- |
| UART 镜像、ELF、HEX、map、构建日志和输入指纹 | `artifacts/uart-smoke/` |
| 官方 ISP Console Linux x86_64 V3.0.24 ZIP | `artifacts/tools/Artery_ISP_Console_Linux-x86_64_V3.0.24.zip`；ZIP CRC 检查通过 |
| 官方 Bootloader 协议 V2.1.0 ZIP | `artifacts/tools/Bootloader_V2.1.0.zip`；ZIP CRC 检查通过，内含 PM0005 UART V2.0.4、PM0007 启动说明 V2.1.0 |
| ISP CLI 使用说明 | `artifacts/tools/UM_ISP_Console_Programmer_EN.pdf` |
| WSL 解压工具目录 | `/home/chest/ohos-research/at32-isp-console`；已离线运行 `-?` 输出帮助，没有连接任何串口 |
| Linux 原生只读识别脚本 | `debug/scripts/at32_bootloader_identify.py`；不依赖 pyserial，可在 Jetson Python 3 使用，未实板验证 |

下载来源：[官方工具页面](https://www.arterytek.com/en/support/tools.jsp?index=6)、[ISP Console ZIP](https://www.arterytek.com/download/Program%20and%20Debug/Artery_ISP_Console_Linux-x86_64_V3.0.24.zip)、[Bootloader ZIP](https://www.arterytek.com/download/Program%20and%20Debug/Bootloader_V2.1.0.zip)。

ZIP SHA-256：

```text
Artery_ISP_Console_Linux-x86_64_V3.0.24.zip
c3966acc21c26dd0e535fc9ab115d62d2977cda704604608fd672fef3411bc67
Bootloader_V2.1.0.zip
cc37af2e98ed46f73ed2bed615f67c1c5b8a9401cb3778d7e09b3072cc1fb95b
```

**架构限制**：该官方 Console 是 x86_64 程序，可在本机 WSL 启动，不能直接作为原生程序运行在 aarch64 Jetson 上。通过 Jetson 烧录还需要完成并验收原生协议工具或串口桥接方案，不能把“下载工具成功”写成“远程烧录链路已打通”。只读识别脚本仅准备了第一步，不具备回读或写入 Flash 的功能。

## 本轮本机检查

- 两个 ZIP 均通过完整成员 CRC 检查，归档哈希如上；本机 UART BIN 大小和 SHA-256 与原构建清单一致，输入文件未改动。
- 两个 Python 脚本通过 AST 语法检查；识别脚本在 WSL Python 3.10 下可输出帮助。
- WSL socketpair 模拟通过三类识别命令的指令字节、ACK/NACK 处理、拒绝写入指令 `0x31` 的检查。模拟未覆盖真实 USB 串口、控制线、奇偶校验或板端协议兼容性。
- 官方 x86_64 Console 已在 WSL 离线输出 `-?` 帮助。未执行连接参数；Jetson 原生烧录工具兼容问题仍待处理。

## 重连后：先识别，不擦写

1. 用户通知恢复连接后再重试 SSH。确认底盘供电、车轮悬空、无自动控制程序占用串口；再次检查 `readlink -f /dev/myserial`、USB 物理路径及 `fuser`。雷达 `/dev/rplidar` 不是目标。
2. 核对芯片完整印字和课程手册开关照片。手册称板上开关为 `BOOT1`，厂商 PM0007 对 AT32F403A 的芯片条件则是 `BOOT0=1, BOOT1=0, BTOPT=1`。板上标签不可直接当成芯片信号，未对照照片前不要随意拨两个跳线。
3. 按确认过的板卡步骤，由用户切入 ROM Bootloader 并复位，USB 仍可留在 Jetson。物理开关和复位不能通过 SSH 凭空完成。
4. 把识别脚本复制到 Jetson 后，在串口已空闲且确认进入 ROM Bootloader 的条件下执行：

```bash
python3 at32_bootloader_identify.py --port /dev/myserial --bootloader-ready
```

脚本仅使用同步 `7F`、Set ISP `FA`、Get Version `01`、Get Device ID `02`，不会执行解除保护、擦除、写入、跳转或复位命令；不显式切换 DTR/RTS，退出时恢复 termios。操作系统及 USB 驱动在打开/关闭串口时仍可能影响控制线，因此仍须先核对板卡接线。端口已有持续数据时脚本拒绝发送同步字节，避免把 Bootloader 命令盲发给运行中的底盘应用。

依据 PM0005，原生协议识别使用 **115200 8E1（偶校验）**。课程截图的 ISP 软件配置为奇校验，不能未经验证照搬到原生协议实现；应记录实际识别结果。Set ISP 负载为 `02 03 54 41 14`，最后一字节为 XOR 校验。

官方 Console 的 `.ATmap` 提供产品 ID 与型号映射，例如 `AT32F403AVGT7_1024K.ATmap` 中 PID=`70050344`、Serial=`07`、FlashSize=`0400`、RAMSize=`0060`。这只是离线映射示例，不能作为当前实物型号结论。

## 后续门槛：备份，再烧录，再验收

1. 身份和容量确认后，准备匹配架构的工具，完整回读应用 Flash，并保存可恢复的选项字节信息。备份写入 `backups/YYYY-MM-DD/at32-original/`，记录芯片 ID、范围、工具版本；再次回读比对并核验传输前后 SHA-256。
2. 如果访问保护导致无法回读，立即停止。禁止为了备份执行 Access Unprotect / `--dfap`，也不能随意改选项字节；解除保护可能擦掉现有固件。此时需先取得确认可恢复的原厂镜像。
3. 根据实际型号调整宏和链接布局，重建 UART 校验镜像，再核对 Flash 基址、栈地址、向量表、BIN 哈希和备份恢复方案。
4. 满足上述门槛后，才执行必要擦除、下载和逐字节校验。没有把擦写命令写入一键脚本，避免离线准备被误运行成实板操作。
5. 按板卡说明切回正常启动并复位，用应用串口 **115200 8N1** 捕获一次 Hello World 和多次 alive。保留编译、下载校验及运行输出证据，必要时恢复原固件并验收底盘功能。

这条链路验证的是裸机编译与烧录，报告应如实注明，不等于原课程 OpenHarmony 系统编译与运行已完成。
