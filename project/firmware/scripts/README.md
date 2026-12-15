# route_car 构建脚本

本目录提供独立隔离树准备、交叉编译打包、产物版本化与静态检查脚本。全部脚本仅依赖 Python 标准库、bash、rsync、GNU patch 和 WSL 中的 ARM GCC 10.3-2021.10 工具链。

## 1. 来源与产品布局

- 产品定义：`firmware/product/route_car/`，从 `exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104/` 复制必要适配。
- `product_name`：`route_car`；board `slhsp104`；SoC `artery/at32f4xx`；kernel `liteos_m`。
- `config.json` 保留课程子系统清单，`product_adapter_dir=//vendor/hihope/route_car/hals`，`ohos.build` 指向 `//vendor/hihope/route_car:route_car`。
- `kernel_configs/debug.config` 与 `hals/utils/{sys_param,token}` 为课程附件逐字节副本；`provenance.json` 记录各副本 SHA-256、来源路径与真实版本：上游 `config.json` 声明 `OpenHarmony 3.2`，`vendor.para` 声明 `OpenHarmony 4.1 Release`，实际构建树 `build/version.gni` 为 sdk `4.1.7.5` / API `11` / `OpenHarmony-v4.1.3-Release`。
- 产品 `BUILD.gn` 的 `explicit_libs` 保留 `bootstrap`、`broadcast`，并以 whole-archive 链接 `route_car_app`；`deps` 直接指向 `//vendor/hihope/route_car/demo/route_car:route_car_app`，不引用 `demo_group`、`led_demo` 或 `task8_*`。
- 来源产品目录 `vendor/hihope/HIHOPE-HH-SLHSP104/` 在隔离树中保持原样。

## 2. 补丁与 src 接口

补丁按 `firmware/patches/NNNN-*.patch` 数字顺序应用，仅允许修改 `device/` 与 `vendor/`：

| 顺序 | 文件 | 内容 |
| --- | --- | --- |
| 0001 | `0001-heap-from-linker.patch` | `target_config.h` 的 `LOSCFG_SYS_HEAP_SIZE` 改为 `__heap_end - __heap_start` |
| 0002 | `0002-usart1-bidirectional.patch` | BSP `board.h`/`board.c` 移除 USART2/PD5/PD6/DMA/ISR 控制台并委托独立接口；BSP `main.c` 在 `LOS_KernelInit()`/`OHOS_SystemInit()` 前初始化串口并输出启动标识 |

BSP 与另一侧 `firmware/src/serial/uart1_port.{h,c}` 的统一接口：

```c
void route_uart_board_init(uint32_t baudrate);
void route_uart_putchar(int ch);
```

- BSP `uart_print_init(baudrate)` 只调用 `route_uart_board_init(baudrate)`；`fputc(ch)` 只调用 `route_uart_putchar(ch)`。
- `route_uart_board_init` 负责 USART1 PA9/PA10、115200 8N1、无流控、开启 RX 与 1024 B 环形缓冲（由 `src` 实现）。
- `route_uart_putchar` 在调度器启动前（`main.c` 启动日志阶段）做限时轮询；调度器启动后走非阻塞有界发送。该行为由 `uart1_port.c` 实现，BSP 不再阻塞轮询或启用 USART2/DMA。
- 启动顺序：`system_clock_config()` → `at32_board_init()` → `nvic_priority_group_config()` → `uart_print_init(115200)` → 启动日志 → `LOS_KernelInit()` → `DeviceManagerStart()` → `OHOS_SystemInit()` → `LOS_Start()`。

## 3. prepare_workspace.sh

```bash
# 默认 ROOT=~/ohos-route-car，SRC=~/ohos
bash firmware/scripts/prepare_workspace.sh

# 自定义路径
ROOT=~/ohos-route-car-test OHOS_SRC=~/ohos bash firmware/scripts/prepare_workspace.sh
```

可覆盖环境变量：`ROOT`、`OHOS_SRC`/`SRC`、`PKG`（默认 `exp_2/task2/附件`）、`PRODUCT_DIR`、`SRC_OVERLAY`（默认 `firmware/src`）、`PATCH_DIR`、`REPORT`、`LOG`、`PYTHON`。

行为：

1. 双向检查路径相交：`ROOT` 与 `SRC` 互为祖先/后代均拒绝；`ROOT` 不得等于、位于或包含仓库、`project/`、课程附件目录。
2. 拒绝未标记的非空 root（缺少 `.route_car_workspace.json`）；空目录或已标记 root 可继续。
3. 首次从 `SRC` 执行 `rsync -a --exclude=/out --exclude=/.repo --exclude=/.git --exclude=/vendor --exclude=/device`，不写 `SRC`；重跑只刷新课程包、产品、src 与补丁，**不使用 `--delete`**，不会删除用户文件。
4. 每次重跑都从课程附件重新安装 `vendor/` 与 `device/`（恢复被补丁修改的课程文件），再安装产品与叠加 `firmware/src/` 到 `vendor/hihope/route_car/demo/route_car/`。
5. 每个补丁先 `patch --dry-run --fuzz=0` 校验再应用，记录补丁文件 SHA-256、目标文件 before/after SHA-256；补丁不匹配返回非零并保留标记 root 供修复后重跑。旧补丁移除、新补丁追加均可通过重新刷新证明。
6. 记录工具版本、课程包/产品/src 内容树 hash、基础树元数据 hash 及综合 `input_tree_sha256`；检查 `SRC` 前后未变、课程原产品哈希未变。
7. 在 root 写入 `.route_car_prepare.json`（完整报告）、`.route_car_workspace.json`（标记）与 `.route_car_prepare.log`。

