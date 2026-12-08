#!/usr/bin/env bash
# Build the v2 TX-only USART1 serial-status firmware in the v2 tree.
set -uo pipefail

ROOT=/home/chest/ohos-task3-serial-v2
PYTHON="$HOME/miniconda3/envs/jetson/bin/python"
PYTHON_DIR="$HOME/miniconda3/envs/jetson/bin"
HC_GEN="$HOME/ohos-tools/hc-gen"
COMPILER="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
ARTIFACTS="$HOME/task3-led-artifacts"
STAMP=$(date +%Y%m%d-%H%M%S)
LOG="${1:-$ARTIFACTS/logs/${STAMP}_course_led_serial_v2.build.log}"

if [ ! -d "$ROOT" ]; then
  echo "missing v2 tree: $ROOT" >&2
  exit 2
fi
mkdir -p "$ARTIFACTS/logs"
cd "$ROOT" || exit 2
export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8

{
  echo "=== task3 course LED USART1 serial-status v2 (TX-only) build ==="
  date --iso-8601=seconds
  echo "root=$ROOT"
  echo "host=$(uname -srm)"
  echo "python=$("$PYTHON" --version 2>&1)"
  echo "compiler=$("$COMPILER/arm-none-eabi-gcc" --version | head -1)"
  echo "ccache_disabled=1"
  echo "command=$PYTHON build.py --python-dir $PYTHON_DIR --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk"
  echo "heap_size_line:"
  grep -n 'LOSCFG_SYS_HEAP_SIZE' device/soc/artery/at32f4xx/liteos_m/include/target_config.h
  echo "serial_macros:"
  grep -nE 'PRINT_UART|PRINT_UART_TX_PIN|PRINT_UART_RX_PIN|PRINT_UART_GPIO|PRINT_UART_BAUDRATE' \
    device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
  echo "tx_gpio_config:"
  grep -nE 'gpio_mode|gpio_pins|gpio_init\(|usart_receiver_enable|usart_transmitter_enable' \
    device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c | head -20
  echo "=== output ==="
} > "$LOG"

set +e
"$PYTHON" "$ROOT/build.py" --python-dir "$PYTHON_DIR" \
  --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk 2>&1 | tee -a "$LOG"
rc=${PIPESTATUS[0]}
set -e

echo "BUILD_EXIT_CODE=$rc" | tee -a "$LOG"
echo "LOG=$LOG"
exit "$rc"
