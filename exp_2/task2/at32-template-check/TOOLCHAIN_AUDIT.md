# 工具链核对与独立故障记录

核验日期：2026-11-24 至 2026-11-25。先核对实验要求和真实编译命令，再排查工具链；不通过修改课程逻辑或手工定义 `PRId64` 掩盖问题。

## 文档要求与当前差异

| 项目 | 依据 | 当前情况 / 结论 |
| --- | --- | --- |
| 主机系统 | task2 推荐 Ubuntu 20.04 / 22.04 | 当前 WSL 为 Ubuntu 24.04.3，与推荐环境不同，必须记录，不能声称严格复现相同环境 |
| OpenHarmony | task2 指定 `OpenHarmony-v4.1-Release`、`hispark_pegasus.xml`、`ohos:mini` | 继续使用该源码，不为通过编译擅自升级内核或系统 |
| RISC-V 编译器 | task2 第 6 步明确 `gcc_riscv32` 7.3.0 | 已准备，但它不生成 AT32 Cortex-M4 指令；不能替代 ARM 编译器 |
| ARM 编译器 | 课程正文未锁定 ARM GCC 版本；官方板配置 `board_toolchain=arm-none-eabi-gcc` | 目标是无 Linux 的 ARM EABI，不是 `arm-linux-gnueabi-gcc`；必须核对实际执行路径 |
| GCC / 标准库配套 | 雅特力 AN0289 提供环境及支持包说明，但不构成课程原附件版本锁 | 初次使用 Ubuntu 的 GCC 13.2.1 + Newlib 4.4.0，发现独立头文件故障 |
| Python / 构建工具 | 课程要求 Python 包、构建脚本；源码预编译配置固定 GN 20240115 / Ninja 1.11.0 | Conda `jetson` Python 3.10；GN 下载包 20240115（程序报告 `2021 (1cdd270b)`）；最初用了系统 Ninja 1.11.1，现已在预编译工具目录补齐指定 Ninja 1.11.0 |

课程正文对 hi3861 / RISC-V 的步骤与 AT32 输出混用，缺失附件也可能包含额外构建配置。因此不能从正文推断老师实际使用的 ARM GCC 精确版本。当前选择 ARM 官方完整 GCC 10.3 包做兼容性对照，不把这个选择描述成“报告明确指定”。

