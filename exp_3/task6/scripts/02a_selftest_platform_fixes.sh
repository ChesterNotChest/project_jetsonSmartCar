#!/usr/bin/env bash
# Self-test: apply the platform fixes to a temporary copy of the original
# course files, twice, and verify the resulting content.
set -euo pipefail

PKG="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件"
FIX="/mnt/e/project_jetsonSmartCar/exp_3/task6/scripts/02_apply_platform_fixes.py"
TMP="$(mktemp -d /tmp/task6-fix-selftest.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/device/soc/artery/at32f4xx/liteos_m/include"
mkdir -p "$TMP/device/soc/artery/at32f4xx/liteos_m/src"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/include/target_config.h" \
   "$TMP/device/soc/artery/at32f4xx/liteos_m/include/"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h" \
   "$TMP/device/soc/artery/at32f4xx/liteos_m/include/"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c" \
   "$TMP/device/soc/artery/at32f4xx/liteos_m/src/"

python3 "$FIX" --root "$TMP" --log "$TMP/fix1.log" >/dev/null
python3 "$FIX" --root "$TMP" --log "$TMP/fix2.log" >/dev/null

BOARD_C="$TMP/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
BOARD_H="$TMP/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
TARGET="$TMP/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"

grep -q 'LOSCFG_SYS_HEAP_SIZE.*__heap_end.*__heap_start' "$TARGET"
grep -q '#define PRINT_UART USART1' "$BOARD_H"
grep -q '#define PRINT_UART_TX_PIN GPIO_PINS_9' "$BOARD_H"
grep -q '#define PRINT_UART_RX_PIN GPIO_PINS_10' "$BOARD_H"
grep -q 'gpio_init_struct.gpio_mode = GPIO_MODE_INPUT' "$BOARD_C"
grep -q 'usart_receiver_enable(PRINT_UART, FALSE)' "$BOARD_C"
grep -q 'void Usart1_send_byte(uint8_t data)' "$BOARD_C"
! grep -q 'USART2_IRQHandler' "$BOARD_C"
! grep -q 'Usart2_send_byte' "$BOARD_C"
! grep -q 'retargets the c library printf function to the usart' "$BOARD_C"

echo "PLATFORM_FIX_SELFTEST_OK"
