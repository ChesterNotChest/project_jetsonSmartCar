#!/usr/bin/env bash
# Read-only verification of the heapfix image. Does not touch firmware or course files.
set -u

ROOT=/home/chest/ohos-task3-course
OUT="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104"
ELF="$OUT/unstripped/bin/HIHOPE-HH-SLHSP104"
BIN="$OUT/bin/HIHOPE-HH-SLHSP104.bin"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
SIZE="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-size"
LOG="${1:-/mnt/e/project_jetsonSmartCar/exp_2/task3/logs/course_led_heapfix.inspect.log}"

mkdir -p "$(dirname "$LOG")"
{
  echo "=== heapfix static inspection $(date --iso-8601=seconds) ==="
  echo "elf=$ELF"
  echo "bin=$BIN"
  echo

  echo "=== patched target_config line ==="
  grep -n 'LOSCFG_SYS_HEAP_SIZE' "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
  echo

  echo "=== link-time heap/stack symbols ==="
  "$NM" -n "$ELF" | grep -E ' (__heap_start|__heap_end|__heap_lenth|__stack_limit|__stack_end|_estack|_end)$'
  echo

  echo "=== size ==="
  "$SIZE" "$ELF"
  echo

  echo "=== OsMemSystemInit disassembly ==="
  "$OBJDUMP" -d --disassemble=OsMemSystemInit "$ELF"
  echo

  echo "=== heap-related constants/literals in OsMemSystemInit ==="
  "$OBJDUMP" -d --disassemble=OsMemSystemInit "$ELF" | grep -E '32000|14310|20016000|20001cf0|20015ff8|20015ffc|sub|str' || true
  echo

  echo "=== LOS_KernelInit call site ==="
  "$OBJDUMP" -d --disassemble=LOS_KernelInit "$ELF" | grep -A2 -B2 'OsMemSystemInit' || true
  echo

  echo "=== LED symbols and behavior ==="
  "$NM" -n "$ELF" | grep -E ' (LED_Task|MainEntry|bsp_led_init|bsp_led_on|bsp_led_off|gpio_bits_set|gpio_bits_reset|osDelay)$'
  "$OBJDUMP" -d --disassemble=LED_Task "$ELF" | grep -E 'bsp_led_on|bsp_led_off|osDelay|#500|LED_Task\+0x10' || true
  echo

  echo "=== packed binary sha/size/header ==="
  sha256sum "$BIN"
  ls -l "$BIN"
  file "$BIN"
  od -An -tx4 -N16 "$BIN"
} > "$LOG" 2>&1
cat "$LOG"