依据：[雅特力 AN0289](https://www.arterytek.com/file/download/3214)、本仓库 task2 文档及 `device/board/arterytek/at_start_f403a/liteos_m/config.gni`。

## 问题 ENV-001：ARM C++ 标准头文件未安装

- 现象：OpenHarmony `hilog.cpp` 编译提示 `<cstdarg>` 不存在。
- 原因范围：WSL 交叉编译器安装不完整，不是小车板级代码错误。
- 处理：安装与 Ubuntu GCC 包匹配的 `libstdc++-arm-none-eabi-dev`，版本 `15:13.2.rel1-2+26`。
- 验证：独立 `probes/cpp_headers.cpp` 在 Ubuntu GCC 13 下编译通过；后续 OpenHarmony 构建已越过该错误。

## 问题 ENV-002：GCC / Newlib 的 64 位打印宏缺失

### 环境与现象

- `/usr/bin/arm-none-eabi-gcc`：`15:13.2.rel1-2`，GCC 13.2.1 20231009。
- `libnewlib-dev` / `libnewlib-arm-none-eabi`：`4.4.0.20231231-2`。
- 实际被包含的头文件为 `/usr/include/newlib/inttypes.h` 和 `/usr/lib/gcc/arm-none-eabi/13.2.1/include/stdint.h`。
- `base/security/device_auth/.../json_utils.c:497` 使用 `PRId64` 时失败；源文件实际已包含 `<inttypes.h>`，该 Git 工作树检查为干净。不能按编译器建议再次加 include 就当作根因修复。
- 不依赖 OpenHarmony 的 `probes/prid64.c` 同样编译失败，且预处理后 `PRId64` 保持原字样。已经将故障缩小到当前交叉工具链 / 头文件组合。

### 原因证据

Newlib `inttypes.h` 以 `__int64_t_defined` 决定是否定义 64 位格式宏，当前编译器优先包含 GCC 自带 `stdint.h` 后没有设置 Newlib 所需的标记。独立宏检查和 include 跟踪与 [Debian #1067692](https://bugs.debian.org/cgi-bin/bugreport.cgi?bug=1067692) 描述一致，该记录的受影响版本正是 `15:13.2.rel1-2`。[Newlib 邮件讨论](https://sourceware.org/pipermail/newlib/2024/021092.html)也引用这一问题。

因此，**目前这一个 `PRId64` 失败可以归到工具链 / C 库集成问题**，不能据此声称所有后续错误都与 vendor、device 或系统源码无关。

### 独立复现

```bash
~/miniconda3/envs/jetson/bin/python \
  /mnt/e/project_jetsonSmartCar/exp_2/task2/at32-template-check/probe_toolchain.py \
  --compiler-dir /usr/bin \
  --output /mnt/e/project_jetsonSmartCar/exp_2/task2/at32-template-check/artifacts/toolchain-probes/ubuntu-gcc13
```

实测：`c_int64_format` 退出 1；`cxx_headers` 退出 0。完整版本、命令、头文件跟踪和结果写入 `artifacts/toolchain-probes/ubuntu-gcc13/result.json`，主机和源码版本另存 `environment-before-gcc10.json`。

## 完整 ARM 工具链对照方案

优先用完整的 GCC、头文件、Newlib、C++ 库配套包隔离验证，不改系统 `/usr/include`，不改 OpenHarmony 核心文件，也不删除现有工具链。

- 包：`gcc-arm-none-eabi-10.3-2021.10-x86_64-linux.tar.bz2`，ARM 官方 GNU-RM 发行包。
- [ARM 历史版本说明](https://support.arm.com/documentation/ka005611/1-0)确认该发行版本。
- 下载：[华为 OpenHarmony 工具镜像目录](https://repo.huaweicloud.com/harmonyos/compiler/gcc-arm-none-eabi/10.3/linux/)。ARM 官网直连也尝试过，但速度过慢并超时，改用镜像完整下载。
- SHA-256：`97dbb4f019ad1650b732faffcc881689cedc14e2b7ee863d390e0a41ef16c9a3`，与同目录 `.sha256` 一致。
- 安装目录：`~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10`。只在实验构建进程的 PATH 前置其 `bin`，保留系统 GCC 13，便于 A/B 对照。
- 先执行相同独立探针，通过后再清理该产品的生成文件并完整重编，避免混用不同 GCC 的旧对象文件。

完整工具链是否解决系统构建及最终生成 BIN，须以新的探针和构建日志判定；不能因为下载或解压成功就宣称验证通过。

### 已执行对照结果

完整 ARM GCC 10.3 的 `c_int64_format` 与 `cxx_headers` 探针均退出 0，对照证据在 `artifacts/toolchain-probes/arm-gcc10/`。随后只清理 `out/at_start_f403a/at32f403a_demo` 中 Ninja 记录的生成文件，前置 GCC 10.3 的 PATH，全量重编。`PRId64` 故障已越过，LiteOS-M 的 `libkernel.a` 已生成；vendor / device 上游源文件逐项哈希仍一致。

## 问题 ENV-003：主机 Clang 预编译工具尚未按源码配置就位

ARM GCC 10.3 重编推进至主机工具编译时，`syscap_codec` 的 x86_64 依赖调用 `prebuilts/clang/ohos/linux-x86_64/llvm/bin/clang`，该路径不存在。

`build/prebuilts_download_config.json` 精确指定：`clang_linux-x86_64-81cdec-20240308.tar.gz`，版本系列 `15.0.4-81cdec`。此前下载的 `clang-530132` 为 Clang 12.0.1，不能为了省事把它链接到要求 Clang 15 的位置并称作同版本复现。

该错误也是环境准备问题。下一步补齐源码配置指定的主机 Clang，再继续构建；与 MCU 目标编译器是两个不同角色。

指定 Clang 包已从华为镜像下载，651,171,270 字节，SHA-256 `61b1b7f99584d6f550170731791d4a27a7b401fd06ac3316fba48e8227bed305`，与镜像同目录 `.sha256` 一致。解压目录和 `llvm` / `lib/clang/current` 链接按源码配置对应设置，不使用旧 Clang 冒充。

### 其他构建工具锁定

- GN 下载包：`gn-linux-x86-20240115.tar.gz`，SHA-256 `83813bb7b4a34b83180ae0004879949cdaf298a2474811cf91797df0d54123fd`。
- Ninja 下载包：`ninja-linux-x86-1.11.0.tar.gz`，SHA-256 `952b41ea57869b2fa5deee80ece9ed385c3919c1c3efa90800bbf9b5add70a92`；实际 `--version` 为 `1.11.0`。
- Python 包快照：`artifacts/toolchain-probes/python-packages.json`。这是一份本机版本快照，不声称课程提供了同样的依赖锁文件。

## 问题 ENV-004：旧版 pip hb 包遮蔽源码内构建模块

精确 Clang 补齐后，ARM 编译、链接及 BIN / HEX 生成均通过，但最后打包失败：`ModuleNotFoundError: No module named 'hb.resources'`。

实际导入路径指向 Conda 环境的 `site-packages/hb/__init__.py`，来自先前安装的 PyPI `ohos-build 0.4.6`，不是当前 OpenHarmony 4.1 源码的 `build/hb/resources`。该源码目录按命名空间模块使用，旧 pip 包的同名普通包会将其遮蔽。

处理范围仅为本实验 Conda 环境：卸载 `ohos-build 0.4.6`，继续直接执行源码 `build.py`，并设置 `PYTHONPATH` 为当前源码 `build` 和 `build/hb`。验证 `hb.resources.config.__file__` 指向 `/home/chest/ohos/build/hb/resources/config.py` 后再次构建，最终退出 0，日志包含 `at32f403a_demo build success`。

## 当前可复现的构建命令

前提：使用上述固定源码 / 支持包提交、已校验的 ARM GCC 10.3 完整包和源码配置指定的 Clang / GN / Ninja。Conda 环境中不能再有遮蔽源码模块的旧 pip hb 包。

```bash
cd ~/ohos
export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
arm-none-eabi-gcc --version
python -c 'import hb.resources.config; print(hb.resources.config.__file__)'
~/miniconda3/envs/jetson/bin/python build.py \
  --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name at32f403a_demo --ccache --no-prebuilt-sdk
```

需要验证干净重编时，在源码根目录先执行以下命令，再执行上述构建命令。只清理由 Ninja 登记的该产品生成文件，不清理或还原源代码。

```bash
prebuilts/build-tools/linux-x86/bin/ninja \
  -C out/at_start_f403a/at32f403a_demo -t clean
export CCACHE_DISABLE=1
```

以上证明官方 `at32f403a_demo` 可以在当前本机环境完成构建；不等于已恢复未知课程附件或完成小车实板验收。官方 LED 示例仍有小车电机引脚冲突，不可直接烧录。

## 干净构建与后续实验

2026-11-25，已执行上述 Ninja clean，并设置 `CCACHE_DISABLE=1`。官方产品完整 809 / 809 步通过，日志末尾 `at32f403a_demo build success`，退出码 0。BIN 为 135320 字节，SHA-256 `6cb31633705b63300e33875c19ace405fa6f28e092c39314ead8f5e103378cb2`。

完整成功日志、BIN / HEX / 未剥离 ELF / MAP、向量和内核符号检查已归档到 `artifacts/ohos-support/gcc10-clang15/`。不能用剥离后的 ELF 缺少符号来判断系统内核未链接。

后续四个独立课程适配产品的源码、编译脚本及验收边界见 `../../openharmony-car/README.md`。它们继续使用本记录的固定工具链与官方支持，不修改 Harmony 核心源码；电机 / 编码器的硬件映射问题单独记录，不再与已修复的环境问题混为一谈。
