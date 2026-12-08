# Task 8 source snapshot

`src/` 是本次构建实际使用的源码快照，便于逐字节复核；它不是一棵可独立编译的 OpenHarmony 树，
完整构建树是 `/home/chest/ohos-task8-course`。

## 目录

```text
src/
├── device/soc/artery/at32f4xx/liteos_m/
│   ├── include/target_config.h          # 单行堆边界修复后的版本
│   ├── include/at32f403a_407_board.h    # USART1 PA9/PA10 宏
│   └── src/at32f403a_407_board.c        # USART1 115200 TX-only 轮询实现
└── vendor/hihope/HIHOPE-HH-SLHSP104/
    ├── BUILD.gn                         # task8_demo GN 选择器
    └── demo/
        ├── BUILD.gn                     # 6 个示例静态库
        ├── task8_common/task8_common.h  # tick 换算、线程名/状态辅助
        ├── task8_delay/
        ├── task8_thread/
        ├── task8_mutex/
        ├── task8_msgq/
        ├── task8_semaphore/
        └── task8_chassis/
```

## 与补丁的关系

- `device/` 下 3 个文件是 `course_build/patches/` 应用后的最终版本；
- `vendor/.../BUILD.gn` 和 `demo/BUILD.gn` 是任务 8 的构建入口；
- 其余课程源码（包括 `led_demo`）保留在隔离树中，未链接进任务 8 固件；
- `src/` 不包含 `led_demo` 的修改，也不包含课程 `vendor/device` 的完整副本。

## 关键哈希

| 文件 | SHA-256 |
| --- | --- |
| `target_config.h` | `3de5c9765b079c838d699e962dd3fc355f7632067fd4231b2dedf085f24baa3a` |
| `at32f403a_407_board.h` | `357baf7079da69907100d9c9afe744d25b6a05cc5f00856b7952f66c2c0d14a1` |
| `at32f403a_407_board.c` | `3efd468e70ef3b1183b6becf1bcbe00df995c84abeb49737b546d05499294318` |
| `vendor/.../BUILD.gn` | `1bb1a370a928ad00807a52a0c501aaaa3afa1cbd0cbdf89a76c5c93e128061b5` |
| `vendor/.../demo/BUILD.gn` | `9f639ff374e767e9e5877e25d293c7d267cd07e62ead2fcb1c8617899f8e5513` |

顶层 `SHA256SUMS` 覆盖 `src/` 中每个文件。
