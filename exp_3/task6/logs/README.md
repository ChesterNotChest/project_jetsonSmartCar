# logs

| 文件 | 内容 |
| --- | --- |
| `00_reproduce.log` | 一次完整 `00_reproduce.sh` 的输出（准备、修复、清理、四产品构建、核验、环境） |
| `01_prepare_workspace.log` | 隔离工作树准备/刷新、课程包安装、源码覆盖、自动修复 |
| `02_platform_fixes.log` | 堆边界 + USART1 修复前后的 SHA、关键行、幂等结果 |
| `02a_platform_fix_selftest.log` | 在原始课程文件临时副本上应用修复两次的自测 |
| `02b_patch_selftest.log` | 两个补丁在原始课程文件临时副本上的 `patch --binary` 自测 |
| `<product>.build.log` | 每产品完整构建日志（含工具链、堆/UART 宏、退出码） |
| `<product>.verify.json` | 每产品静态核验（镜像头、符号、堆、UART、传感器代码、字符串） |
| `<product>.disassembly.txt` | 关键函数反汇编（堆、UART、ADC/PM2.5/BME280/I2C） |
| `source_checks.json` | 源码级 7 项检查 |
| `verify_all.json` | 四产品 + 源码检查的汇总，`all_passed` |
| `build_environment.txt` | 主机、工具链、输入包和工作树信息 |

## 核验结论

```text
course_light  33/33
course_gas    33/33
course_bme280 39/39
course_pm25   35/35
source         7/7
ALL_PASSED=True
```

## 边界

- 所有日志来自主机侧编译/静态检查；没有串口抓取或硬件操作。
- `verify_*.json` 的 `bin.sha256` 是核验时的 BIN SHA；重新构建后可能变化。
- OpenHarmony 的 `hal_sys_param` 会嵌入 `ohos_build_time`，因此 BIN 的字节级 SHA 不作为跨构建常量。
