#!/usr/bin/env bash
# Create the independent Task 8 OpenHarmony tree.
#
# The existing ~/ohos tree is read-only input.  The course attachments are the
# only vendor/device support installed here, and all generated files stay under
# ~/ohos-task8-course.  Existing trees are never overwritten.
set -euo pipefail

ROOT=/home/chest/ohos-task8-course
SRC=/home/chest/ohos
DELIV=/mnt/e/project_jetsonSmartCar/exp_3/task8
VENDOR_SRC="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/vendor"
DEVICE_SRC="/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/device"
PATCH_DIR="$DELIV/course_build/patches"
DEMO_SRC="$DELIV/src/vendor/hihope/HIHOPE-HH-SLHSP104"

mkdir -p "$DELIV/logs"
LOG="$DELIV/logs/01_prepare_tree.log"
exec > >(tee "$LOG") 2>&1

echo "=== Task 8 isolated tree preparation ==="
date --iso-8601=seconds
echo "root=$ROOT"
echo "base=$SRC"
echo "vendor_src=$VENDOR_SRC"
echo "device_src=$DEVICE_SRC"

if [ -e "$ROOT" ]; then
  echo "Refusing to overwrite existing tree: $ROOT" >&2
  exit 3
fi
if [ ! -d "$SRC" ]; then
  echo "Missing base source tree: $SRC" >&2
  exit 4
fi
if [ ! -d "$VENDOR_SRC" ] || [ ! -d "$DEVICE_SRC" ]; then
  echo "Missing course vendor/device attachments" >&2
  exit 5
fi

echo "=== base copy (excluding out/.repo/vendor/device) ==="
mkdir -p "$ROOT"
time rsync -a \
  --exclude=/out --exclude=/.repo --exclude=/vendor --exclude=/device \
  "$SRC/" "$ROOT/"

echo "=== install course vendor/device ==="
mkdir -p "$ROOT/vendor" "$ROOT/device"
rsync -a "$VENDOR_SRC/" "$ROOT/vendor/"
rsync -a "$DEVICE_SRC/" "$ROOT/device/"

echo "vendor_files=$(find "$ROOT/vendor" -type f | wc -l)"
echo "device_files=$(find "$ROOT/device" -type f | wc -l)"

echo "=== verify pristine course file hashes ==="
cd "$ROOT"
sha256sum -c <<'HASHES'
a4e5e193bf2cad8b10ba3a8194c268c9b6300253db43d7b1e1709b467408ad0c  device/soc/artery/at32f4xx/liteos_m/include/target_config.h
554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5  device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948  device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c
9567b6b94e5f9ccbe4158542302fafe40490ca1f147f265b74cd79a971f3e7bc  vendor/hihope/HIHOPE-HH-SLHSP104/BUILD.gn
f07361d7cdff0efa304a106ef93ef3ed1d4c2bb024db6beb0180169036720a97  vendor/hihope/HIHOPE-HH-SLHSP104/demo/BUILD.gn
16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1  vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c
HASHES

echo "=== apply patches with patch --binary ==="
patch -p1 --binary --no-backup-if-mismatch \
  < "$PATCH_DIR/0001-heap-size-from-linker.patch"
patch -p1 --binary --no-backup-if-mismatch \
  < "$PATCH_DIR/0002-usart1-pa9-pa10-serial.patch"
patch -p1 --binary --no-backup-if-mismatch \
  < "$PATCH_DIR/0003-usart1-tx-only-rx.patch"

# The shared 0002 patch also carries LED-demo logging changes.  Task 8 does not
# link led_demo, so restore the pristine course file and keep the vendor source
# tree free of unrelated edits.
LED_MAIN_REL="vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c"
cp "$VENDOR_SRC/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c" \
  "$ROOT/$LED_MAIN_REL"
echo "restored_unused_led_demo=$LED_MAIN_REL"

echo "=== install Task 8 demo sources ==="
rsync -a "$DEMO_SRC/demo/" "$ROOT/vendor/hihope/HIHOPE-HH-SLHSP104/demo/"
cp "$DEMO_SRC/BUILD.gn" "$ROOT/vendor/hihope/HIHOPE-HH-SLHSP104/BUILD.gn"

echo "=== verify patched hashes ==="
sha256sum -c <<'HASHES'
3de5c9765b079c838d699e962dd3fc355f7632067fd4231b2dedf085f24baa3a  device/soc/artery/at32f4xx/liteos_m/include/target_config.h
357baf7079da69907100d9c9afe744d25b6a05cc5f00856b7952f66c2c0d14a1  device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
3efd468e70ef3b1183b6becf1bcbe00df995c84abeb49737b546d05499294318  device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c
1bb1a370a928ad00807a52a0c501aaaa3afa1cbd0cbdf89a76c5c93e128061b5  vendor/hihope/HIHOPE-HH-SLHSP104/BUILD.gn
9f639ff374e767e9e5877e25d293c7d267cd07e62ead2fcb1c8617899f8e5513  vendor/hihope/HIHOPE-HH-SLHSP104/demo/BUILD.gn
16f9f7200b63229255e03678308e8854c05294b32c4dea9385b002210cef57f1  vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c
HASHES

echo "=== boundary checks ==="
grep -n 'LOSCFG_SYS_HEAP_SIZE' \
  device/soc/artery/at32f4xx/liteos_m/include/target_config.h
grep -nE 'PRINT_UART|USART2_RECV_CALLBACK' \
  device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h
grep -nE 'Usart1_send_byte|usart_receiver_enable|PRINT_UART_TX_PIN|usart_init' \
  device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c

echo "=== demo targets ==="
ls -1 vendor/hihope/HIHOPE-HH-SLHSP104/demo
grep -n 'task8_' vendor/hihope/HIHOPE-HH-SLHSP104/demo/BUILD.gn
grep -n 'task8_demo' vendor/hihope/HIHOPE-HH-SLHSP104/BUILD.gn

echo "PREPARE_OK"
du -sh "$ROOT"
