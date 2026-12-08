#!/usr/bin/env bash
# Read-only audit of the course target_config heap size versus the linker layout.
# Does not modify the course attachments or the firmware.
set -u

ROOT=/home/chest/ohos-task3-course
OUT="$ROOT/out/slhsp104/HIHOPE-HH-SLHSP104"
ELF="${1:-/mnt/e/project_jetsonSmartCar/exp_2/task3/firmware/course_led.elf}"
LOG=/mnt/e/project_jetsonSmartCar/exp_2/task3/logs/course_led.memory-audit.log
TARGET="$ROOT/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
LD="$ROOT/device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld"
NM="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
OBJDUMP="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-objdump"
READELF="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-readelf"

mkdir -p "$(dirname "$LOG")"
{
  echo "=== course LED memory audit $(date --iso-8601=seconds) ==="
  echo "target_config: $TARGET"
  echo "linker_script: $LD"
  echo "elf: $ELF"
  echo

  echo "=== target_config.h heap/stack configuration (with line numbers) ==="
  nl -ba "$TARGET" | sed -n '44,118p'
  echo

  echo "=== linker script RAM and heap/stack symbols (with line numbers) ==="
  nl -ba "$LD" | sed -n '24,36p;196,216p'
  echo

  echo "=== actual link-time symbol values ==="
  "$NM" -n "$ELF" | grep -E ' (__heap_start|__heap_end|__heap_lenth|__stack_limit|__stack_end|_estack|_end|end|_sstack|_Min_Heap_Size|_Min_Stack_Size)$' || true
  echo

  echo "=== OsMemSystemInit source context ==="
  grep -RIn -C 12 'OsMemSystemInit' "$ROOT/kernel/liteos_m" 2>/dev/null | head -160 || true
  echo

  echo "=== LOSCFG_SYS_HEAP_SIZE / LOSCFG_SYS_HEAP_ADDR uses ==="
  grep -RIn -C 8 'LOSCFG_SYS_HEAP_SIZE\|LOSCFG_SYS_HEAP_ADDR' "$ROOT/kernel/liteos_m" 2>/dev/null | head -200 || true
  echo

  echo "=== generated config.h heap settings ==="
  grep -nE 'LOSCFG_SYS_(EXTERNAL_HEAP|HEAP_ADDR|HEAP_SIZE)' "$OUT/config.h" 2>/dev/null || true
  echo

  echo "=== LOS_MemInit / OsMemPoolInit source context ==="
  grep -RIn -C 20 'LOS_MemInit\|OsMemPoolInit' "$ROOT/kernel/liteos_m/kernel/src/los_memory.c" 2>/dev/null | head -220 || true
  echo

  echo "=== OsMemSystemInit disassembly ==="
  "$OBJDUMP" -d --disassemble=OsMemSystemInit "$ELF" 2>/dev/null || true
  echo

  echo "=== LOS_KernelInit disassembly (heap-init call site) ==="
  "$OBJDUMP" -d --disassemble=LOS_KernelInit "$ELF" 2>/dev/null || true
  echo

  echo "=== LOS_MemInit disassembly (first 120 lines) ==="
  "$OBJDUMP" -d --disassemble=LOS_MemInit "$ELF" 2>/dev/null | head -120 || true
  echo

  echo "=== symbol lookup for heap functions ==="
  "$NM" -n "$ELF" | grep -E ' (OsMemSystemInit|LOS_MemInit|LOS_KernelInit|OsMemPoolInit)$' || true
  echo

  echo "=== arithmetic ==="
  /home/chest/miniconda3/envs/jetson/bin/python - "$ELF" <<'PY'
import subprocess, sys
from pathlib import Path
elf = Path(sys.argv[1])
nm = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"
out = subprocess.check_output([str(nm), "-n", str(elf)], text=True)
syms = {}
for line in out.splitlines():
    f = line.split()
    if len(f) == 3:
        syms[f[2]] = int(f[0], 16)
heap_start = syms.get("__heap_start")
heap_end = syms.get("__heap_end")
stack_limit = syms.get("__stack_limit")
stack_end = syms.get("__stack_end")
estack = syms.get("_estack")
print("__heap_start =", hex(heap_start) if heap_start is not None else None)
print("__heap_end   =", hex(heap_end) if heap_end is not None else None)
print("__stack_limit=", hex(stack_limit) if stack_limit is not None else None)
print("__stack_end  =", hex(stack_end) if stack_end is not None else None)
print("_estack      =", hex(estack) if estack is not None else None)
if heap_start is not None:
    configured = 200 * 1024
    declared_end = heap_start + configured
    print("configured_heap_size =", configured, hex(configured))
    print("declared_heap_end    =", hex(declared_end))
    print("ram_end              =", hex(0x20018000))
    print("allowed_heap_bytes   =", (heap_end - heap_start) if heap_end is not None else None)
    print("declared_minus_allowed=", declared_end - heap_end if heap_end is not None else None)
    print("declared_minus_ram_end=", declared_end - 0x20018000)
    print("declared_minus_stack_limit=", declared_end - stack_limit if stack_limit is not None else None)
    print("stack_region_bytes   =", (stack_end - stack_limit) if stack_end is not None and stack_limit is not None else None)
PY
} > "$LOG" 2>&1
cat "$LOG"
