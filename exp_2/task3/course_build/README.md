# 任务三课程 LED 构建目录

本目录是 `course_led.bin` 的隔离构建、检查和交付脚本。

## 快速流程

```bash
bash scripts/01_prepare_isolated.sh   # 创建 /home/chest/ohos-task3-course
bash scripts/02_build_course.sh       # 编译并写日志
bash scripts/03_inspect.sh            # 可选：人工反汇编检查
/home/chest/miniconda3/envs/jetson/bin/python scripts/08_finalize.py
```

完整结果、符号核验和边界说明见上级目录的 `COURSE_LED_REBUILD.md`。

## 脚本

| 脚本 | 作用 |
| --- | --- |
| `01_prepare_isolated.sh` | 从 `~/ohos` 复制源码（排除 `out/.repo/vendor/device`），安装课程附件 |
| `02_build_course.sh` | 使用 `build.py --product-name HIHOPE-HH-SLHSP104` 编译，写完整日志 |
| `03_inspect.sh` | 对未剥离 ELF 做符号、反汇编和镜像头检查 |
| `04_symbols.sh` | 调查内核镜像 map 与应用 ELF 符号差异 |
| `05_led_artifacts.sh` | 检查 `libled_demo.a`、对象文件和链接依赖 |
| `06_disasm.sh` | 输出 LED 相关函数反汇编 |
| `07_log_summary.sh` | 去除 ANSI 颜色并汇总构建日志 |
| `08_finalize.py` | 生成固件、日志、源码快照、SHA256SUMS 和机器可读检查报告 |

`source/` 保存产品源码快照。完整课程 `vendor/device` 源码包留在本地，复现时将课程附件放到 `exp_2/task2/附件/`，并按实际位置调整脚本中的路径。

公开分发产物的校验清单见 `../firmware/SHA256SUMS`。本机构建产生的日志、反汇编和完整工作区清单属于本地诊断材料。
