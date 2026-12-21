#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
"${CC:-gcc}" -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
    -I../../firmware/src test_flash_store.c ../../firmware/src/platform/flash_store.c \
    -o build/test_flash_store
./build/test_flash_store
"${CC:-gcc}" -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
    -I../../firmware/src -I../motion/stubs test_calibration_persist.c \
    ../../firmware/src/platform/flash_store.c \
    ../../firmware/src/platform/calibration_persist.c \
    ../../firmware/src/motion/calibration.c -o build/test_calibration_persist
./build/test_calibration_persist
