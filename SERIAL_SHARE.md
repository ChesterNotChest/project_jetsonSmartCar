# 串口共享

支持 TLS + 密钥认证、双向读写、波特率/校验位/RTS/DTR/BREAK 控制；同时连接一个客户端。

## 共享端（Windows）

当前 WYW 已配置：`COM9`，`115200 / 8N1`，热点地址 **`192.168.137.1:7443`**。在仓库根目录启动，`Ctrl+C` 停止：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\start_serial_share.ps1
```

其他电脑首次使用：安装依赖，按实际 COM 号初始化，再执行上述启动命令。

```powershell
python -m pip install pyserial==3.5 cryptography
python serial_share.py init --serial-port COM9
```

配置保存在 `%LOCALAPPDATA%\AT32SerialShare`；已有配置不会被初始化覆盖。自定义地址用 `init --host 地址 --allowed-network 网段`，自定义运行目录用 `init --directory 目录` 和启动器的 `-RuntimeDirectory 目录`。

## 接入端

连接共享端的热点并获取其 `%LOCALAPPDATA%\AT32SerialShare\connection.json`（包含密钥和证书指纹），单独发送给合作者，不放进仓库。

在接入端仓库根目录运行：

```powershell
python serial_share.py client --credentials connection.json
```

随后通过 **`rfc2217://127.0.0.1:2217`** 读写串口。Python 应用可用 `serial.serial_for_url()`；需要 COM 设备的应用配合支持 RFC2217 的虚拟串口工具。

普通 TCP 工具可加 `--protocol raw`，连接 `127.0.0.1:2217`，串口固定使用共享端配置的参数。
