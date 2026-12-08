#!/usr/bin/env bash
# Build one Task 8 demo variant in the isolated tree.
#
# Usage: 02_build_variant.sh <task8_delay|task8_thread|task8_mutex|task8_msgq|task8_semaphore|task8_chassis> [log]
set -uo pipefail

ROOT=/home/chest/ohos-task8-course
DELIV=/mnt/e/project_jetsonSmartCar/exp_3/task8
PYTHON="$HOME/miniconda3/envs/jetson/bin/python"
PYTHON_DIR="$HOME/miniconda3/envs/jetson/bin"
HC_GEN="$HOME/ohos-tools/hc-gen"
COMPILER="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
ARTIFACTS="$HOME/task8-artifacts"

VARIANT="${1:?usage: 02_build_variant.sh <variant> [log]}"
case "$VARIANT" in
  task8_delay|task8_thread|task8_mutex|task8_msgq|task8_semaphore|task8_chassis) ;;
  *)
    echo "unknown variant: $VARIANT" >&2
    exit 2
    ;;
esac

LOG="${2:-$DELIV/logs/${VARIANT}.build.log}"
mkdir -p "$(dirname "$LOG")" "$ARTIFACTS/$VARIANT"
: > "$LOG"

cd "$ROOT" || exit 3
export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8
export TERM=dumb

{
  echo "=== Task 8 build: $VARIANT ==="
  date --iso-8601=seconds
  echo "root=$ROOT"
  echo "host=$(uname -srm)"
  echo "python=$("$PYTHON" --version 2>&1)"
  echo "compiler=$("$COMPILER/arm-none-eabi-gcc" --version | head -1)"
  echo "ccache_disabled=1"
  echo "gn_arg=task8_demo=\"$VARIANT\""
  echo "command=$PYTHON build.py --python-dir $PYTHON_DIR --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk --gn-args task8_demo=\"$VARIANT\""
  echo "serial_macros:"
  grep -nE 'PRINT_UART|PRINT_UART_TX_PIN|PRINT_UART_RX_PIN|PRINT_UART_GPIO|PRINT_UART_BAUDRATE' \
    device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
  echo "heap_size_line:"
  grep -n 'LOSCFG_SYS_HEAP_SIZE' \
    device/soc/artery/at32f4xx/liteos_m/include/target_config.h
  echo "=== output ==="
} >> "$LOG"

set +e
"$PYTHON" "$ROOT/build.py" --python-dir "$PYTHON_DIR" \
  --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk \
  --gn-args "task8_demo=\"$VARIANT\"" 2>&1 | tee -a "$LOG"
rc=${PIPESTATUS[0]}
set -e

# Strip ANSI colour sequences while keeping every build message.
sed -i -r 's/\x1B\[[0-9;]*[mK]//g' "$LOG" 2>/dev/null || true

echo "BUILD_EXIT_CODE=$rc" | tee -a "$LOG"

OUT="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104"
BIN="$OUT/bin/HIHOPE-HH-SLHSP104.bin"
HEX="$OUT/bin/HIHOPE-HH-SLHSP104.hex"
ELF="$OUT/unstripped/bin/HIHOPE-HH-SLHSP104"

if [ "$rc" -ne 0 ]; then
  echo "BUILD_FAILED variant=$VARIANT" >&2
  exit "$rc"
fi
if [ ! -f "$BIN" ] || [ ! -f "$ELF" ]; then
  echo "missing build output: $BIN or $ELF" >&2
  exit 4
fi

cp -f "$BIN" "$ARTIFACTS/$VARIANT/$VARIANT.bin"
cp -f "$HEX" "$ARTIFACTS/$VARIANT/$VARIANT.hex"
cp -f "$ELF" "$ARTIFACTS/$VARIANT/$VARIANT.elf"

{
  echo "variant=$VARIANT"
  echo "bin_size=$(stat -c '%s' "$BIN")"
  echo "bin_sha256=$(sha256sum "$BIN" | cut -d' ' -f1)"
  echo "hex_sha256=$(sha256sum "$HEX" | cut -d' ' -f1)"
  echo "elf_sha256=$(sha256sum "$ELF" | cut -d' ' -f1)"
  echo "log=$LOG"
} | tee -a "$LOG"

echo "ARTIFACT_DIR=$ARTIFACTS/$VARIANT"
