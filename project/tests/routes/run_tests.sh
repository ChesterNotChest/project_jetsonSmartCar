#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
PYTHON="${PYTHON:-python3}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g
  -DROUTE_CAR_HOST_TEST
  -I../../firmware/src
  -I../missions)

mkdir -p build

echo "[build] test_geometry"
"$CC" "${CFLAGS[@]}" ../missions/test_geometry.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/route_store.c \
  ../../firmware/src/mission/result_store.c \
  ../../firmware/src/serial/protocol_codec.c \
  ../missions/host_sim.c -lm \
  -o build/test_geometry

echo "[build] test_trace_compression"
"$CC" "${CFLAGS[@]}" ../missions/test_trace_compression.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/result_store.c \
  -o build/test_trace_compression

echo "[build] test_shared_vectors (C)"
"$CC" "${CFLAGS[@]}" -I../motion/stubs test_shared_vectors.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/route_store.c \
  ../../firmware/src/mission/result_store.c \
  ../../firmware/src/mission/polyline_mission.c \
  ../../firmware/src/serial/protocol_codec.c \
  ../../firmware/src/serial/route_service.c \
  ../../firmware/src/motion/calibration.c \
  ../../firmware/src/platform/calibration_persist.c \
  ../../firmware/src/platform/flash_store.c \
  ../missions/host_sim.c -lm \
  -o build/test_shared_vectors

echo "[run] test_geometry"
./build/test_geometry
echo "[run] test_trace_compression"
./build/test_trace_compression
echo "[run] test_shared_vectors (C)"
./build/test_shared_vectors ../protocol/fixtures/integrated_vectors.json
echo "[run] test_shared_vectors.py"
"$PYTHON" ../protocol/test_shared_vectors.py
echo "ALL ROUTE/GEOMETRY/TRACE/VECTOR HOST TESTS PASSED"
