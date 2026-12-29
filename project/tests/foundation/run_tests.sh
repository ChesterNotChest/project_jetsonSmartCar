#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"

CC="${CC:-gcc}"
CFLAGS=(-std=c11 -Wall -Wextra -Werror -O1 -g -fno-pie -no-pie
  -Istubs
  -I../../firmware/src
  -I../../firmware/src/app
  -I../../firmware/src/platform
  -I../../firmware/src/serial)
GOOD_DEFS=(-Wl,--defsym=__heap_start=0x20002000
  -Wl,--defsym=__heap_end=0x20010000
  -Wl,--defsym=__stack_limit=0x20016000
  -Wl,--defsym=__stack_end=0x20018000)
BAD_DEFS=(-Wl,--defsym=__heap_start=0x20002000
  -Wl,--defsym=__heap_end=0x20017000
  -Wl,--defsym=__stack_limit=0x20016000
  -Wl,--defsym=__stack_end=0x20018000)

mkdir -p build

echo "[build] test_uart_port"
"$CC" "${CFLAGS[@]}" test_uart_port.c ../../firmware/src/serial/uart1_port.c \
  stubs/stubs.c "${GOOD_DEFS[@]}" -o build/test_uart_port

echo "[build] test_resources"
"$CC" "${CFLAGS[@]}" test_resources.c \
  ../../firmware/src/platform/board_init.c \
  ../../firmware/src/platform/route_car_debug.c \
  ../../firmware/src/platform/route_car_resources.c \
  ../../firmware/src/platform/route_car_hooks.c \
  ../../firmware/src/serial/uart1_port.c \
  stubs/stubs.c "${GOOD_DEFS[@]}" -o build/test_resources

echo "[build] test_startup"
"$CC" "${CFLAGS[@]}" test_startup.c \
  ../../firmware/src/app/route_car_main.c \
  ../../firmware/src/platform/board_init.c \
  ../../firmware/src/platform/route_car_debug.c \
  ../../firmware/src/platform/route_car_resources.c \
  ../../firmware/src/platform/route_car_hooks.c \
  ../../firmware/src/serial/uart1_port.c \
  stubs/stubs.c "${GOOD_DEFS[@]}" -o build/test_startup

echo "[build] test_heap_link"
"$CC" "${CFLAGS[@]}" test_heap_link.c \
  ../../firmware/src/app/route_car_main.c \
  ../../firmware/src/platform/board_init.c \
  ../../firmware/src/platform/route_car_debug.c \
  ../../firmware/src/platform/route_car_resources.c \
  ../../firmware/src/platform/route_car_hooks.c \
  ../../firmware/src/serial/uart1_port.c \
  stubs/stubs.c "${BAD_DEFS[@]}" -o build/test_heap_link

echo "[build] test_debug_boot (ROUTE_CAR_DEBUG via ROUTE_CAR_TEST_HOOKS)"
"$CC" "${CFLAGS[@]}" -DROUTE_CAR_TEST_HOOKS test_debug_boot.c \
  ../../firmware/src/app/route_car_main.c \
  ../../firmware/src/platform/board_init.c \
  ../../firmware/src/platform/route_car_debug.c \
  ../../firmware/src/platform/route_car_resources.c \
  ../../firmware/src/platform/route_car_hooks.c \
  ../../firmware/src/serial/uart1_port.c \
  stubs/stubs.c "${GOOD_DEFS[@]}" -o build/test_debug_boot

echo "[run] test_uart_port"
./build/test_uart_port
echo "[run] test_resources"
./build/test_resources
echo "[run] test_startup"
./build/test_startup
echo "[run] test_heap_link"
./build/test_heap_link
echo "[run] test_debug_boot"
./build/test_debug_boot
echo "ALL FOUNDATION HOST TESTS PASSED"
