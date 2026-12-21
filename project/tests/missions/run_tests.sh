#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g
  -DROUTE_CAR_HOST_TEST
  -I../../firmware/src
  -I.)

mkdir -p build

echo "[build] test_result_store"
"$CC" "${CFLAGS[@]}" test_result_store.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/result_store.c \
  -o build/test_result_store

echo "[build] test_mission"
"$CC" "${CFLAGS[@]}" test_mission.c \
  ../../firmware/src/mission/mission_types.c \
  ../../firmware/src/mission/route_store.c \
  ../../firmware/src/mission/result_store.c \
  ../../firmware/src/mission/polyline_mission.c \
  ../../firmware/src/serial/protocol_codec.c \
  host_sim.c -lm \
  -o build/test_mission

echo "[run] test_result_store"
./build/test_result_store
echo "[run] test_mission"
./build/test_mission
echo "ALL MISSION HOST TESTS PASSED"
