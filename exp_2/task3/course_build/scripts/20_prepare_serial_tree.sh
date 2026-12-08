#!/usr/bin/env bash
# Create a separate isolated tree for the task-3 USART1 serial-status build.
# The source is the already verified heapfix isolated tree; out/ is not copied.
# Existing tree ~/ohos-task3-course and the course attachments are only read.
set -euo pipefail

SRC=/home/chest/ohos-task3-course
ROOT=/home/chest/ohos-task3-serial
HEAPFIX_LINE='#define LOSCFG_SYS_HEAP_SIZE                                ((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))'

if [ ! -d "$SRC" ]; then
  echo "missing verified source tree: $SRC" >&2
  exit 2
fi
if [ -e "$ROOT" ]; then
  echo "refusing to overwrite existing serial tree: $ROOT" >&2
  exit 3
fi
if ! tr -d '\r' < "$SRC/device/soc/artery/at32f4xx/liteos_m/include/target_config.h" \
  | grep -Fqx "$HEAPFIX_LINE"; then
  echo "source tree does not contain the verified heap-boundary fix" >&2
  exit 4
fi

mkdir -p "$ROOT"
# Do not copy the shared out/ or .repo/; the serial build gets a fresh out/.
rsync -a --exclude=/out --exclude=/.repo "$SRC/" "$ROOT/"

echo "SERIAL_TREE_OK=$ROOT"
du -sh "$ROOT"
sha256sum \
  "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/target_config.h" \
  "$ROOT/device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h" \
  "$ROOT/device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c" \
  "$ROOT/vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c"
