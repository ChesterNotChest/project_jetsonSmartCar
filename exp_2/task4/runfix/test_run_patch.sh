#!/usr/bin/env bash
set -euo pipefail
ROOT=/home/chest/ohos-task4-serial
PATCH=/mnt/e/project_jetsonSmartCar/exp_2/task4/runfix/motor_oen_fix.patch
TEST=/tmp/run_patch_test
rm -rf "$TEST"
mkdir -p "$TEST/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor"
cp "$ROOT/runfix/orig/motor.c" \
   "$TEST/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c"
cd "$TEST"
patch -p1 --dry-run < "$PATCH"
patch -p1 < "$PATCH"
sha256sum vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c
echo "--- isolated tree ---"
sha256sum "$ROOT/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c"
