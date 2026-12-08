#!/usr/bin/env bash
# Test the generated patches against a temporary copy of the original course files.
set -euo pipefail

PKG="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件"
P1="/mnt/e/project_jetsonSmartCar/exp_3/task6/patches/0001-liteos-heap-size-from-linker.patch"
P2="/mnt/e/project_jetsonSmartCar/exp_3/task6/patches/0002-uart1-pa9-pa10-log.patch"
TMP="$(mktemp -d /tmp/task6-patch-selftest.XXXXXX)"
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/device/soc/artery/at32f4xx/liteos_m/include"
mkdir -p "$TMP/device/soc/artery/at32f4xx/liteos_m/src"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/include/target_config.h" "$TMP/device/soc/artery/at32f4xx/liteos_m/include/"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h" "$TMP/device/soc/artery/at32f4xx/liteos_m/include/"
cp "$PKG/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c" "$TMP/device/soc/artery/at32f4xx/liteos_m/src/"

cd "$TMP"
if ! patch -p1 --binary --dry-run < "$P1" > /tmp/p1.out 2>&1; then
  echo "P1 dry-run failed"; cat /tmp/p1.out; exit 1
fi
if ! patch -p1 --binary --dry-run < "$P2" > /tmp/p2.out 2>&1; then
  echo "P2 dry-run failed"; cat /tmp/p2.out; exit 1
fi
patch -p1 --binary < "$P1" > /tmp/p1.apply 2>&1
patch -p1 --binary < "$P2" > /tmp/p2.apply 2>&1
grep -q 'LOSCFG_SYS_HEAP_SIZE.*__heap_end.*__heap_start' "$TMP/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
grep -q '#define PRINT_UART USART1' "$TMP/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
grep -q 'usart_receiver_enable(PRINT_UART, FALSE)' "$TMP/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
echo "PATCH_SELFTEST_OK"
