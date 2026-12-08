#!/usr/bin/env bash
# Build the four independent task-6 sensor products.
#
# Usage:
#   bash 03_build_all.sh                 # all four
#   bash 03_build_all.sh course_light    # one or more selected products
set -uo pipefail

ROOT="${ROOT:-$HOME/ohos-task6-course}"
PYTHON="${PYTHON:-$HOME/miniconda3/envs/jetson/bin/python}"
PYTHON_DIR="${PYTHON_DIR:-$HOME/miniconda3/envs/jetson/bin}"
HC_GEN="${HC_GEN:-$HOME/ohos-tools/hc-gen}"
COMPILER="${COMPILER:-$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin}"
DELIVERY="${DELIVERY:-/mnt/e/project_jetsonSmartCar/exp_3/task6}"
LOGS="$DELIVERY/logs"
FIRMWARE="$DELIVERY/firmware"
ARTIFACTS="$DELIVERY/artifacts"

if [ "$#" -gt 0 ]; then
  PRODUCTS=("$@")
else
  PRODUCTS=(course_light course_gas course_bme280 course_pm25)
fi

if [ ! -d "$ROOT" ]; then
  echo "missing workspace: $ROOT" >&2
  exit 2
fi

mkdir -p "$LOGS" "$FIRMWARE" "$ARTIFACTS"
cd "$ROOT" || exit 2

export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8

for product in "${PRODUCTS[@]}"; do
  log="$LOGS/${product}.build.log"
  {
    echo "=== task6 build: $product ==="
    date --iso-8601=seconds
    echo "root=$ROOT"
    echo "product=$product"
    echo "host=$(uname -srm)"
    echo "python=$("$PYTHON" --version 2>&1)"
    echo "compiler=$("$COMPILER/arm-none-eabi-gcc" --version | head -1)"
    echo "ccache_disabled=$CCACHE_DISABLE"
    echo "heap_size_line:"
    grep -n 'LOSCFG_SYS_HEAP_SIZE' device/soc/artery/at32f4xx/liteos_m/include/target_config.h
    echo "uart_macros:"
    grep -nE 'PRINT_UART|PRINT_UART_TX_PIN|PRINT_UART_RX_PIN|PRINT_UART_GPIO|PRINT_UART_BAUDRATE' \
      device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
    echo "=== output ==="
  } > "$log"

  echo "=== building $product ==="
  set +e
  "$PYTHON" "$ROOT/build.py" --python-dir "$PYTHON_DIR" \
    --product-name "$product" --ccache --no-prebuilt-sdk 2>&1 | tee -a "$log"
  rc=${PIPESTATUS[0]}
  set -e

  echo "BUILD_EXIT_CODE=$rc" | tee -a "$log"
  if [ "$rc" -ne 0 ]; then
    echo "BUILD_FAILED=$product rc=$rc" >&2
    exit "$rc"
  fi

  build_dir="$ROOT/out/slhsp104/$product"
  bin="$build_dir/bin/$product.bin"
  elf="$build_dir/unstripped/bin/$product"
  if [ ! -f "$bin" ]; then
    echo "missing BIN: $bin" >&2
    exit 3
  fi
  if [ ! -f "$elf" ]; then
    echo "missing ELF: $elf" >&2
    exit 4
  fi

  hex="$(find "$build_dir" -maxdepth 4 -type f -name '*.hex' 2>/dev/null | head -1)"
  map="$(find "$build_dir" -maxdepth 4 -type f -name '*.map' 2>/dev/null | head -1)"

  mkdir -p "$ARTIFACTS/$product"
  cp -f "$bin" "$FIRMWARE/$product.bin"
  cp -f "$elf" "$FIRMWARE/$product.elf"
  cp -f "$bin" "$ARTIFACTS/$product/$product.bin"
  cp -f "$elf" "$ARTIFACTS/$product/$product.elf"
  if [ -n "$hex" ] && [ -f "$hex" ]; then
    cp -f "$hex" "$FIRMWARE/$product.hex"
    cp -f "$hex" "$ARTIFACTS/$product/$product.hex"
  fi
  if [ -n "$map" ] && [ -f "$map" ]; then
    cp -f "$map" "$ARTIFACTS/$product/$product.map"
  fi

  "$COMPILER/arm-none-eabi-size" "$elf" | tee "$ARTIFACTS/$product/$product.size.txt"
  "$COMPILER/arm-none-eabi-nm" -n "$elf" > "$ARTIFACTS/$product/$product.symbols.txt" 2>/dev/null || true
  sha256sum "$bin" | tee "$ARTIFACTS/$product/$product.bin.sha256"

  echo "ARTIFACTS=$ARTIFACTS/$product"
  echo "FIRMWARE=$FIRMWARE/$product.bin"
done

echo "ALL_BUILDS_OK"