注意：`firmware/src/BUILD.gn` 需由 src 侧创建，缺失时准备脚本返回非零。

## 4. 资源表导出接口（src 侧约定）

`verify_foundation.py` 与 `route_car_build.py` 从安装后的 src（`vendor/hihope/route_car/demo/route_car/`）读取资源表：

1. 首选：`platform/route_car_resources.json`（或 `route_car_resources.json`），结构：

```json
{
  "schema_version": 1,
  "product": "route_car",
  "threads": [{"name": "motion", "owner": "02/04", "stack_bytes": 2048,
               "priority": "above_normal", "period_ms": 10,
               "static_storage": true, "create_order": 1}],
  "queues": [{"name": "tx_control_q", "owner": "03", "count": 8,
              "msg_size": 256, "static_storage": true, "create_order": 5}],
  "mutexes": [{"name": "state_mutex", "owner": "02/04",
               "static_storage": true, "create_order": 10}],
  "buffers": [{"name": "rx_ring", "owner": "01/03", "bytes": 1024,
               "kind": "static byte ring", "create_order": 14}],
  "peripherals": [{"resource": "USART1", "pins": ["PA9", "PA10"],
                   "owner": "01/03", "purpose": "...", "irq": "USART1",
                   "vector": "USART1_IRQHandler", "init_owner": "uart1_port",
                   "status": "implemented_01"}],
  "reserved_unused": ["TMR1", "DMA", "USART2"]
}
```

必需名称：线程 `motion`、`serial_rx_cmd`、`serial_tx`、`sampling`；队列 `tx_control_q`、`tx_telemetry_slot`、`serial_cmd_q`、`sample_job_q`、`sample_result_q`；互斥锁名称含 `state`/`result`/`calibration`/`adc`；缓冲 `rx_ring`；外设覆盖 TMR2 CH1/CH2、TMR2 CH3/CH4、TMR4 CH3/CH4、TMR9 CH1/CH2、四路 EXINT、USART1、ADC2_IN4/IN6、PC8、PC1、TMR3、SysTick 的唯一引脚/IRQ/向量。所有创建顺序号唯一。

2. 回退：若只有 `platform/route_car_resources.h`（或 `route_car_resources.h`），脚本解析 `#define ROUTE_CAR_*` 数值宏并合并到 01 设计基线，报告中 `source_export.format=header_macros`、`export_complete=false`。支持的宏名模式：`ROUTE_CAR_THREAD_<NAME>_STACK[_BYTES]`、`ROUTE_CAR_QUEUE_<NAME>_COUNT|DEPTH|CAPACITY|LEN`、`ROUTE_CAR_QUEUE_<NAME>_MSG_SIZE`、`ROUTE_CAR_RX_RING_BYTES|SIZE`。
3. 两者都不存在时准备仍可完成，但构建失败并提示补齐导出接口。

资源表校验失败（缺项或引脚/IRQ/向量重复）会阻断构建。

## 5. build_route_car.sh

```bash
bash firmware/scripts/build_route_car.sh
# 回滚到 dist/firmware/versions/ 中保留的版本
bash firmware/scripts/build_route_car.sh --rollback <version>
```

默认环境与课程 task8 一致：

- `ROOT=~/ohos-route-car`
- `PYTHON_DIR=~/miniconda3/envs/jetson/bin`，`PYTHON=$PYTHON_DIR/python`
- `HC_GEN=~/ohos-tools/hc-gen`
- `COMPILER=~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin`
- `PATH` 前置 python/hc-gen/compiler；`PYTHONPATH=$ROOT/build:$ROOT/build/hb`；`CCACHE_DISABLE=1`；`LC_ALL=C.UTF-8`；`TERM=dumb`
- 实际命令：`python build.py --python-dir <PYTHON_DIR> --product-name route_car --ccache --no-prebuilt-sdk`

流程：

