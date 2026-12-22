#!/bin/sh
set -eu

tests=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$tests/../tem_hum" && pwd)
stubs="$tests/stubs"
out="$tests/build"
mkdir -p "$out"

CC=${CC:-gcc}
CFLAGS="-std=c11 -Wall -Wextra -Werror=implicit-function-declaration -Werror=incompatible-pointer-types -Werror=return-type -I$stubs"

$CC $CFLAGS -I"$root" "$tests/test_tem_hum.c" "$root/tem_hum.c" -o "$out/test_tem_hum"
"$out/test_tem_hum"

gps="$root/task7/uart7_gps"
$CC $CFLAGS -I"$gps" "$tests/test_gps.c" "$gps/uart7_gps.c" -o "$out/test_gps"
"$out/test_gps"

$CC $CFLAGS -I"$root" -c "$root/main.c" -o "$out/tem_hum_main.o"
$CC $CFLAGS -I"$gps" -c "$gps/main.c" -o "$out/gps_main.o"

$CC $CFLAGS "$tests/test_i2c_polling.c" -o "$out/test_i2c_polling"
"$out/test_i2c_polling"

python3 "$tests/test_console.py"
echo "HOST TESTS PASSED"
