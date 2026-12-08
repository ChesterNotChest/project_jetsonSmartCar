#!/usr/bin/env bash
# Remove only this task's four product output directories, for a clean rebuild.
# It never removes out/slhsp104 itself or another agent's product directory.
set -euo pipefail

ROOT="${ROOT:-$HOME/ohos-task6-course}"
PRODUCTS=(course_light course_gas course_bme280 course_pm25)

if [ ! -d "$ROOT/out/slhsp104" ]; then
  echo "no out/slhsp104 in $ROOT; nothing to clean"
  exit 0
fi

for p in "${PRODUCTS[@]}"; do
  d="$ROOT/out/slhsp104/$p"
  case "$d" in
    "$ROOT"/out/slhsp104/course_*) ;;
    *) echo "refusing unexpected path: $d" >&2; exit 2 ;;
  esac
  if [ -d "$d" ]; then
    echo "removing $d ($(du -sh "$d" | cut -f1))"
    rm -rf -- "$d"
  else
    echo "not present: $d"
  fi
done
echo "TASK6_OUTPUTS_CLEANED"
