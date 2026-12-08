#!/usr/bin/env bash
# Copy heapfix build outputs to the deliverable tree under new names only.
set -eu

SRC=/home/chest/ohos-task3-course/out/slhsp104/HIHOPE-HH-SLHSP104
DST=/mnt/e/project_jetsonSmartCar/exp_2/task3
BUILD_LOG=/home/chest/task3-led-artifacts/logs/20261208-heapfix-kernelrebuild_course_full_build.log

for target in \
  "$DST/firmware/course_led_heapfix.bin" \
  "$DST/firmware/course_led_heapfix.elf" \
  "$DST/firmware/course_led_heapfix.hex" \
  "$DST/logs/course_led_heapfix.build.log"; do
  if [ -e "$target" ]; then
    echo "refusing to overwrite existing path: $target" >&2
    exit 3
  fi
done

cp -n "$SRC/bin/HIHOPE-HH-SLHSP104.bin" "$DST/firmware/course_led_heapfix.bin"
cp -n "$SRC/unstripped/bin/HIHOPE-HH-SLHSP104" "$DST/firmware/course_led_heapfix.elf"
cp -n "$SRC/bin/HIHOPE-HH-SLHSP104.hex" "$DST/firmware/course_led_heapfix.hex"
cp -n "$BUILD_LOG" "$DST/logs/course_led_heapfix.build.log"

sha256sum \
  "$DST/firmware/course_led_heapfix.bin" \
  "$DST/firmware/course_led_heapfix.elf" \
  "$DST/firmware/course_led_heapfix.hex" \
  "$DST/firmware/car_led.bin" \
  "$DST/firmware/course_led.bin" \
  "$DST/logs/course_led_heapfix.build.log"
