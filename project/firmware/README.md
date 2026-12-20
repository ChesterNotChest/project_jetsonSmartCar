# route_car 固件（change 01：controller-foundation）

单一 `route_car` 产品：一个应用入口、一套板级初始化、一份中断向量表、固定生命周期
线程/队列/锁、USART1 双向底层通道与可复现隔离构建。为 02–07 提供统一底座。

## 1. 目录与来源

| 路径 | 内容 | 来源 |
| --- | --- | --- |
| `product/route_car/` | 产品目录：`BUILD.gn`、`config.json`、`kernel_configs/`、`ohos.build`、`hals/`、`demo/BUILD.gn` | 布局镜像课程真实产品 `exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104/` |
| `product/route_car/hals/` | `utils/sys_param/`、`utils/token/` 适配文件 | 逐字复制课程 hals（SHA-256 见 `evidence/build/product_layout.json`） |
| `product/route_car/kernel_configs/debug.config` | 内核配置 | 复制课程 `debug.config` |
| `src/` | 应用源码（`app/`、`platform/`、`serial/`） | 本 change 实现；叠加安装为 `vendor/hihope/route_car/demo/route_car/` |
| `patches/` | `0001-heap-from-linker.patch`、`0002-usart1-bidirectional.patch` | 按编号顺序应用；02 起追加 `0003-motor-oen-cctrx.patch` |
| `scripts/` | 准备 / 构建 / 核验 / 清单脚本 | 本 change 实现 |

课程原产品目录 `vendor/hihope/HIHOPE-HH-SLHSP104/` 与仓库 `exp_2/`、`exp_3/`
全部保持原样；综合产物一律使用 `route_car` 前缀。

## 2. 隔离树路径与工具版本

- 隔离树默认 `$HOME/ohos-route-car`（`ROOT` 环境变量可改）。
- OpenHarmony 源码树：`$HOME/ohos`，不存在时回退 `$HOME/openharmony4.1`
  （本机实际路径；`OHOS_SRC` 可显式指定）。脚本只读该树，绝不写入。
- 课程附件：`exp_2/task2/附件/vendor`、`device`（`PKG` 可改）；本机未放置附件时
  脚本从源码树内已安装的课程包回退安装（`evidence/build/prepare_workspace.log`
  记录实际来源）。
- 工具链：系统 `arm-none-eabi-gcc`（本机 10.3.1，Ubuntu 包
  `gcc-arm-none-eabi 15:10.3-2021.07-4`）；gn/ninja 来自树内
  `prebuilts/build-tools/linux-x86/bin/`；Python 3.10+。
- 课程文件为 CRLF 行尾：准备脚本在应用补丁前就地转 LF（补丁在仓库内保持 LF），
  记录补丁前后 SHA-256。

## 3. 补丁顺序

1. `0001-heap-from-linker.patch`：`LOSCFG_SYS_HEAP_SIZE` 改为
   `((uint32_t)((uintptr_t)&__heap_end - (uintptr_t)&__heap_start))`，
   消除固定 200 KiB 堆越界。
2. `0002-usart1-bidirectional.patch`：`PRINT_UART` 改 USART1 PA9/PA10、
   115200；`uart_print_init` 去除 DMA/USART2，开启发送与接收；保留启动前轮询
   `Usart1_send_byte`。NVIC 与 RDBF/ERR 中断由 `src/serial/uart1_port.c` 接管。

后续 change 按编号追加（02：`0003-motor-oen-cctrx.patch`），顺序在
`evidence/build/input_tree.json` 与 manifest 中登记。

## 4. 构建与产物

```bash
cd project/firmware/scripts
bash prepare_workspace.sh            # 隔离树 + 课程包 + 产品 + 补丁 + 记录
bash build_route_car.sh              # 交叉编译 + 产物收集 + 核验 + manifest
```

产物：

| 路径 | 内容 |
| --- | --- |
| `project/dist/firmware/route_car.{bin,elf,hex,map}` | 唯一烧录/核验产物 |
| `project/dist/firmware/manifest.json` | 07 交付契约字段：输入树 hash、补丁顺序、工具版本、退出码、产物 SHA-256、RAM/Flash、堆范围、资源表索引 |
| `project/dist/firmware/SHA256SUMS` | 产物哈希清单 |
| `project/evidence/build/resource_table.json` | 线程/队列/锁与资源冲突表最终值 |
| `project/evidence/build/foundation_check.json` | 15 项静态核验（C01–C15） |
| `project/evidence/build/{prepare_workspace,build_route_car}.log` | 命令日志 |

注意：
- 课程 soc 配置把链接 MAP 文件名硬编码为 `HIHOPE-HH-SLHSP104.map`，
  收集时重命名为 `route_car.map`（构建日志有 NOTE）。
- design 决策 6 原文的 `--no-prebuilt-sdk` 参数在本树 hb（OpenHarmony 4.1）
  中不存在，构建命令省略之；`--ccache` 与 `CCACHE_DISABLE=1` 同时给出，
  后者生效（禁用 ccache 保证可复现）。

## 5. 主机测试

```bash
python tests/build/test_product_sources.py   # 仓库侧布局/入口（无需构建）
make -C tests/foundation test                # C 主机桩测试（WSL gcc）
python tests/build/test_manifest.py          # 构建后产物/manifest 一致性
```

## 6. 复现核对（README 与 manifest 一致性）

从干净环境复跑后核对：`firmware/README.md` 中的路径与
`dist/firmware/manifest.json` 字段一致——`source.input_tree` = 第 2 节树路径、
`toolchain.gcc` 版本号与第 2 节一致、`patches.list` = 第 3 节顺序、
`artifacts` 哈希与 `SHA256SUMS` 逐字节一致。命令日志保留在 `evidence/build/`。
