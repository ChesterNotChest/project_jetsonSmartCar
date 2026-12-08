#!/usr/bin/env bash
# Build the unmodified course HIHOPE-HH-SLHSP104 product in the isolated tree.
set -uo pipefail

ROOT=/home/chest/ohos-task3-course
PYTHON="$HOME/miniconda3/envs/jetson/bin/python"
PYTHON_DIR="$HOME/miniconda3/envs/jetson/bin"
HC_GEN="$HOME/ohos-tools/hc-gen"
COMPILER="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
ARTIFACTS="$HOME/task3-led-artifacts"
STAMP=$(date +%Y%m%d-%H%M%S)
LOG="${1:-$ARTIFACTS/logs/${STAMP}_course_full_build.log}"

mkdir -p "$ARTIFACTS/logs"
cd "$ROOT" || exit 2
export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8

{
  echo "=== task3 course LED build (unmodified course config) ==="
  date --iso-8601=seconds
  echo "root=$ROOT"
  echo "host=$(uname -srm)"
  echo "python=$("$PYTHON" --version 2>&1)"
  echo "compiler=$("$COMPILER/arm-none-eabi-gcc" --version | head -1)"
  echo "ccache_disabled=1"
  echo "command=$PYTHON build.py --python-dir $PYTHON_DIR --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk"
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
