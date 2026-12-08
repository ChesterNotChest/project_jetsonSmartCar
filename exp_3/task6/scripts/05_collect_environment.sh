#!/usr/bin/env bash
# Record the host, toolchain and input revisions used for the task-6 build.
set -euo pipefail

ROOT="${ROOT:-$HOME/ohos-task6-course}"
DELIVERY="${DELIVERY:-/mnt/e/project_jetsonSmartCar/exp_3/task6}"
PKG="${PKG:-/mnt/e/project_jetsonSmartCar/exp_2/task2/附件}"
OUT="$DELIVERY/logs/build_environment.txt"
PYTHON="${PYTHON:-$HOME/miniconda3/envs/jetson/bin/python}"
COMPILER="${COMPILER:-$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin}"
GN="$ROOT/prebuilts/build-tools/linux-x86/bin/gn"
NINJA="$ROOT/prebuilts/build-tools/linux-x86/bin/ninja"
export LC_ALL=C.UTF-8

mkdir -p "$(dirname "$OUT")"
{
  echo "=== task6 build environment ==="
  date --iso-8601=seconds
  echo "host: $(uname -srm)"
  echo "distro: $(. /etc/os-release && echo "$PRETTY_NAME")"
  echo "root: $ROOT"
  echo "root size: $(du -sh "$ROOT" | cut -f1)"
  echo "workspace is separate from ~/ohos: yes"
  echo "ccache: CCACHE_DISABLE=1 (cache not used)"
  echo
  echo "python (conda jetson): $("$PYTHON" --version 2>&1)"
  echo "python3: $(python3 --version 2>&1)"
  echo "arm gcc: $("$COMPILER/arm-none-eabi-gcc" --version | head -1)"
  echo "arm objcopy: $("$COMPILER/arm-none-eabi-objcopy" --version | head -1)"
  echo "gn: $("$GN" --version 2>&1)"
  echo "ninja: $("$NINJA" --version 2>&1)"
  echo
  echo "source tree ~/ohos revision:"
  if git -C "$HOME/ohos" rev-parse HEAD >/dev/null 2>&1; then
    git -C "$HOME/ohos" rev-parse HEAD
    git -C "$HOME/ohos" describe --tags --always 2>/dev/null || true
  else
    echo "  (no git metadata)"
  fi
  echo
  echo "course package: $PKG"
  echo "course package vendor files: $(find "$PKG/vendor" -type f | wc -l)"
  echo "course package device files: $(find "$PKG/device" -type f | wc -l)"
  echo "workspace vendor files (course + task6 overlay): $(find "$ROOT/vendor" -type f | wc -l)"
  echo "workspace device files: $(find "$ROOT/device" -type f | wc -l)"
  echo
  echo "platform-fixed file SHA-256:"
  sha256sum \
    "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/target_config.h" \
    "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h" \
    "$ROOT/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
  echo
  echo "build command per product:"
  echo "  $PYTHON build.py --python-dir $HOME/miniconda3/envs/jetson/bin --product-name <product> --ccache --no-prebuilt-sdk"
  echo "products: course_light course_gas course_bme280 course_pm25"
} > "$OUT" 2>&1

echo "ENVIRONMENT_LOG=$OUT"
