#!/usr/bin/env bash
# Read-only check that the runtime heap end is derived from linker boundaries.
set -u

ROOT=/home/chest/ohos-task3-course
ELF="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104/unstripped/bin/HIHOPE-HH-SLHSP104"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
LOG=/mnt/e/project_jetsonSmartCar/exp_2/task3/logs/course_led_heapfix.end-check.log

{
  echo "=== heap end check $(date --iso-8601=seconds) ==="
  echo "=== heap functions ==="
  "$NM" -n "$ELF" | grep -E ' (OsMemSystemInit|LOS_MemInit|OsMemPoolInit)$'
  echo
  echo "=== OsMemSystemInit boundary loads/subtract ==="
  "$OBJDUMP" -d --disassemble=OsMemSystemInit "$ELF" | sed -n '1,40p'
  echo
  echo "=== LOS_MemInit disassembly (first 140 lines) ==="
  "$OBJDUMP" -d --disassemble=LOS_MemInit "$ELF" | head -140
  echo
  echo "=== forbidden 0x32000 constants in heap init paths ==="
  for fn in OsMemSystemInit LOS_MemInit; do
    echo "--- $fn"
    "$OBJDUMP" -d --disassemble="$fn" "$ELF" | grep -E '32000|204800' || true
  done
  echo
  echo "=== arithmetic ==="
  /home/chest/miniconda3/envs/jetson/bin/python - "$ELF" <<'PY'
import subprocess, sys
from pathlib import Path
elf = Path(sys.argv[1])
nm = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
syms = {}
for line in subprocess.check_output([str(nm), "-n", str(elf)], text=True).splitlines():
    f = line.split()
    if len(f) == 3:
        syms[f[2]] = int(f[0], 16)
start = syms["__heap_start"]
end = syms["__heap_end"]
size = end - start
print("__heap_start =", hex(start))
print("__heap_end   =", hex(end))
print("runtime size =", hex(size), size)
print("runtime pool end =", hex(start + size))
print("end node     = pool + size - 8 =", hex(start + size - 8))
print("within __heap_end:", start + size <= end)
print("within RAM end 0x20018000:", start + size <= 0x20018000)
print("end node writes expected at", hex(start + size - 8), "and", hex(start + size - 4))
PY
} > "$LOG" 2>&1
cat "$LOG"
