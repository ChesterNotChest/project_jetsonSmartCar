#!/usr/bin/env bash
# Run the static verifier for every built Task 8 variant.
set -euo pipefail

DELIV=/mnt/e/project_jetsonSmartCar/exp_3/task8
PYTHON="$HOME/miniconda3/envs/jetson/bin/python"
ARTIFACTS="$HOME/task8-artifacts"
ROOT=/home/chest/ohos-task8-course

for variant in \
  task8_delay \
  task8_thread \
  task8_mutex \
  task8_msgq \
  task8_semaphore \
  task8_chassis
do
  echo "######## verify $variant ########"
  "$PYTHON" "$DELIV/course_build/scripts/03_verify_firmware.py" \
    --variant "$variant" \
    --bin "$ARTIFACTS/$variant/$variant.bin" \
    --elf "$ARTIFACTS/$variant/$variant.elf" \
    --hex "$ARTIFACTS/$variant/$variant.hex" \
    --root "$ROOT" \
    --out-dir "$DELIV/logs"
done

"$PYTHON" "$DELIV/course_build/scripts/05_aggregate_checks.py"
echo "ALL_VERIFICATIONS_DONE"
