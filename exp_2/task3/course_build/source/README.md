# 源码快照说明

本目录保存本次 `course_led.bin` 构建所对应的源码与构建脚本，便于复核和重放。

## 内容

| 路径 | 说明 |
| --- | --- |
| `vendor/hihope/HIHOPE-HH-SLHSP104/` | 课程附件中的完整产品目录，逐字节复制，未修改 |
| `course_vendor_device.tar.gz` | 本次实际使用的完整 `vendor/` + `device/` 快照（798 个文件） |
| `scripts/` | 隔离、构建、检查、打包脚本副本 |
| `SHA256SUMS` | 本目录文件的 SHA-256（不含 `SHA256SUMS` 自身） |

## LED 源码

任务三实现位于：

```text
vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/
├── BUILD.gn
├── bsp_led.c
├── bsp_led.h
└── main.c
```

关键文件哈希：

```text
b222303e4be6a6f2fc72bc6741c6ca12024c63a122d17177d671d8efa5d39165  bsp_led.c
72a38656081d948b18d8af13081c28b230aa4ce04fc8e5f385f4485b33441c17  bsp_led.h
16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1  main.c
958e42f9e6ea608164b8b8d906cc033c254ff13d5abd8c981bfd75fe07d05fc0  BUILD.gn
```

课程产品配置 `config.json` 未做修改。`exp_2/task3/src/.../thread_demo` 是文档摘录出的不完整片段，本次没有使用，也没有修改。

## 完整支持包

`course_vendor_device.tar.gz` 由隔离树中的 `vendor/` 和 `device/` 打包，二者与 `exp_2/task2/附件` 逐文件一致。解压方式：

```bash
mkdir -p /tmp/course-support
tar -xzf course_vendor_device.tar.gz -C /tmp/course-support
```

解压后得到 `vendor/`、`device/` 两个顶层目录。构建时还可以直接使用 `exp_2/task2/附件`，不依赖本压缩包。
