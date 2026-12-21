#!/usr/bin/env bash
# Build the isolated ROUTE_CAR_TEST_HOOKS diagnostic route_car image.
#
# Defaults match build_route_car.sh except outputs are isolated:
#   DIST_DIR=project/dist/diagnostic
#   EVIDENCE_DIR=project/evidence/build/diagnostic
#   ROOT=~/ohos-route-car
#   PYTHON_DIR=~/miniconda3/envs/jetson/bin
#   HC_GEN=~/ohos-tools/hc-gen
#   COMPILER=~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin
#
# The installed GN target cflags are temporarily extended with
# -DROUTE_CAR_TEST_HOOKS and restored byte-for-byte before verification and
# publishing.  The release dist/firmware tree is never modified.
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_ROOT="${ROUTE_CAR_PROJECT_ROOT:-$(cd "$SCRIPT_DIR/../.." && pwd)}"
ROOT="${ROOT:-$HOME/ohos-route-car}"

PYTHON_DIR="${PYTHON_DIR:-${ROUTE_CAR_PYTHON_DIR:-$HOME/miniconda3/envs/jetson/bin}}"
PYTHON="${PYTHON:-$PYTHON_DIR/python}"
HC_GEN="${HC_GEN:-$HOME/ohos-tools/hc-gen}"
COMPILER="${COMPILER:-$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin}"
DIST_DIR="${DIST_DIR:-$PROJECT_ROOT/dist/diagnostic}"
EVIDENCE_DIR="${EVIDENCE_DIR:-$PROJECT_ROOT/evidence/build/diagnostic}"

export PATH="$PYTHON_DIR:$HC_GEN:$COMPILER:$PATH"
export PYTHONPATH="$ROOT/build:$ROOT/build/hb${PYTHONPATH:+:$PYTHONPATH}"
export CCACHE_DISABLE=1
export LC_ALL=C.UTF-8
export TERM=dumb
export ROUTE_CAR_PYTHON_DIR="$PYTHON_DIR"

exec "$PYTHON" "$SCRIPT_DIR/build_diagnostic.py" \
  --root "$ROOT" \
  --project-root "$PROJECT_ROOT" \
  --dist-dir "$DIST_DIR" \
  --evidence-dir "$EVIDENCE_DIR" \
  --python "$PYTHON" \
  --python-dir "$PYTHON_DIR" \
  --hc-gen "$HC_GEN" \
  --compiler "$COMPILER" \
  --diagnostic \
  "$@"
