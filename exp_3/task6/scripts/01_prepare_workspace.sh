#!/usr/bin/env bash
# Prepare the isolated task-6 OpenHarmony workspace.
#
# - Copies the user's ~/ohos tree only when the workspace does not exist.
# - Never writes to ~/ohos itself.
# - Installs the real course vendor/device package from exp_2/task2/附件.
# - Overlays the task-6 source tree from exp_3/task6/src-course.
#
# Usage:
#   bash 01_prepare_workspace.sh
#   ROOT=$HOME/ohos-task6-course bash 01_prepare_workspace.sh
set -euo pipefail

ROOT="${ROOT:-$HOME/ohos-task6-course}"
SRC="${OHOS_SRC:-$HOME/ohos}"
PKG="${PKG:-/mnt/e/project_jetsonSmartCar/exp_2/task2/附件}"
OVERLAY="${OVERLAY:-/mnt/e/project_jetsonSmartCar/exp_3/task6/src-course}"
LOG="${LOG:-/mnt/e/project_jetsonSmartCar/exp_3/task6/logs/01_prepare_workspace.log}"
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FIX_SCRIPT="$SCRIPT_DIR/02_apply_platform_fixes.py"

mkdir -p "$(dirname "$LOG")"

if [ ! -d "$SRC" ]; then
  echo "ERROR: OpenHarmony source tree not found: $SRC" | tee -a "$LOG" >&2
  exit 2
fi
if [ ! -d "$PKG/vendor" ] || [ ! -d "$PKG/device" ]; then
  echo "ERROR: course package vendor/device not found: $PKG" | tee -a "$LOG" >&2
  exit 3
fi
if [ ! -d "$OVERLAY" ]; then
  echo "ERROR: task-6 source overlay not found: $OVERLAY" | tee -a "$LOG" >&2
  exit 4
fi

ROOT_REAL="$(realpath -m "$ROOT")"
SRC_REAL="$(realpath -m "$SRC")"
if [ "$ROOT_REAL" = "$SRC_REAL" ]; then
  echo "ERROR: refusing to use ~/ohos as the workspace" | tee -a "$LOG" >&2
  exit 5
fi
case "$ROOT_REAL/" in
  "$SRC_REAL/"*)
    echo "ERROR: workspace must not be inside ~/ohos: $ROOT" | tee -a "$LOG" >&2
    exit 6
    ;;
esac

{
  echo "=== task6 workspace preparation ==="
  date --iso-8601=seconds
  echo "root=$ROOT"
  echo "src=$SRC"
  echo "pkg=$PKG"
  echo "overlay=$OVERLAY"
} >> "$LOG"

if [ ! -d "$ROOT" ]; then
  echo "creating isolated workspace (full copy, no out/.repo/.git/vendor/device)" | tee -a "$LOG"
  mkdir -p "$ROOT"
  rsync -a \
    --exclude=/out --exclude=/.repo --exclude=/.git \
    --exclude=/vendor --exclude=/device \
    "$SRC/" "$ROOT/" 2>&1 | tee -a "$LOG"
else
  echo "workspace already exists; refreshing course package and overlay only" | tee -a "$LOG"
fi

echo "installing course vendor/device from attachments" | tee -a "$LOG"
rsync -a "$PKG/vendor/" "$ROOT/vendor/" 2>&1 | tee -a "$LOG"
rsync -a "$PKG/device/" "$ROOT/device/" 2>&1 | tee -a "$LOG"

echo "installing task6 source overlay" | tee -a "$LOG"
rsync -a "$OVERLAY/" "$ROOT/" 2>&1 | tee -a "$LOG"

# The course package install above intentionally restores the original
# device/ files.  Re-apply the two verified fixes every time so a rebuilt tree
# can never silently fall back to the fixed-200KiB heap or the USART2 console.
if [ ! -f "$FIX_SCRIPT" ]; then
  echo "ERROR: platform fix script not found: $FIX_SCRIPT" | tee -a "$LOG" >&2
  exit 7
fi
echo "applying platform fixes (heap + USART1 log)" | tee -a "$LOG"
python3 "$FIX_SCRIPT" --root "$ROOT" \
  --log "$(dirname "$LOG")/02_platform_fixes.log" 2>&1 | tee -a "$LOG"

echo "PREPARE_OK=$ROOT" | tee -a "$LOG"
du -sh "$ROOT" | tee -a "$LOG"
