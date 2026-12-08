#!/usr/bin/env bash
set -u
ROOT=/home/chest/ohos-task3-course
OUT="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
READELF="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-readelf"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
for f in "$OUT/OHOS_Image" "$OUT/obj/kernel/liteos_m/unstripped/bin/liteos" "$OUT/bin/HIHOPE-HH-SLHSP104" "$OUT/obj/vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/libled_demo.a"; do
  echo "===== $f ====="
  ls -l "$f" 2>&1
  file "$f" 2>&1
  echo "-- symtab sections --"
  "$READELF" -S "$f" 2>/dev/null | grep -E 'symtab|debug_info' || true
  echo "-- nm count --"
  "$NM" -a "$f" 2>&1 | wc -l
  echo "-- nm LED --"
  "$NM" -a "$f" 2>&1 | grep -iE 'LED|bsp_|MainEntry' | head -20 || true
  echo "-- readelf syms LED --"
  "$READELF" -sW "$f" 2>&1 | grep -iE 'LED_Task|bsp_led|MainEntry' | head -20 || true
  echo
done
echo "===== map head ====="
head -40 "$OUT/bin/HIHOPE-HH-SLHSP104.map"
echo "===== map libled ====="
grep -inE 'libled|led_demo|bsp_led|LED_Task' "$OUT/bin/HIHOPE-HH-SLHSP104.map" | head -40 || true
echo "===== strings offsets ====="
strings -t x "$OUT/bin/HIHOPE-HH-SLHSP104.bin" | grep -E 'led on|led off|LED_Task' || true
