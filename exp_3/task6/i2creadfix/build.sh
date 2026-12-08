#!/usr/bin/env bash
set -euo pipefail
root=/home/chest/ohos-task6-course
delivery=/mnt/e/project_jetsonSmartCar/exp_3/task6
evidence="$delivery/i2creadfix"
compiler=/home/chest/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin
export PATH="/home/chest/miniconda3/envs/jetson/bin:/home/chest/ohos-tools/hc-gen:$compiler:$PATH"
export PYTHONPATH="$root/build:$root/build/hb"
export CCACHE_DISABLE=1
cd "$root"
python build.py --python-dir /home/chest/miniconda3/envs/jetson/bin --product-name course_bme280 --ccache --no-prebuilt-sdk 2>&1 | tee "$evidence/build.log"
output="$root/out/slhsp104/course_bme280"
test ! -e "$delivery/firmware/course_bme280_i2c_run.bin"
cp "$output/bin/course_bme280.bin" "$delivery/firmware/course_bme280_i2c_run.bin"
cp "$output/unstripped/bin/course_bme280" "$evidence/course_bme280_i2c_run.elf"
cp "$output/bin/course_bme280.hex" "$evidence/course_bme280_i2c_run.hex"
"$compiler/arm-none-eabi-objdump" -d "$evidence/course_bme280_i2c_run.elf" > "$evidence/disassembly.txt"
sha256sum "$delivery/firmware/course_bme280.bin" "$delivery/firmware/course_bme280_i2cfix.bin" "$delivery/firmware/course_bme280_i2c_run.bin" | tee "$evidence/SHA256SUMS"
"$compiler/arm-none-eabi-size" "$evidence/course_bme280_i2c_run.elf"
