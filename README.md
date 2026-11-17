# Jetson 智能车工作区 — 配置与调试记录

> 生成时间：2026-11-10　｜　目标板：`jetson-desktop`（Jetson Orin，L4T R35.3.1 / Ubuntu 20.04.5，aarch64）

---

## 1. 连接信息

| 项 | 值 |
|---|---|
| 当前 IP | `10.105.138.175`（`wlan0`，网关 `10.105.138.41`） |
| 旧 IP | `192.168.137.41`（笔记本热点，已失效） |
| 用户 | `jetson`（密码 `yahboom`） |
| 免密登录 | 已配好，私钥 `~/.ssh/id_ed25519`（`survivor_wqw133@163.com`） |
| 远端的 key | `/home/jetson/.ssh/authorized_keys`（`600`，`.ssh` 为 `700`） |
| 工作目录 | `/home/jetson/2026_fall_Chester` |

```bash
ssh jetson@10.105.138.175
```

## 2. 远程桌面（xrdp + XFCE）

Windows 自带 `mstsc` 直连：

```powershell
mstsc /v:10.105.138.175
```

- 用户名 `jetson`，密码 `yahboom`；证书提示选"是"。
- 服务：`xrdp` / `xrdp-sesman` 均为 `active`，监听 `3389`；防火墙未启用，无需额外放行。
- 桌面选择：**XFCE**（`~/.xsession` → `exec startxfce4`），**仅影响 RDP 会话**，物理屏仍是原 GNOME。
- 为什么不用 GNOME：GNOME 3.36 的 mutter 在 `xorgxrdp` 上走 EGL 合成，画面"刷到一半卡住"，不可用。

相关文件（已备份）：
- `/etc/xrdp/startwm.sh` — 加了 `unset DBUS_SESSION_BUS_ADDRESS` / `unset XDG_RUNTIME_DIR`（不加会黑屏）
- `~/.xsession` — `exec startxfce4`
- `~/.xsessionrc` — 已精简，避免 GNOME 环境变量污染 XFCE

## 3. `app` 命令（SSH 里跑 GUI）

`~/.bashrc` 里原来的 alias 已替换为**自动找显示**的函数：

```bash
app() {
    cd /home/jetson/Rosmaster-App/rosmaster || return 1
    # 未设置 DISPLAY 时自动选 :0（物理屏）+ gdm 的 Xauthority
    ...
    python3 app_sim_run.py
}
```

- 交互式 SSH：直接 `app`
- 非交互 SSH：`ssh -t ... "bash -ic 'app'"`（否则不读 `.bashrc`，`python3` 也不是 conda 的）
- **窗口出现位置**：普通 SSH → **板子物理屏**；RDP 桌面里 → 远程画面；`ssh -X` → 本机屏幕

## 4. 车控指令调试结论

按钮最终执行 `python3 rosmaster_test.py <命令号> <速度>`：

| 命令号 | 动作 | 命令号 | 动作 |
|---|---|---|---|
| 1 | 前进 | 5 | 右转 |
| 2 | 后退 | 6 | 左转 |
| 3 | 右平移 | 7 | 停止 |
| 4 | 左平移 | | |

**实测结论：车控链路本身正常**，串口 `/dev/ttyUSB1` 正常，指令帧正常下发：

```
car_run: ['0xff','0xfc','0x7','0x11','0x1','0x1','0x14','0x0','0x2e']   # 前进
car_run: ['0xff','0xfc','0x7','0x11','0x1','0x7','0x14','0x0','0x34']   # 停止
```

### 原来"看不到输出"的三个原因

| # | 问题 | 后果 |
|---|---|---|
| 1 | 按钮用**相对路径** `rosmaster_test.py` | 从非 `rosmaster` 目录启动 → 每个按钮 `FileNotFoundError`，错误被吞 |
| 2 | `stdout=PIPE` 但**从不读取** | 子进程输出全进缓冲区，丢失；写满 64K 还会卡死 |
| 3 | 子进程 stdout 块缓冲 + `os._exit(-1)` 不 flush | 连 `print` 也拿不到 |

### 已实施的修复（`app_sim.py`）

- 绝对路径：`TEST_SCRIPT = APP_DIR/rosmaster_test.py`，子进程 `cwd=APP_DIR`
- 解释器用 `sys.executable`，启动加 `-u`、`PYTHONUNBUFFERED=1`
- 新增 `_spawn()` + `_drain_output()`：**持续读取管道**，同时打到终端和日志文件
- 日志路径：`~/2026_fall_Chester/logs/app_sim_commands.log`

