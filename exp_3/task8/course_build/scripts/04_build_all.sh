#!/usr/bin/env bash
# Build all six Task 8 firmware variants, one after another.
set -euo pipefail

DELIV=/mnt/e/project_jetsonSmartCar/exp_3/task8
SCRIPT="$DELIV/course_build/scripts/02_build_variant.sh"

for variant in \
  task8_delay \
  task8_thread \
  task8_mutex \
  task8_msgq \
  task8_semaphore \
  task8_chassis
do
  echo "######## $variant ########"
  bash "$SCRIPT" "$variant"
done

echo "ALL_BUILDS_OK"