1. 检查隔离树标记与 `.route_car_prepare.json`，读取 src 资源表并校验。
2. 执行 `build.py`，日志写到 `evidence/build/build_route_car.log`，退出码写入日志与 manifest。失败时不修改 `dist/firmware/` 当前产物。
3. 从 `out/slhsp104/route_car/` 收集 `route_car.bin`、`route_car.hex`、`unstripped/bin/route_car`（ELF）与 MAP（`bin/route_car.map` 或设备配置的 `bin/HIHOPE-HH-SLHSP104.map`）。
4. 生成 `resource_table.json`，调用 `verify_foundation.py` 解析真实 ELF/MAP，生成 `foundation_check.json`；不通过则不打包。
5. 在临时 staging 目录生成 `manifest.json`、`SHA256SUMS` 并完整校验 SHA-256 与字段；校验通过后才提交。
6. 提交前把当前 `dist/firmware/` 的既有产物（`route_car.*`、`manifest.json`、`SHA256SUMS`、`resource_table.json` 及匹配的 `foundation_check.json`）归档到 `dist/firmware/versions/<build_id>/`，再原子替换当前文件（`manifest.json` 最后写入）。
7. 产物：
   - `dist/firmware/route_car.{bin,elf,hex,map}`
   - `dist/firmware/manifest.json`、`SHA256SUMS`、`resource_table.json`
   - `evidence/build/foundation_check.json`、`resource_table.json`、`manifest.json`、`build_route_car.log`
   - `dist/firmware/versions/<previous-build-id>/`（回滚保留）

`manifest.json` 包含产品名、来源/实际版本、输入树 hash、补丁顺序与 before/after hash、工具版本、构建命令与退出码、产物大小/SHA-256、RAM/Flash/堆边界、线程/队列/互斥锁/缓冲/外设资源表、`foundation_check` 引用、`test_hooks: []`、测试/实板记录索引与 `previous_version`/回滚信息。`SHA256SUMS` 覆盖 6 个交付文件（4 个产物 + `manifest.json` + `resource_table.json`）。

## 6. verify_foundation.py

```bash
python3 firmware/scripts/verify_foundation.py \
  --root ~/ohos-route-car \
  --elf dist/firmware/route_car.elf --bin dist/firmware/route_car.bin \
  --hex dist/firmware/route_car.hex --map dist/firmware/route_car.map \
  --resource-table dist/firmware/resource_table.json \
  --out evidence/build/foundation_check.json
```

检查项（均基于真实 ELF/MAP 与元数据，不是仅源码 grep）：

- ELF 头入口点、`.isr_vector` 转储首字 `_estack`、复位向量与 `Reset_Handler` 一致。
- `USART1_IRQHandler` 强符号唯一且向量指向该强符号；`OsTickHandler` 强符号唯一且 SysTick 向量匹配；`USART2_IRQHandler` 无强定义。
- 四个 EXINT 强处理函数归属 02：01 阶段 ELF 仅弱默认处理时报告 `reserved_for_02`（不伪造已实现）；若未来存在强定义则验证唯一性与向量匹配并如实报告 `implemented`。
- `.zinitcall_array` 中 `__zinitcall_app_feature_*` 唯一为 `RouteCarEntry`，且指针值等于函数地址（Thumb 位归一化）；`RouteCarEntry` 强定义唯一。
- ELF 符号/字符串无课程 demo（`MainEntry`、`LED_Task`、`bsp_led_*`、`rtosv2_*`、`task8_*`、`led_demo` 等）；发布构建无测试钩子符号/字符串。
- BSP `uart_print_init` 反汇编调用 `route_uart_board_init`；`fputc` 调用 `route_uart_putchar`；`main` 中 `uart_print_init` 调用顺序早于 `LOS_KernelInit`/`OHOS_SystemInit`；`route_uart_board_init`/`route_uart_putchar` 符号存在；无 USART2/DMA 控制台强处理。
- 堆/栈：从 ELF 符号与 MAP 提取 `__heap_start/__heap_end/__heap_lenth/__stack_limit/__stack_end/_estack`，校验 `__heap_start < __heap_end <= __stack_limit < __stack_end = _estack <= 0x20018000`、96 KiB 预算分项核算、`OsMemSystemInit` 反汇编使用链接边界并相减且无 `0x32000`/`204800` 固定堆常量、MAP 与 ELF 符号一致。
- 产品布局与源码配置检查（config/ohos.build/BUILD.gn/课程产品目录保留、heap 宏、BSP 委托、串口源 PA9/PA10/USART1_IRQHandler）；资源表覆盖与引脚/IRQ/向量唯一性；创建顺序唯一。

输出 JSON 报告（`evidence/build/foundation_check.json`），字段包括 artifacts/tools/elf vectors/initcall/exint/heap/map/resources/checks/failed_checks/pass。任一项失败返回退出码 1。

## 7. 已知边界

- 01 不定义 EXINT 强中断处理；向量表四路 EXINT 当前为弱默认处理，报告中明确 `reserved_for_02`。
- 01 资源表初始值线程栈/队列容量来自设计基线；src JSON 导出可覆盖，最终实板余量与连续运行数据由后续阶段记录。
- 隔离树准备与完整编译耗时较长，`tests/build/` 使用最小临时 fixture 验证路径拒绝、补丁 before/after、幂等、补丁不匹配、新/旧补丁、资源表、内存边界与 manifest/回滚逻辑；真实全树 build 与 ELF 实检由父代理执行。
