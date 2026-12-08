#!/usr/bin/env bash
# One-command reproducible rebuild of the four task-6 firmware images.
#
# Prerequisites (existing environment, not modified by this script):
#   ~/ohos                       configured OpenHarmony 4.1 tree (read-only)
#   ~/ohos-tools/...             ARM GCC 10.3 and hc-gen
#   ~/miniconda3/envs/jetson     Python 3.10 build environment
#   exp_2/task2/附件             real course vendor/device package
#
# The workspace is ~/ohos-task6-course.  The original ~/ohos tree is never
# written to.  This script does not flash, reset, or open a serial port.
set -euo pipefail

DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DELIVERY="$(cd "$DIR/.." && pwd)"

echo "=== task6 reproduce: prepare ==="
bash "$DIR/01_prepare_workspace.sh"

echo "=== task6 reproduce: platform fixes (idempotent) ==="
python3 "$DIR/02_apply_platform_fixes.py" \
  --root "${ROOT:-$HOME/ohos-task6-course}" \
  --log "$DELIVERY/logs/02_platform_fixes.log"

echo "=== task6 reproduce: clean only task6 outputs ==="
bash "$DIR/03a_clean_task6_outputs.sh"

echo "=== task6 reproduce: build four products ==="
bash "$DIR/03_build_all.sh"

echo "=== task6 reproduce: verify ==="
python3 "$DIR/04_verify.py"

echo "=== task6 reproduce: environment ==="
bash "$DIR/05_collect_environment.sh"

echo "REPRODUCE_OK"
