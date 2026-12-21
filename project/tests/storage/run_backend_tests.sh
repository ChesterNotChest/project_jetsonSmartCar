#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
flags=(-std=c11 -Wall -Wextra -Werror -O1 -g -fno-pie -no-pie -Istubs -I../../firmware/src)
sources=(test_flash_backend.c ../../firmware/src/platform/flash_store_at32.c)
"${CC:-gcc}" "${flags[@]}" "${sources[@]}" \
  -Wl,--defsym=__calibration_start=0x0803F000 -Wl,--defsym=__calibration_end=0x08040000 \
  -o build/test_flash_backend
./build/test_flash_backend
"${CC:-gcc}" "${flags[@]}" -DBAD_LAYOUT "${sources[@]}" \
  -Wl,--defsym=__calibration_start=0x0803E000 -Wl,--defsym=__calibration_end=0x08040000 \
  -o build/test_flash_backend_bad_layout
./build/test_flash_backend_bad_layout