调试时直接：

```bash
tail -f ~/2026_fall_Chester/logs/app_sim_commands.log
```

## 5. 尚未处理的问题（建议后续）

1. **Tk 线程安全**：`update_camera_frame()` 在子线程里直接 `self.image_label.config(...)`。
   规范做法是 `self.root.after(0, ...)`。目前多数情况能跑，但在特定时序会抛
   `RuntimeError: main thread is not in main loop`。
2. **串口双开**：GUI 自己的 `Rosmaster()` 占着 `/dev/ttyUSB1`，每个按钮又开一个进程开同一路串口。
   运动指令能下发，但两边同时读会把回传数据抢散，传感器反馈可能错乱。建议按钮改为复用 GUI 内的 `g_bot`。
3. **停止可能被锁住**：`last_time` 为 `0.5s/1s` 时，`execute_command_with_duration` 在持有
   `process_lock` 的情况下 `sleep`，这期间点"停止"要等锁，车会多走一点。
4. **开机自启是坏的**：`~/.config/autostart/sh.desktop` 调 `start_app.sh` → `python3 app.py`，
   而 `app.py` 引用了已不存在的 `rosmaster_main.MyRosmasterApp`，每次都崩：
   ```
   AttributeError: module 'rosmaster_main' has no attribute 'MyRosmasterApp'
   ```
   真正能用的是 `app_sim_run.py`。需要的话把 `start_app.sh` 改指向它。
5. **`xhost +`**（`.bashrc` 第 108 行）关掉了 X 访问控制，同网段任何人都能往你屏幕上画窗口。

## 6. 本机文件清单

### `backups\jetson\` — 板子上关键文件的快照

| 文件 | 说明 |
|---|---|
| `app_sim.py` | **修复版**（含 `_spawn`/日志） |
| `app_sim_run.py` | GUI 入口 |
| `rosmaster_test.py` | 车控命令脚本 |
| `Rosmaster_Lib\` | 串口驱动库（实际路径 `~/Rosmaster-App/py_install_V3.3.1/`） |
| `.bashrc` | 含改好的 `app` 函数 |
| `.xsession` / `.xsessionrc` | RDP 会话的 XFCE 启动配置 |
| `startwm.sh` | xrdp 会话启动脚本 |
| `backup_bundle.tar.gz` | 以上全部打包 |

### `debug\` — 调试过程产物

| 文件 | 说明 |
|---|---|
| `screenshots\app_shot.png` | 程序在**物理屏**上运行（含实时摄像头） |
| `screenshots\xfce_shot.png` | **RDP 会话内的 XFCE 桌面**（验证渲染正常） |
| `screenshots\ui_check.png` | 修复后 UI 复查（确认布局未被我改坏） |
| `screenshots\rdp_test.png` | 早期 xfreerdp 自环测试（全白，无参考价值） |
| `logs\app_sim_commands.log` | **车控指令日志**（修复后生成的样本） |
| `logs\xfce-install.log` | XFCE 安装日志 |
| `logs\rdp_test.log` | xrdp 重启 + 自环测试记录 |
| `logs\xfreerdp2.log` | RDP 客户端连接日志 |
| `scripts\app_probe.py` | 探针：接管被吞的子进程输出 |
| `scripts\app_verify.py` | 验证：从错误 cwd 启动是否仍工作 |
| `scripts\rdp_verify.sh` | 板子上的 RDP 自检脚本 |
| `lib\Rosmaster_Lib\` | 驱动库副本 |

## 7. 操作事故记录（重要）

在部署修复时，我用 PowerShell 的可展开字符串拼接命令，导致 `$(date ...)` 被本机提前求值，
`cp` 备份失败、`app_sim.py` 被写成 **0 字节**，且当时无备份。

已恢复：重传修复版并通过 `py_compile` 校验（11429 字节），UI 已截图比对确认与原来一致。
**原始字节文件未留存**（备份机制在事故之后才建立）。当前版本与原版的差异仅限第 4 节所述的子进程启动方式，
UI 布局、按钮定义、速度/持续时间逻辑均未改动。

教训：向远端写文件前必须先校验字节数再覆盖；跨 shell 传脚本一律走 base64，不要用会展开的字符串。
