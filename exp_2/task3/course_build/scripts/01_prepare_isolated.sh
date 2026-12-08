#!/usr/bin/env bash
# Create an isolated OpenHarmony tree for the task-3 course LED build.
# The user's ~/ohos tree is only read, never written.
set -euo pipefail

ROOT=/home/chest/ohos-task3-course
SRC=/home/chest/ohos
VENDOR_SRC="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/vendor"
DEVICE_SRC="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/device"

if [ -e "$ROOT" ]; then
  echo "Refusing to overwrite existing isolated tree: $ROOT" >&2
  exit 3
fi

mkdir -p "$ROOT"
# Copy the configured OpenHarmony 4.1 source, but not the shared out/, .repo/,
# or the currently installed vendor/device trees.
rsync -a \
  --exclude=/out --exclude=/.repo --exclude=/vendor --exclude=/device \
  "$SRC/" "$ROOT/"

# Install the real course attachments as the only vendor/device support.
mkdir -p "$ROOT/vendor" "$ROOT/device"
rsync -a "$VENDOR_SRC/" "$ROOT/vendor/"
rsync -a "$DEVICE_SRC/" "$ROOT/device/"

echo "COPY_OK"
du -sh "$ROOT"
