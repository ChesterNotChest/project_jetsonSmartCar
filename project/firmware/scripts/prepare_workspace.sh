#!/usr/bin/env bash
# Prepare the isolated route_car OpenHarmony workspace.
#
# Defaults:
#   ROOT=~/ohos-route-car  OHOS_SRC=~/ohos
#   course package=exp_2/task2/附件
#   product=firmware/product/route_car
#   src overlay=firmware/src
#   patches=firmware/patches/NNNN-*.patch
#
# Overridable through the same environment variables (or CLI flags passed to
# route_car_prepare.py): ROOT, OHOS_SRC/SRC, PKG, PRODUCT_DIR, SRC_OVERLAY,
# PATCH_DIR, REPORT, LOG.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PYTHON="${PYTHON:-python3}"

exec "$PYTHON" "$SCRIPT_DIR/route_car_prepare.py" "$@"
