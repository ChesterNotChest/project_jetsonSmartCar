#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
PYTHON="${PYTHON:-python3}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g
  -DROUTE_CAR_HOST_TEST
  -I../../firmware/src
  -I../missions)
CORE=(
  ../../firmware/src/mission/mission_types.c
  ../../firmware/src/mission/route_store.c
  ../../firmware/src/mission/result_store.c
  ../../firmware/src/mission/polyline_mission.c
  ../../firmware/src/serial/protocol_codec.c
  ../../firmware/src/serial/route_service.c
  ../missions/host_sim.c
  -lm
)

mkdir -p build

echo "[build] test_protocol_codec"
"$CC" "${CFLAGS[@]}" test_protocol_codec.c \
  ../../firmware/src/serial/protocol_codec.c -o build/test_protocol_codec

echo "[build] test_route_service"
"$CC" "${CFLAGS[@]}" test_route_service.c "${CORE[@]}" \
  -o build/test_route_service

echo "[build] test_firmware_adapters (non-host firmware branch)"
FW_CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g
  -Istubs -I../foundation/stubs
  -I../../firmware/src
  -I../../firmware/src/serial)
"$CC" "${FW_CFLAGS[@]}" test_firmware_adapters.c \
  ../../firmware/src/serial/protocol_port.c \
  ../../firmware/src/mission/mission_hal.c \
  -o build/test_firmware_adapters

echo "[run] test_protocol_codec"
./build/test_protocol_codec
echo "[run] test_route_service"
./build/test_route_service
echo "[run] test_firmware_adapters"
./build/test_firmware_adapters
echo "[run] test_protocol_fixtures.py"
"$PYTHON" test_protocol_fixtures.py
echo "ALL PROTOCOL HOST TESTS PASSED"
