#!/usr/bin/env bash
set -u
OUT=/home/chest/ohos-task3-course/out/slhsp104/HIHOPE-HH-SLHSP104
ELF="$OUT/unstripped/bin/HIHOPE-HH-SLHSP104"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
SIZE="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-size"

echo "===== $ELF ====="
file "$ELF"
"$SIZE" "$ELF"
echo
echo "===== required symbols ====="
"$NM" -n "$ELF" | grep -E ' (LED_Task|bsp_led_init|bsp_led_on|bsp_led_off|MainEntry|VTask_Create|gpio_bits_set|gpio_bits_reset|gpio_init|crm_periph_clock_enable|osDelay|osThreadNew)$' || true
echo
echo "===== disassembly ====="
for symbol in led_gpio_config LED_Task MainEntry bsp_led_init bsp_led_on bsp_led_off; do
  echo "----- $symbol -----"
  "$OBJDUMP" -d --disassemble="$symbol" "$ELF" || true
  echo
done
