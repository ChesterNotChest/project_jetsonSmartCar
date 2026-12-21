#!/usr/bin/env bash
# Build the stdio C harness from the real firmware sources, then run the
# Python SerialClient <-> C process-pipe integration suite.
#
# Usage:
#   bash run_tests.sh            # supported-path interop suite (must pass)
#   bash run_tests.sh --defects  # contract defect probes (fail until fixed)
#   bash run_tests.sh --all      # both; exits non-zero if defects remain
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
mkdir -p build

"$CC" -std=c11 -Wall -Wextra -Werror -O1 -g -DROUTE_CAR_HOST_TEST \
  -Istubs -I../foundation/stubs \
  -I../../firmware/src -I../../firmware/src/serial \
  -I../../firmware/src/platform -I../../firmware/src/motion \
  -I../../firmware/src/mission -I../../firmware/src/sampling \
  pipe_mcu.c \
  ../../firmware/src/serial/protocol_codec.c \
  ../../firmware/src/serial/protocol_port.c \
  ../../firmware/src/serial/route_service.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/route_store.c \
  ../../firmware/src/mission/result_store.c \
  ../../firmware/src/mission/polyline_mission.c \
  ../../firmware/src/motion/calibration.c \
  ../../firmware/src/platform/flash_store.c \
  ../../firmware/src/platform/calibration_persist.c \
  -lm -o build_pipe_mcu

MODE="${1:-interop}"
case "$MODE" in
  interop)
    python3 -m unittest -v test_interop
    ;;
  --defects|defects)
    python3 -m unittest -v test_contract_defects
    ;;
  --all|all)
    python3 -m unittest -v test_interop
    python3 -m unittest -v test_contract_defects
    ;;
  *)
    echo "usage: $0 [interop|--defects|--all]" >&2
    exit 2
    ;;
esac
