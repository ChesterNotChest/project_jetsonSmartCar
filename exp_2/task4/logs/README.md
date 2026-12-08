# 构建日志说明

| 文件 | 产品 | 退出码 | 结果 |
| --- | --- | ---: | --- |
| `course_motor.build.log` | `course_motor` | 0 | `course_motor build success` |
| `course_encoder.build.log` | `course_encoder` | 0 | `course_encoder build success` |

这些是 **编译日志**，不是实板串口日志。本轮没有连接、烧录、复位或串口操作任何硬件。

复现命令（在隔离工作区 `/home/chest/ohos-task4-course` 中）：

```bash
export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$HOME/miniconda3/envs/jetson/bin:$HOME/ohos-tools/hc-gen:$PWD/prebuilts/build-tools/linux-x86/bin:$PATH"
export PYTHONPATH="$PWD/build:$PWD/build/hb"
export CCACHE_DISABLE=1

python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_motor --ccache --no-prebuilt-sdk
python build.py --python-dir "$HOME/miniconda3/envs/jetson/bin" \
  --product-name course_encoder --ccache --no-prebuilt-sdk
```

日志中的上游 warning 来自 OpenHarmony 的 HDF/init/security 等既有源码；本轮新增的
`motor.c`、`motor_demo.c`、`bsp_encoder.c`、`encoder_demo.c` 没有 warning/error。

静态检查报告在上级目录的 `verify_motor.json`、`verify_encoder.json`。
