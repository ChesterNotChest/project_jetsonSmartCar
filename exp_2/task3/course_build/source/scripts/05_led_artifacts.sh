#!/usr/bin/env bash
set -u
OUT=/home/chest/ohos-task3-course/out/slhsp104/HIHOPE-HH-SLHSP104
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
cd "$OUT" || exit 2

echo "===== files named HIHOPE-HH-SLHSP104 ====="
find . -type f -name '*HIHOPE-HH-SLHSP104*' -exec ls -l {} \; | sort -k5n

echo
echo "===== LED build files ====="
find . -path '*led_demo*' -exec ls -l {} \;

echo
echo "===== libs/libled_demo.a ====="
ls -l libs/libled_demo.a 2>&1
"$NM" -a libs/libled_demo.a 2>&1 | head -60

echo
echo "===== build.ninja LED references ====="
grep -n 'led_demo' build.ninja | head -30

echo
echo "===== build.ninja firmware link ====="
grep -n 'bin/HIHOPE-HH-SLHSP104' build.ninja | tail -20

echo
echo "===== LED object symbols ====="
for object in $(find . -path '*led_demo*' -name '*.o' | sort); do
  echo "--- $object"
  "$NM" -a "$object" 2>&1 | grep -E 'LED_Task|MainEntry|bsp_led|VTask|printf|osDelay|gpio_' || true
done
