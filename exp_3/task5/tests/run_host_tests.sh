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
"$out/test_gps" > "$out/gps.log"
cat "$out/gps.log"
python3 - "$out/gps.log" <<'PY'
from pathlib import Path
import sys

log = Path(sys.argv[1]).read_text()
for marker in ("[GPS RX]", "[GPS PROBE]", "first_bytes=", "PE7_level=", "not usefull", "********"):
    assert marker not in log, marker
assert "$GNRMC,,V,,,,,,,,,,N*4D\n[GPS] status=V\nSave_Data.UTCTime = waiting\n[PASS]" in log
assert "[GPS] status=V\nSave_Data.UTCTime = 123520\n[PASS]" in log
assert ("[GPS] status=A\nSave_Data.UTCTime = 123519\n"
        "Save_Data.latitude = 4807.038  Save_Data.N_S = N\n"
        "Save_Data.longitude = 01131.000  Save_Data.E_W = E\n") in log
assert ("$GNGGA,,,,,,0,00,99.99,,,,,,*56\n"
        "$GNGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99*2E\n"
        "$GPGSV,1,1,00*79\n"
        "$GNRMC,,V,,,,,,,,,,N*4D\n[GPS] status=V\nSave_Data.UTCTime = waiting\n"
        "$GNRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*74\n"
        "[GPS] status=A\n") in log
print("[PASS] GPS report output for A/V frames")
PY

$CC $CFLAGS -I"$root" -c "$root/main.c" -o "$out/tem_hum_main.o"
$CC $CFLAGS -I"$gps" -c "$gps/main.c" -o "$out/gps_main.o"

$CC $CFLAGS "$tests/test_i2c_polling.c" -o "$out/test_i2c_polling"
"$out/test_i2c_polling"

python3 "$tests/test_console.py"
echo "HOST TESTS PASSED"
