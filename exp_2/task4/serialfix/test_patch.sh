#!/usr/bin/env bash
set -euo pipefail
ROOT=/home/chest/ohos-task4-serial
PATCH=/mnt/e/project_jetsonSmartCar/exp_2/task4/serialfix/usart1_log_path.patch
TEST=/tmp/serial_patch_test
rm -rf "$TEST"
mkdir -p "$TEST/device/soc/artery/at32f4xx/liteos_m/src" \
         "$TEST/device/soc/artery/at32f4xx/liteos_m/include"
cp "$ROOT/serialfix/orig/at32f403a_407_board.c" \
   "$TEST/device/soc/artery/at32f4xx/liteos_m/src/"
cp "$ROOT/serialfix/orig/at32f403a_407_board.h" \
   "$TEST/device/soc/artery/at32f4xx/liteos_m/include/"
cd "$TEST"
patch -p1 --dry-run < "$PATCH"
patch -p1 < "$PATCH"
sha256sum device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c \
          device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
echo "--- isolated tree ---"
sha256sum "$ROOT/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c" \
          "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
