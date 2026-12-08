#!/usr/bin/env bash
# Create the v2 tree from the v1 serial tree without copying the 6.4 GB payload.
# Unchanged files are hard-linked; the only source file changed in v2 (board.c)
# is copied to a new inode before editing, so the v1 tree is not modified.
set -euo pipefail

SRC=/home/chest/ohos-task3-serial
ROOT=/home/chest/ohos-task3-serial-v2
BOARD_C_REL=device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c
V1_BOARD_C_SHA=4167742013cc6aed519a1a7fae2672e6e6313a86e1b6b44f5c82738e5d780160

if [ ! -d "$SRC" ]; then
  echo "missing v1 serial tree: $SRC" >&2
  exit 2
fi
if [ -e "$ROOT" ]; then
  echo "refusing to overwrite existing v2 tree: $ROOT" >&2
  exit 3
fi
if [ "$(sha256sum "$SRC/$BOARD_C_REL" | cut -d' ' -f1)" != "$V1_BOARD_C_SHA" ]; then
  echo "v1 board.c hash is not the expected v1 hash" >&2
  exit 4
fi

mkdir -p "$ROOT"
rsync -a --exclude=/out --exclude=/.repo --link-dest="$SRC" "$SRC/" "$ROOT/"

# Break the hard link for the file that v2 edits, then verify independence.
cp --remove-destination "$SRC/$BOARD_C_REL" "$ROOT/$BOARD_C_REL"
if [ "$(stat -c '%i' "$SRC/$BOARD_C_REL")" = "$(stat -c '%i' "$ROOT/$BOARD_C_REL")" ]; then
  echo "board.c is still hard-linked; refusing to edit" >&2
  exit 5
fi
if [ "$(sha256sum "$ROOT/$BOARD_C_REL" | cut -d' ' -f1)" != "$V1_BOARD_C_SHA" ]; then
  echo "v2 copy of board.c does not match v1 content" >&2
  exit 6
fi

echo "SERIAL_V2_TREE_OK=$ROOT"
du -sh "$ROOT"
sha256sum "$ROOT/$BOARD_C_REL"
