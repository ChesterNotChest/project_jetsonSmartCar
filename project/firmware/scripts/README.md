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
| 0002 | `0002-usart1-bidirectional.patch` | BSP `board.h`/`board.c` 移除 USART2/PD5/PD6/DMA/ISR 控制台并委托独立接口；BSP `main.c` 在 `LOS_KernelInit()`/`OHOS_SystemInit()` 前调用 `board_early_park()` 并初始化串口/输出启动标识；`dprintf.c` 的 `dputs` 不再在整串输出期间关中断 |
| 0003 | `0003-calibration-flash-reservation.patch` | 链接脚本将 `FLASH` 收紧为 252 KiB（`0x08000000..0x0803F000`），新增 `CALIBRATION` 4 KiB 保留区（`0x0803F000..0x08040000`，两页 2 KiB 槽），导出 `__calibration_start/__calibration_end` 并 ASSERT 应用区与保留区不重叠；修正 `dprintf.c` 空格式化返回判断 |

应用 `-Os` 的 27 个 `firmware/src` 源文件全部位于 `route_car_app` 静态库，由产品 `BUILD.gn` whole-archive 链接；程序镜像、所有装载段 LMA 与 MAP load address 必须保持在 252 KiB 应用区内，`__calibration_start=0x0803F000`、`__calibration_end=0x08040000`，保留页禁止任何 LOAD 段/独立段落入或重叠。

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
  "reserved_unused": ["TMR5", "DMA", "USART2"]
}
```

必需名称：线程 `motion`、`serial_rx_cmd`、`serial_tx`、`sampling`；队列 `tx_control_q`、`tx_telemetry_slot`、`serial_cmd_q`、`sample_job_q`、`sample_result_q`；互斥锁名称含 `state`/`result`/`calibration`/`adc`；缓冲 `rx_ring`；外设覆盖 TMR4 CH3/CH4（PD14/PD15，M1）、TMR9 CH1/CH2（PE5/PE6，M2）、TMR2 CH1/CH2（PA0/PA1，M3，默认映射且无 `TMR2_MUX_10`）、TMR1 CH1/CH2C（PE9/PE10，M4，`TMR1_MUX_11` 与 OEN）、四路 EXINT、USART1、ADC2_IN4/IN6、PC8、PC1、TMR3、SysTick 的唯一引脚/IRQ/向量；PB10/PB11 不再占用。所有创建顺序号唯一。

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

`manifest.json` 包含产品名、来源/实际版本、输入树 hash、补丁顺序与 before/after hash、工具版本、构建命令与退出码、产物大小/SHA-256、RAM/Flash/堆边界、线程/队列/互斥锁/缓冲/外设资源表、`foundation_check` 引用、`test_hooks: []`、测试/实板记录索引与 `previous_version`/回滚信息；并显式记录 `flash_limit_bytes=258048`、`calibration_region={start:"0x0803f000",end:"0x08040000",start_address,end_address,page_bytes:2048,slots:2,page_starts:["0x0803f000","0x0803f800"]}`、`build_variant="release"`、`diagnostic=false`、`memory.resource_table_map_size`/`resource_table.map_size`（资源表静态预算与 MAP flash/RAM 段大小）。`SHA256SUMS` 覆盖 6 个交付文件（4 个产物 + `manifest.json` + `resource_table.json`）。发布验证严格拒绝任何测试钩子符号/字符串，且 `validate_dist` 对所有非 diagnostic manifest 强制 `test_hooks == []`、`diagnostic == false`。

## 5.1 build_diagnostic.sh / build_diagnostic.py

用于 05/07 的真 `ROUTE_CAR_TEST_HOOKS` 诊断镜像，输出与发布树完全隔离：

```bash
bash firmware/scripts/build_diagnostic.sh
```

- 产物目录：`project/dist/diagnostic/route_car.{bin,elf,hex,map}`、`manifest.json`、`SHA256SUMS`、`resource_table.json`（不触碰 `dist/firmware/`）。
- 证据目录：`project/evidence/build/diagnostic/{foundation_check.json,resource_table.json,manifest.json,build_diagnostic.log}`。
- 构建开始先打印并写入日志 `BUILD_START ... dist=... evidence=... log=...` 及预期产物路径；编译串行执行，避免与最终发布构建同时调用同一隔离树 `build.py`。
- 诊断脚本只临时修改隔离树已安装目标 `~/ohos-route-car/vendor/hihope/route_car/demo/route_car/BUILD.gn`：在 `cflags` 列表加入 `"-DROUTE_CAR_TEST_HOOKS"`，并在 `cflags_c` 加入 `"-Os", "-fno-function-sections"`（OpenHarmony 工具链在目标 cflags 之后追加全局 `-O0`，覆盖目标里较早的 `-Os`；`cflags_c` 位于命令末尾使 `-Os` 真正生效，同时避免 `-ffunction-sections`/`--gc-sections` 把未被运行代码引用的诊断注入符号丢弃）；无论编译成功或失败都在 `finally` 中逐字节恢复原文件并校验 SHA-256，恢复后才进行 ELF 校验、打包和发布。不改仓库 `firmware/src/BUILD.gn` 或课程附件。恢复后的 `BUILD.gn` 保留当前 mtime，父代理后续发布构建会触发 GN 重新生成并重新编译，不会复用诊断对象。最终发布构建同样需要让 `-Os` 实际生效（否则当前 27 源在全局 `-O0` 下超过 252 KiB 约 3 KiB）；建议父在工具链/全局配置移除覆盖顺序或让目标改用 `cflags_c` 的 `-Os`。
- 诊断 manifest 标记 `build_variant: "diagnostic"`、`diagnostic: true`、`test_hooks` 为 ELF 中实际找到的注入符号（至少包含 `route_car_test_sampling_set_adc_timeout`、`route_car_test_sampling_set_adc_raw`），`build.diagnostic_macro="ROUTE_CAR_TEST_HOOKS"`、`build.diagnostic_gn_restore` 记录注入前后/恢复 hash。
- `verify_foundation.py --variant diagnostic` 显式允许测试钩子并强制要求上述注入符号存在；缺少任一注入符号即失败。发布构建仍使用 `--variant release`（默认）严格阻断任何 `ROUTE_CAR_TEST_HOOKS`/`route_car_test_*` 符号或字符串，不降低发布验证。
- 诊断镜像只用于软件/主机侧构建证据与后续实板注入测试，不能冒充发布镜像；实板测试记录仍与软件构建证据分目录保存。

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
- 编码器四路 EXINT 门禁：`EXINT0/2/9_5/15_10_IRQHandler` 必须全部存在唯一强定义、地址互不相同且向量表项指向对应强符号并置 Thumb 位；弱默认/缺省不再视为通过（报告保留历史 `reserved_for_02` 标签仅作兼容说明，不是通过状态）。
- `.zinitcall_array` 中 `__zinitcall_app_feature_*` 唯一为 `RouteCarEntry`，且指针值等于函数地址（Thumb 位归一化）；`RouteCarEntry` 定义唯一。
- 集成模块运行符号：app/platform/motion/mission/serial/sampling 各模块关键运行符号在 ELF 中实际定义（包含 `RouteCarEntry`、`board_*`、`route_car_resources_*`、`flash_store*`、`calibration_*`、`motor_driver_*`、`encoder_*`、`motion_*`、`mission_*`/`route_store_*`/`result_store_*`、`protocol_*`/`route_service_*`/`uart1_*`、`sampling_*`/`sensor_*` 等）。
- ELF 符号/字符串无课程 demo（`MainEntry`、`LED_Task`、`bsp_led_*`、`rtosv2_*`、`task8_*`、`led_demo` 等）；发布构建 `--variant release`（默认）严格无测试钩子符号/字符串；诊断构建 `--variant diagnostic` 允许并强制要求注入符号（至少 `route_car_test_sampling_set_adc_timeout` 与 `route_car_test_sampling_set_adc_raw` 均定义）。
- BSP `uart_print_init` 反汇编调用 `route_uart_board_init`；`fputc` 调用 `route_uart_putchar`；`main` 中 `uart_print_init` 早于 `LOS_KernelInit`/`OHOS_SystemInit`，且 `board_early_park()` 早于 `at32_board_init`/串口/内核/OHOS；`board_early_park`/`board_park_motors` 确实执行电机引脚复位/初始化，`route_car_fail_safe` 路径调用 `board_park_motors`；`route_uart_board_init`/`route_uart_putchar` 符号存在；无 USART2/DMA 控制台强处理。
- 长打印/串口复位：`device/.../system/dprintf.c` 的 `dputs` 及其 ELF 反汇编不得包含 `LOS_IntLock/LOS_IntRestore`，运行模块源码不得在控制路径调用 `printf`/`dputs`/控制台长打印；`route_uart_board_init` 反汇编必须在 `usart_init`/`usart_enable` 前调用 `usart_reset`（源码含 `usart_reset(USART1)`）。
- 电机 OEN/CCTRL：`motor_driver.{c,h}` 只对高级定时器 TMR1 调用 `tmr_output_enable(TMR1, TRUE)` 并校验 `BRK.OEN`，不对 TMR2/4/9 使用 OEN；`board_init.c` 与电机驱动不含 PB10/PB11 和 `TMR2_MUX_10`；电机函数反汇编实际出现 CCTRL 掩码 `0x00C3`（TMR1 CH1+CH2C）、`0x0033`（TMR2/9）、`0x3300`（TMR4）。
- Flash 252 KiB/LMA 边界：解析 `readelf -lW` 的所有 `LOAD` 段（含 RAM `.data` 的 flash LMA）、`readelf -SW` 的 ALLOC 段与 MAP 段的 load address；`bin` 文件大小 <= 258048、`_flash_end <= 0x0803F000`、所有文件装载段/LMA 不越过 252 KiB 上限；`__calibration_start=0x0803F000` 且 `__calibration_end=0x08040000` 必须存在，任何 LOAD 段或独立段不得进入/重叠 `0x0803F000..0x08040000`。
- 堆/栈：从 ELF 符号与 MAP 提取 `__heap_start/__heap_end/__heap_lenth/__stack_limit/__stack_end/_estack`，校验 `__heap_start < __heap_end <= __stack_limit < __stack_end = _estack <= 0x20018000`、96 KiB 预算分项核算、`OsMemSystemInit` 反汇编使用链接边界并相减且无 `0x32000`/`204800` 固定堆常量、MAP 与 ELF 符号一致。
- 资源表与 MAP 大小记录：资源表导出/校验、USART1 引脚与向量、EXINT 向量/状态与强处理一致、创建顺序唯一；报告与 manifest 记录资源表声明静态预算（线程栈/队列/缓冲/总静态）及 MAP flash/RAM 段大小（`resource_table_map_size` / `memory.resource_table_map_size` / `resource_table.map_size`）。
- 静态缓冲符号预算 vs 真实 ELF/MAP：从真实 ELF 的 `STT_FILE` 局部符号作用域提取 `source.c:symbol -> size`（同名的 `s_stats`/`s_initialized`/`s_state` 等按 FILE 隔离，不跨 TU 混淆），ELF 局部符号不可用时回退实际 `out/.../demo/route_car/**/*.o` 或 `libroute_car_app.a`；同时解析每个缓冲的 `symbols`（required）和 `optional_symbols`（如 `-Os`/测试钩子下可能被消除的符号）并调用 `route_car_resources.verify_buffer_symbol_budgets(table, symbol_sizes)`：optional 存在时计入实际字节预算、缺失时只记录在 `missing_optional_symbols` 而不算 required 缺失/不单独失败；required 缺失仍阻断，optional 存在导致超预算同样阻断，重复声明/同符号双计数/重复 ELF 定义/不同 token 解析到同一符号均覆盖 required+optional；同时校验符号不在 RAM、有效缓冲字节与 MAP `.data+.bss` 静态 RAM 是否一致。任一问题阻断。检查结果写入 `foundation_check.json` 的 `resource_table_buffer_symbol_budgets_match_elf` 及 `resource_table.buffer_symbol_budgets`，manifest 同步摘要。
- 产品布局与源码配置检查（config/ohos.build/BUILD.gn/课程产品目录保留、heap 宏、BSP 委托、串口源 PA9/PA10/USART1_IRQHandler）。

输出 JSON 报告（`evidence/build/foundation_check.json` 或诊断目录同名文件），字段包括 `build_variant`/`diagnostic`/`test_hooks`/artifacts/tools/elf vectors/initcall/exint/module_symbols/heap/flash_layout/resource_table_map_size/map/resources/checks/failed_checks/pass。任一项失败返回退出码 1。

## 7. 测试与边界

- `tests/build/run_tests.sh` 回归覆盖 product sources、verify/manifest 与 prepare workspace；新增 `test_diagnostic_build.py` 验证诊断 cflags 注入/失败和成功均逐字节恢复、诊断/发布 manifest 字段、release 钩子阻断、诊断缺失注入符号阻断、故意越界 LOAD 段/保留区段、缺参数区符号与真实解析器输出；`test_verify_and_manifest.py` 新增缓冲符号预算负向测试（跨 TU 同名符号解析、缺失声明符号、超预算、MAP RAM 不一致、重复计数/重复 ELF 定义阻断）。运行：
  ```bash
  python3 tests/build/test_diagnostic_build.py -v
  ```
- 四路 EXINT 强处理现在是综合交付硬门禁，不再接受 01 阶段弱默认 `reserved_for_02` 作为通过状态。
- 资源表静态预算来自 `firmware/src/platform/route_car_resources.json` 导出并与 MAP 段大小并列记录；最终实板余量与连续运行数据由实板测试另行记录。
- `tests/build/` 使用最小临时 fixture 验证脚本逻辑，不在单测内执行真实全树 build；真实诊断镜像构建由 `build_diagnostic.sh` 串行执行（WSL `~/ohos-route-car`），最终发布镜像由父代理在其它模块完成后重建。软件构建证据在 `evidence/build/`（诊断在 `evidence/build/diagnostic/`），实板证据在 `evidence/hardware/`，两者分开。
