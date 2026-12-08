#!/usr/bin/env bash
#
# Prepare an isolated task4 build workspace from the real course package.
#
# The original ~/ohos tree is only read.  The script refuses to use it as the
# workspace.  If the workspace already exists, only the course package and the
# task4 source overlay are refreshed; a full copy is made only on first use.
#
# Usage (WSL):
#   bash prepare_workspace.sh
#   OHOS_SRC=$HOME/ohos WS=$HOME/ohos-task4-course bash prepare_workspace.sh
#
set -euo pipefail

OHOS_SRC="${OHOS_SRC:-$HOME/ohos}"
WS="${WS:-$HOME/ohos-task4-course}"
PKG="${PKG:-/mnt/e/project_jetsonSmartCar/exp_2/task2/附件}"
SRC="${SRC:-/mnt/e/project_jetsonSmartCar/exp_2/task4/src-course}"

if [ ! -d "$OHOS_SRC" ]; then
    echo "ERROR: source OpenHarmony tree not found: $OHOS_SRC" >&2
    exit 1
fi
if [ ! -d "$PKG/device" ] || [ ! -d "$PKG/vendor" ]; then
    echo "ERROR: course package device/vendor not found: $PKG" >&2
    exit 1
fi
if [ ! -d "$SRC/device" ] || [ ! -d "$SRC/vendor" ]; then
    echo "ERROR: task4 source overlay not found: $SRC" >&2
    exit 1
fi
if ! command -v rsync >/dev/null 2>&1; then
    echo "ERROR: rsync is required" >&2
    exit 1
fi

WS_REAL="$(realpath -m "$WS")"
OHOS_REAL="$(realpath -m "$OHOS_SRC")"
if [ "$WS_REAL" = "$OHOS_REAL" ]; then
    echo "ERROR: refusing to use the user's original tree as workspace" >&2
    exit 1
fi
case "$WS_REAL/" in
    "$OHOS_REAL/"*)
        echo "ERROR: workspace must not be inside the original tree: $WS" >&2
        exit 1
        ;;
esac

if [ ! -d "$WS" ]; then
    echo "creating isolated workspace: $WS"
    mkdir -p "$WS"
    rsync -a --exclude=.repo --exclude=.git --exclude=out \
        "$OHOS_SRC/" "$WS/"
fi

echo "overlaying real course package: $PKG"
rsync -a "$PKG/device/" "$WS/device/"
rsync -a "$PKG/vendor/" "$WS/vendor/"

echo "overlaying task4 source: $SRC"
rsync -a "$SRC/" "$WS/"

echo "workspace ready: $WS"
du -sh "$WS"
