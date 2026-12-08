#!/usr/bin/env bash
# Static inspection of the course LED firmware. No hardware access.
set -u

ROOT=/home/chest/ohos-task3-course
OUT="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104"
BIN="$OUT/bin/HIHOPE-HH-SLHSP104.bin"
ELF="$OUT/unstripped/bin/HIHOPE-HH-SLHSP104"
ARTIFACTS="$HOME/task3-led-artifacts"
LOG="$ARTIFACTS/logs/20261208-140925_course_full_build.inspect.log"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
READELF="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-readelf"
SIZE="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-size"

mkdir -p "$ARTIFACTS/logs"
{
  echo "=== static inspection $(date --iso-8601=seconds) ==="
  echo "bin=$BIN"
  ls -l "$BIN" "$ELF" "$OUT/bin/HIHOPE-HH-SLHSP104.map"
  sha256sum "$BIN" "$ELF"
  echo
  echo "=== file / header ==="
  file "$BIN" "$ELF"
  "$READELF" -h "$ELF" | grep -E 'Class|Machine|Entry point|Type'
  echo
  echo "=== size ==="
  "$SIZE" "$ELF"
  echo
  echo "=== first 16 bytes (little-endian initial SP, reset vector) ==="
  od -An -tx4 -N16 "$BIN"
  echo
  echo "=== required symbols in unstripped image ==="
  "$NM" -n "$ELF" | grep -E ' (LED_Task|bsp_led_init|bsp_led_on|bsp_led_off|MainEntry|gpio_bits_set|gpio_bits_reset|gpio_init|crm_periph_clock_enable|osDelay)$' || true
  echo
  echo "=== libled_demo.a symbols ==="
  "$NM" -a "$OUT/libs/libled_demo.a" | grep -E 'LED_Task|MainEntry|bsp_led_(init|on|off)|VTask_Create' || true
  echo
  echo "=== LED strings in packed binary ==="
  strings "$BIN" | grep -nE 'led on|led off|LED_Task|LED_Task' | head -10 || true
  echo
  echo "=== led_gpio_config disassembly ==="
  "$OBJDUMP" -d --disassemble=led_gpio_config "$ELF" || true
  echo
  echo "=== LED_Task disassembly ==="
  "$OBJDUMP" -d --disassemble=LED_Task "$ELF" || true
  echo
  echo "=== MainEntry disassembly ==="
  "$OBJDUMP" -d --disassemble=MainEntry "$ELF" || true
  echo
  echo "=== bsp_led_init disassembly ==="
  "$OBJDUMP" -d --disassemble=bsp_led_init "$ELF" || true
  echo
  echo "=== bsp_led_on disassembly ==="
  "$OBJDUMP" -d --disassemble=bsp_led_on "$ELF" || true
  echo
  echo "=== bsp_led_off disassembly ==="
  "$OBJDUMP" -d --disassemble=bsp_led_off "$ELF" || true
} > "$LOG" 2>&1
cat "$LOG"
