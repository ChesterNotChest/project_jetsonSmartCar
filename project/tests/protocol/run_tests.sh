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

echo "[build] test_route_service (release ROUTE_CAR_DEBUG default off)"
"$CC" "${CFLAGS[@]}" test_route_service.c "${CORE[@]}" \
  -o build/test_route_service

echo "[build] test_route_debug (ROUTE_CAR_DEBUG via ROUTE_CAR_TEST_HOOKS)"
"$CC" "${CFLAGS[@]}" -DROUTE_CAR_TEST_HOOKS test_route_debug.c "${CORE[@]}" \
  ../../firmware/src/platform/route_car_debug.c \
  -o build/test_route_debug

echo "[build] test_debug_switch mappings"
SW_CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g -I../../firmware/src)
"$CC" "${SW_CFLAGS[@]}" -DEXPECT_DEBUG=0 test_debug_switch.c \
  -o build/test_debug_switch_release
"$CC" "${SW_CFLAGS[@]}" -DROUTE_CAR_DIAGNOSTIC -DEXPECT_DEBUG=1 \
  test_debug_switch.c -o build/test_debug_switch_diagnostic
"$CC" "${SW_CFLAGS[@]}" -DROUTE_CAR_TEST_HOOKS -DEXPECT_DEBUG=1 \
  test_debug_switch.c -o build/test_debug_switch_test_hooks
"$CC" "${SW_CFLAGS[@]}" -DROUTE_CAR_DEBUG=1 -DEXPECT_DEBUG=1 \
  test_debug_switch.c -o build/test_debug_switch_explicit_on
"$CC" "${SW_CFLAGS[@]}" -DROUTE_CAR_DEBUG=0 -DROUTE_CAR_DIAGNOSTIC \
  -DEXPECT_DEBUG=0 test_debug_switch.c \
  -o build/test_debug_switch_explicit_off
"$CC" "${SW_CFLAGS[@]}" -DROUTE_CAR_DIAGNOSTIC=0 -DROUTE_CAR_TEST_HOOKS=0 \
  -DEXPECT_DEBUG=0 test_debug_switch.c \
  -o build/test_debug_switch_zero_mapping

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
echo "[run] test_route_debug"
./build/test_route_debug
echo "[run] test_debug_switch mappings"
./build/test_debug_switch_release
./build/test_debug_switch_diagnostic
./build/test_debug_switch_test_hooks
./build/test_debug_switch_explicit_on
./build/test_debug_switch_explicit_off
./build/test_debug_switch_zero_mapping
echo "[run] test_firmware_adapters"
./build/test_firmware_adapters
echo "[run] test_protocol_fixtures.py"
"$PYTHON" test_protocol_fixtures.py
echo "ALL PROTOCOL HOST TESTS PASSED"
