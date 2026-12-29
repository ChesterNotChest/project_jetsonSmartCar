# tests/build

主机侧构建脚本与产品布局测试。测试本身只读 `firmware/`，临时 fixture、报告和日志都写入系统临时目录；不执行真实全树 prepare/build，不访问串口或硬件。

## 运行命令

在 WSL Ubuntu 的项目目录下执行：

```bash
cd /mnt/e/project_jetsonSmartCar/project
bash tests/build/run_tests.sh
```

或单独运行：

```bash
python3 tests/build/test_product_sources.py -v
python3 tests/build/test_verify_and_manifest.py -v
python3 tests/build/test_prepare_workspace.py -v
```

`test_prepare_workspace.py` 需要 `bash`、`rsync`、GNU `patch` 和课程附件 `exp_2/task2/附件`，在非 Linux/WSL 环境自动跳过；其余测试可用标准库 Python 3.10+ 运行（真实 ELF 解析用例在 ARM 工具链与 `exp_3/task8` ELF 存在时执行，否则跳过）。

## 覆盖内容

- `test_product_sources.py`：`firmware/product/route_car/` 布局、`config.json`/`ohos.build`/`BUILD.gn`、课程子系统与副本哈希、`provenance.json` 真实版本记录、补丁契约（heap/串口包装/main 顺序）、脚本存在性与构建参数。
- `test_verify_and_manifest.py`：资源表导出（JSON 优先、C 头文件宏回退、缺项/重复检测）、96 KiB 堆/栈/RAM 边界与 MAP 解析、ELF 符号强弱/向量/initcall 解析、manifest 字段与 SHA-256 校验、版本化提交/归档/回滚。
- `test_prepare_workspace.py`：路径双向相交与受保护目录拒绝、未标记非空 root 拒绝、fresh/reuse 幂等、用户文件保留、课程原产品与来源树不变、补丁不匹配失败与已标记 root 恢复、新/旧补丁集切换、**断链悬空符号链接摘要**与 **LF 补丁 + CRLF 目标归一化**回归。

## 最新实现的回归约束（已由测试锁定）

- `inputs.base_source_manifest` 是 prepare 报告中的基础树摘要字段名（不是 `inputs.base_source`）。
- 悬空符号链接摘要（`route_car_common.tree_digest`）：`os.walk` 中 symlink（含 dangling）按 `路径 + NUL + "L" + readlink 目标字符串 + NUL` 计入摘要，不跟随链接读取目标内容，不抛 `FileNotFoundError`；元数据模式与内容模式均如此。
- 补丁归一化（`route_car_prepare.apply_patches`）：补丁自身 CRLF→LF 后应用，目标文件在补丁前先 CRLF→LF；报告补丁记录包含 `sha256`（原始补丁）与 `applied_lf_sha256`（LF 归一化补丁），目标记录包含 `before_sha256`（原始目标）、`normalized_sha256`（LF 归一化后、补丁前）与 `after_sha256`（补丁后）；补丁后目标文件为 LF。

## 给父代理/源码侧的最终接口建议

1. **BSP 串口包装接口（0002 补丁与 `firmware/src/serial/uart1_port.{h,c}` 对齐）**
   - 保持 `void route_uart_board_init(uint32_t baudrate);` 与 `void route_uart_putchar(int ch);` 全局符号；`USART1_IRQHandler` 为唯一强符号并位于向量表 USART1 项。
   - `uart_print_init()`/`fputc()` 仅做转发；启动前（调度器未启动）`route_uart_putchar` 限时轮询，`LOS_Start()` 后非阻塞有界发送，BSP 不重新引入 USART2/DMA 控制台。
   - `RouteCarEntry` 可为 `static`（APP_FEATURE_INIT 常见写法），但 ELF `.zinitcall_array` 中必须唯一且指针指向该函数；`verify_foundation.py` 已接受 LOCAL 定义。
2. **资源表导出（构建与 `verify_foundation.py` 读取）**
   - 首选 `firmware/src/platform/route_car_resources.json`（安装后 `vendor/hihope/route_car/demo/route_car/platform/route_car_resources.json`），顶层字段：`threads[]`、`queues[]`、`mutexes[]`、`buffers[]`、`peripherals[]`、`reserved_unused[]`。
   - 必需线程名：`motion`、`serial_rx_cmd`、`serial_tx`、`sampling`；必需队列名：`tx_control_q`、`tx_telemetry_slot`、`serial_cmd_q`、`sample_job_q`、`sample_result_q`；互斥锁名需覆盖 `state`/`result`/`calibration`/`adc`；缓冲 `rx_ring`。
   - `peripherals[]` 每项建议字段：`resource`、`pins[]`、`owner`、`purpose`、`irq`、`vector`、`init_owner`、`status`；覆盖 TMR4 CH3/CH4（PD14/PD15）、TMR9 CH1/CH2（PE5/PE6）、TMR2 CH1/CH2（PA0/PA1，默认映射，无 `TMR2_MUX_10`）、TMR1 CH1/CH2C（PE9/PE10，`TMR1_MUX_11`，OEN）、四路 EXINT、USART1（PA9/PA10 + `USART1_IRQHandler`）、ADC2_IN4（PA4）、ADC2_IN6（PA6）、PC8、PC1、TMR3、SysTick/OsTickHandler；引脚、IRQ、向量不得重复。
   - 每个线程/队列/互斥锁/缓冲条目需有唯一的整数 `create_order`（verify 检查全局唯一）。
   - 01 阶段四路 EXINT 在资源表中保持 `reserved_for_02`（或等价非 implemented 状态），不要在 ELF 仅有弱默认处理时标记为已实现；02 实现强处理后再更新状态。
   - 若暂不提供 JSON，可提供 `platform/route_car_resources.h` 数值宏（`ROUTE_CAR_THREAD_<NAME>_STACK[_BYTES]`、`ROUTE_CAR_QUEUE_<NAME>_COUNT|DEPTH|CAPACITY|LEN`、`ROUTE_CAR_QUEUE_<NAME>_MSG_SIZE`、`ROUTE_CAR_RX_RING_BYTES|SIZE`），但会被标记 `export_complete=false`；建议最终提供完整 JSON。
3. **报告/清单衔接**
   - prepare 报告布局键为 `layout.{product_files,overlay_files,installed_files,patched_device_files,checks}`，输入键为 `inputs.base_source_manifest`、`inputs.course_package_tree_sha256`、`inputs.input_tree_sha256`，补丁明细为 `patches[].targets[].{before_sha256,normalized_sha256,after_sha256}`；manifest/README/证据引用时按这些字段名对齐。
   - `verify_foundation.py` 对 EXINT 输出 `elf.exint.phase_01_status="reserved_for_02"`（弱处理时）及逐项 `strong_count/weak_count/vector`，不会把弱默认处理器冒充为强向量。
   - 01 阶段未运行真实全树 prepare/build、未烧录/访问串口；真实构建产物、链接 ASSERT、MAP/RAM 实测与实板记录由父代理执行并归档。

## 当前未解决/边界

- 真实 `~/ohos-route-car` 的完整构建与 `verify_foundation.py` 对真实 `route_car.elf` 的通过性由父代理执行；本目录仅用最小 fixture、合成 MAP/符号与已有 task8 ELF 验证解析逻辑。
- 强 EXINT 处理函数属于 02，当前仅验证弱向量保留状态，不伪造实现。
- 链接脚本新增 ASSERT 属于父代理最新补丁内容，测试按报告 `after_sha256` 与实际文件一致性校验，不硬编码补丁文本。
