#!/usr/bin/env bash
set -euo pipefail

ROOT=/home/chest/ohos-task4-serial
EXP=/mnt/e/project_jetsonSmartCar/exp_2/task4
RUN="$EXP/runfix"
OUT="$RUN/evidence"
mkdir -p "$OUT" "$RUN/logs" \
         "$EXP/artifacts/course_motor_run" \
         "$EXP/artifacts/course_encoder_run"

export PATH="$HOME/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin:$PATH"

for spec in course_motor:motor course_encoder:encoder; do
  product="${spec%%:*}"
  kind="${spec##*:}"
  build="$ROOT/out/slhsp104/$product"
  elf="$build/unstripped/bin/$product"
  bin="$build/bin/$product.bin"

  arm-none-eabi-objdump -d --disassemble=motor_verify_timer "$elf" \
    > "$OUT/motor_verify_timer.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=motor_tmr_init "$elf" \
    > "$OUT/motor_tmr_init.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=motor_init "$elf" \
    > "$OUT/motor_init.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=uart_print_init "$elf" \
    > "$OUT/uart_print_init.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=fputc "$elf" \
    > "$OUT/fputc.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=OsMemSystemInit "$elf" \
    > "$OUT/heap.$kind.disasm.txt"
  arm-none-eabi-objdump -d --disassemble=main "$elf" \
    > "$OUT/main.$kind.disasm.txt"
  arm-none-eabi-nm -n "$elf" > "$OUT/symbols.$kind.txt"
  arm-none-eabi-size "$elf" > "$OUT/size.$kind.txt"
  strings -a "$bin" > "$OUT/strings.$kind.txt"
done

OLD="$EXP/artifacts/course_motor_serial/course_motor_serial.elf"
arm-none-eabi-objdump -d --disassemble=motor_verify_timer "$OLD" \
  > "$OUT/old_motor_verify_timer.disasm.txt"
arm-none-eabi-objdump -d --disassemble=motor_tmr_init "$OLD" \
  > "$OUT/old_motor_tmr_init.disasm.txt"
arm-none-eabi-nm -n "$OLD" > "$OUT/old_symbols.txt"

for spec in course_motor:motor course_encoder:encoder; do
  product="${spec%%:*}"
  build="$ROOT/out/slhsp104/$product"
  dst_bin="$EXP/firmware/${product}_run.bin"
  if [ -e "$dst_bin" ]; then
    echo "refusing to overwrite: $dst_bin" >&2
    exit 1
  fi
  cp "$build/bin/$product.bin" "$dst_bin"
  cp "$build/bin/$product.bin" "$EXP/artifacts/${product}_run/${product}_run.bin"
  cp "$build/bin/$product.hex" "$EXP/artifacts/${product}_run/${product}_run.hex"
  cp "$build/unstripped/bin/$product" "$EXP/artifacts/${product}_run/${product}_run.elf"
  cp "$build/bin/HIHOPE-HH-SLHSP104.map" \
     "$EXP/artifacts/${product}_run/${product}_run.map"
  cp "$OUT/size.${spec##*:}.txt" \
     "$EXP/artifacts/${product}_run/${product}_run.size.txt"
  cp "$OUT/symbols.${spec##*:}.txt" \
     "$EXP/artifacts/${product}_run/${product}_run.symbols.txt"
done

echo COLLECT_RUN_DONE
