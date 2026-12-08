#!/usr/bin/env python3
"""Static checks for the two course task4 firmware images.

This script never touches hardware.  It inspects the build outputs with the
same ARM GCC 10.3 binutils used for the build.

Run inside WSL, for example:

  python3 verify_course_firmware.py \
    --build-dir ~/ohos-task4-course/out/slhsp104/course_motor \
    --product course_motor --kind motor \
    --report /mnt/e/project_jetsonSmartCar/exp_2/task4/verify_motor.json
"""
import argparse
import hashlib
import json
import struct
import subprocess
import tempfile
from pathlib import Path


COMMON_SYMBOLS = ["main", "LOS_KernelInit", "LOS_Start", "OHOS_SystemInit"]
APP_SYMBOLS = {
    "motor": [
        "MotorEntry", "MOTOR_Task", "motor_init", "Motor_Set_Pwm",
        "Motor_Stop", "Motor_Log_Config",
    ],
    "encoder": [
        "EncoderEntry", "EncoderTask", "encoder_init",
        "encoder_read_and_clear", "encoder_log_config",
        "EXINT0_IRQHandler", "EXINT2_IRQHandler", "EXINT9_5_IRQHandler",
        "EXINT15_10_IRQHandler", "motor_init", "Motor_Stop",
    ],
}
FORBIDDEN = {
    "motor": ["EncoderTask", "encoder_init", "encoder_read_and_clear",
              "LED_Task", "bsp_led_init"],
    "encoder": ["MOTOR_Task", "LED_Task", "bsp_led_init"],
}
IRQ_HANDLERS = {
    "EXINT0_IRQHandler": 6,
    "EXINT2_IRQHandler": 8,
    "EXINT9_5_IRQHandler": 23,
    "EXINT15_10_IRQHandler": 40,
}


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run(cmd):
    result = subprocess.run([str(c) for c in cmd], capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        raise RuntimeError("command failed (%d): %s\n%s\n%s" % (
            result.returncode, " ".join(str(c) for c in cmd),
            result.stdout, result.stderr))
    return result.stdout


def parse_nm(text):
    symbols = {}
    for line in text.splitlines():
        fields = line.split()
        if len(fields) != 3:
            continue
        address, kind, name = fields
        try:
            symbols[name] = {"address": int(address, 16), "type": kind}
        except ValueError:
            continue
    return symbols


def find_outputs(build, product):
    bin_path = build / "bin" / (product + ".bin")
    elf_path = build / "unstripped" / "bin" / product
    hex_path = build / "bin" / (product + ".hex")
    map_path = build / "bin" / "HIHOPE-HH-SLHSP104.map"
    if not bin_path.is_file():
        raise RuntimeError("BIN not found: " + str(bin_path))
    if not elf_path.is_file():
        raise RuntimeError("unstripped ELF not found: " + str(elf_path))
    return bin_path, elf_path, hex_path, map_path


def vector_check(elf, objcopy, symbols):
    with tempfile.TemporaryDirectory() as tmp:
        vector_file = Path(tmp) / "vectors.bin"
        run([objcopy, "-O", "binary", "--only-section=.isr_vector",
             elf, vector_file])
        data = vector_file.read_bytes()
    words = list(struct.unpack_from("<%dI" % (len(data) // 4), data))
    results = {}
    for name, irq in IRQ_HANDLERS.items():
        index = 16 + irq
        entry = words[index] if index < len(words) else None
        expected = (symbols[name]["address"] | 1) if name in symbols else None
        results[name] = {
            "irq": irq,
            "vector_index": index,
            "entry": None if entry is None else "0x%08x" % entry,
            "expected": None if expected is None else "0x%08x" % expected,
            "match": entry is not None and entry == expected,
        }
    return results, words


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--product", required=True)
    parser.add_argument("--kind", choices=["motor", "encoder"], required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--toolchain-bin", type=Path,
                        default=Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin")
    args = parser.parse_args()

    build = args.build_dir.resolve()
    toolchain = args.toolchain_bin.resolve()
    nm = toolchain / "arm-none-eabi-nm"
    objcopy = toolchain / "arm-none-eabi-objcopy"
    readelf = toolchain / "arm-none-eabi-readelf"
    size_tool = toolchain / "arm-none-eabi-size"

    bin_path, elf_path, hex_path, map_path = find_outputs(build, args.product)
    data = bin_path.read_bytes()
    symbols = parse_nm(run([nm, "-n", elf_path]))
    header = run([readelf, "-h", elf_path])
    abi = run([readelf, "-A", elf_path])
    disassembly = run([toolchain / "arm-none-eabi-objdump", "-d",
                       "--disassemble=main", elf_path])
    entry_name = "MotorEntry" if args.kind == "motor" else "EncoderEntry"
    entry_disassembly = run([toolchain / "arm-none-eabi-objdump", "-d",
                             "--disassemble=" + entry_name, elf_path])
    size_text = run([size_tool, elf_path])

    initial_stack, reset_vector = struct.unpack_from("<II", data, 0)
    stack_symbol = symbols.get("_estack")
    reset_symbol = symbols.get("Reset_Handler")
    vector_results, vector_words = vector_check(elf_path, objcopy, symbols)

    required = COMMON_SYMBOLS + APP_SYMBOLS[args.kind]
    missing = [name for name in required if name not in symbols]
    forbidden_present = [name for name in FORBIDDEN[args.kind]
                         if name in symbols]

    checks = {
        "bin_exists": bin_path.is_file(),
        "bin_nonempty_under_1000k": 0 < len(data) <= 1000 * 1024,
        "elf_is_arm": "Machine:                           ARM" in header,
        "elf_hard_float_abi": ("Tag_ABI_VFP_args: VFP registers" in abi) or
                              ("hard-float ABI" in header),
        "initial_stack_in_96k_ram": 0x20000000 < initial_stack <= 0x20018000,
        "initial_stack_8byte_aligned": initial_stack % 8 == 0,
        "initial_stack_matches_estack": (
            stack_symbol is None or initial_stack == stack_symbol["address"]),
        "reset_vector_thumb_in_image": (
            (reset_vector & 1) == 1 and
            0x08000000 <= (reset_vector & ~1) < 0x08000000 + len(data)),
        "reset_vector_matches_symbol": (
            reset_symbol is None or reset_vector == (reset_symbol["address"] | 1)),
        "common_and_app_symbols_linked": not missing,
        "forbidden_symbols_absent": not forbidden_present,
        "entry_calls_init": (
            "<motor_init>" in entry_disassembly and
            (args.kind != "encoder" or "<encoder_init>" in entry_disassembly)),
        "flash_approved_false": True,
        "hardware_tested_false": True,
    }
    if args.kind == "encoder":
        checks["four_exint_vectors_match"] = all(
            item["match"] for item in vector_results.values())
        checks["four_exint_handlers_strong"] = all(
            symbols.get(name, {}).get("type") == "T" for name in IRQ_HANDLERS)
    else:
        # The motor image must not have pulled in the encoder object, so the
        # four vector entries should still be the weak startup defaults.
        checks["exint_handlers_still_weak"] = all(
            symbols.get(name, {}).get("type") == "W" for name in IRQ_HANDLERS)

    outputs = {}
    for path in (bin_path, hex_path, elf_path, map_path):
        if path.is_file():
            outputs[path.name] = {
                "path": str(path),
                "bytes": path.stat().st_size,
                "sha256": digest(path),
            }

    report = {
        "product": args.product,
        "kind": args.kind,
        "build_dir": str(build),
        "toolchain": run([toolchain / "arm-none-eabi-gcc", "--version"]).splitlines()[0],
        "image": {
            "bytes": len(data),
            "sha256": digest(bin_path),
            "initial_stack": "0x%08x" % initial_stack,
            "reset_vector": "0x%08x" % reset_vector,
            "vector_table_words": len(vector_words),
        },
        "symbols": {
            name: symbols.get(name) for name in required
        },
        "missing_symbols": missing,
        "forbidden_symbols_present": forbidden_present,
        "exint_vectors": vector_results,
        "entry_disassembly_has_init": (
            "<motor_init>" in entry_disassembly and
            (args.kind != "encoder" or "<encoder_init>" in entry_disassembly)),
        "main_calls_system_init": "<OHOS_SystemInit>" in disassembly,
        "checks": checks,
        "outputs": outputs,
        "size": size_text.strip().splitlines(),
        "hardware_tested": False,
        "flash_approved": False,
        "notes": [
            "No flash, erase, reset, serial or hardware operation was performed.",
            "The motor/encoder pin maps are taken from the course schematic and remain hardware-unverified.",
            "The build's hard-coded HIHOPE-HH-SLHSP104.map may describe the aggregate image link; ELF symbols are authoritative here.",
        ],
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n",
                           encoding="utf-8")
    if not all(checks.values()):
        print(json.dumps({"checks": checks, "missing": missing,
                          "forbidden": forbidden_present}, indent=2))
        return 1
    print("%s: all static checks passed" % args.product)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
