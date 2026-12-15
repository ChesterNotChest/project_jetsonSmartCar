#!/usr/bin/env bash
# Build and package route_car using the task8 WSL toolchain environment.
#
# Defaults:
#   ROOT=~/ohos-route-car
#   PYTHON_DIR=~/miniconda3/envs/jetson/bin
#   HC_GEN=~/ohos-tools/hc-gen
#   COMPILER=~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin
# Outputs under project/dist/firmware and project/evidence/build.
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="${ROUTE_CAR_PROJECT_ROOT:-$(cd "$SCRIPT_DIR/../.." && pwd)}"
ROOT="${ROOT:-$HOME/ohos-route-car}"

PYTHON_DIR="${PYTHON_DIR:-${ROUTE_CAR_PYTHON_DIR:-$HOME/miniconda3/envs/jetson/bin}}"
PYTHON="${PYTHON:-$PYTHON_DIR/python}"
HC_GEN="${HC_GEN:-$HOME/ohos-tools/hc-gen}"
COMPILER="${COMPILER:-$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin}"
DIST_DIR="${DIST_DIR:-$PROJECT_ROOT/dist/firmware}"
EVIDENCE_DIR="${EVIDENCE_DIR:-$PROJECT_ROOT/evidence/build}"

export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb${PYTHONPATH:+:$PYTHONPATH}"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8
export TERM=dumb
export ROUTE_CAR_PYTHON_DIR="$PYTHON_DIR"

exec "$PYTHON" "$SCRIPT_DIR/route_car_build.py" \
  --root "$ROOT" \
  --project-root "$PROJECT_ROOT" \
  --dist-dir "$DIST_DIR" \
  --evidence-dir "$EVIDENCE_DIR" \
  --python "$PYTHON" \
  --python-dir "$PYTHON_DIR" \
  --hc-gen "$HC_GEN" \
  --compiler "$COMPILER" \
  "$@"
