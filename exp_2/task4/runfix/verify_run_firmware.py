#!/usr/bin/env python3
"""Static verification for the TMR2/4/9 OEN-gate fix build.

Checks that the new images:
  * keep MotorEntry/MOTOR_Task and EncoderEntry/EncoderTask linked and registered;
  * do NOT read TMRx->brk_bit.oen (+0x44) or call tmr_output_enable();
  * verify PR/DIV/TMREN and the real CCTRL CxEN bits instead;
  * retain the USART1 PA9/PA10 polled log path and the heap fix;
  * leave motor/encoder control functions instruction-identical;
  * do not alter any pre-existing firmware BIN.

No hardware/serial/flash operation is performed.
"""
import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path("/home/chest/ohos-task4-serial")
BASELINE = Path("/home/chest/ohos-task4-course")
EXP = Path("/mnt/e/project_jetsonSmartCar/exp_2/task4")
TOOLCHAIN = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"

MOTOR_C = "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c"
MOTOR_H = "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.h"
ENCODER_C = "vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo.c"
BSP_ENCODER_C = "device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.c"
BOARD_C = "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
BOARD_H = "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
TARGET_CONFIG = "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"

ORIGINAL_HASHES = {
    MOTOR_C: "aa6891232fcbd27aa2d4c3d28871be738fa3d45cb5c05805369ace64206648a5",
    MOTOR_H: "47d7e36eb300fe7a89b1c35675f8a4416d5421e823b8c22a26c2858b4a7d8d59",
    ENCODER_C: "0016656cea473c48f19c165c2b529ea4eeb6e1ca59868fa460ff474ed25f3ee2",
    BSP_ENCODER_C: "3acef5205760cb06faf5fe43bfa29b84f79944357b10ae72d3e2e501928f2bed",
    BOARD_C: "c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948",
    BOARD_H: "554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5",
    TARGET_CONFIG: "254f9691f202b03e564e5a02b6fc763fe8aa6aa4cf7e3512668b7f98e814b7a1",
}

SERIAL_BOARD_HASHES = {
    BOARD_C: "210dc42a8c0cde72b31bd09dcd8e2efbb811beb8f77c020c876d3c73bfa7b0dc",
    BOARD_H: "56db69d79e3ef2e9831864e9a4d6b96f7b72806d8694843bbfcb4c8431936a89",
}

OLD_FIRMWARE = {
    "car_motor.bin": "99fee9495a43ebf33e1cff95424811192f79e9e2f5152dfdfca697bb883f24ec",
    "car_encoder.bin": "76e5011b8ee7b0fc7ee72b519269d3ce4eb21c05d121bc904fe6d8f5c281d365",
    "course_motor.bin": "2b3224d3e09e258958682df14460e2cb56f95ab53a6fa3def3fe94b722eaa254",
    "course_encoder.bin": "18936531bb481e32ad9a00b1d6b50e3f01003a73aec881ea5c2e8e8107e89ae6",
    "course_motor_heapfix.bin": "8a42811fa16c25ca6e5a19e99d33ba5d0fbc46449f3fcec5c5b650364314a086",
    "course_encoder_heapfix.bin": "23f2a6887b6e5026ea1315c42c751e238f6cce235ba8660ea74a7aabcfb3eaee",
    "course_motor_serial.bin": "b1c84cefb727ac50214db5d57ef8ffc8e94631cebf308bd8211e9bad4cd6857a",
    "course_encoder_serial.bin": "e049bed2f3e924922bc5907e481644d6f194bfa555341b8464e4fbf8f117888e",
}

STRING_REQ = {
    "motor": [
        "[MOTOR] init OK",
        "[MOTOR] cmd=%d pulse=%d",
        "[MOTOR] create MOTOR_Task OK",
        "[MOTOR] course task4 motor demo",
    ],
    "encoder": [
        "[ENCODER] init OK",
        "[ENCODER] raw=%ld,%ld,%ld,%ld",
        "[ENCODER] rps_milli=%ld,%ld,%ld,%ld",
        "[ENCODER] create EncoderTask OK",
        "[ENCODER] course task4 encoder demo",
    ],
}

BEHAVIOR_FUNCS = {
    "motor": ["Motor_Command_To_Pulse", "Motor_Set_Pwm", "Motor_Stop"],
    "encoder": ["Motor_Stop", "encoder_read_and_clear",
                "encoder_milli_rps", "encoder_init"],
}

UART_FUNCS = ["uart_print_init", "fputc"]


def run(cmd):
    result = subprocess.run([str(c) for c in cmd], capture_output=True,
                            text=True, check=False)
    if result.returncode != 0:
        raise RuntimeError("command failed (%d): %s\n%s\n%s" % (
            result.returncode, " ".join(str(c) for c in cmd),
            result.stdout, result.stderr))
    return result.stdout


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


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


def cstrings(data, minlen=4):
    return [m.group().decode("ascii")
            for m in re.finditer(rb"[\x20-\x7e]{%d,}" % minlen, data)]


def normalize_instructions(text):
    out = []
    for line in text.splitlines():
        match = re.match(r"\s*[0-9a-f]+:\s+[0-9a-f ]+\s+(\S+)(.*)", line)
        if not match:
            continue
        operands = re.sub(r"\b[0-9a-f]+ <([^>]+)>", r"<\1>", match.group(2))
        operands = re.sub(r"\b0x[0-9a-f]+\b", "IMM", operands)
        operands = re.sub(r"#-?\d+", "#IMM", operands)
        out.append((match.group(1) + " " + operands).strip())
    return out


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build-dir", type=Path, required=True)
    parser.add_argument("--product", required=True)
    parser.add_argument("--kind", choices=["motor", "encoder"], required=True)
    parser.add_argument("--baseline-elf", type=Path, required=True)
    parser.add_argument("--baseline-bin", type=Path, required=True)
    parser.add_argument("--build-log", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--toolchain-bin", type=Path, default=TOOLCHAIN)
    args = parser.parse_args()

    build = args.build_dir.resolve()
    toolchain = args.toolchain_bin.resolve()
    nm = toolchain / "arm-none-eabi-nm"
    objdump = toolchain / "arm-none-eabi-objdump"
    readelf = toolchain / "arm-none-eabi-readelf"
    size_tool = toolchain / "arm-none-eabi-size"

    bin_path = build / "bin" / (args.product + ".bin")
    elf_path = build / "unstripped" / "bin" / args.product
    hex_path = build / "bin" / (args.product + ".hex")
    map_path = build / "bin" / "HIHOPE-HH-SLHSP104.map"
    for path in (bin_path, elf_path, hex_path):
        if not path.is_file():
            raise SystemExit("missing output: " + str(path))

    data = bin_path.read_bytes()
    symbols = parse_nm(run([nm, "-n", elf_path]))
    baseline_symbols = parse_nm(run([nm, "-n", args.baseline_elf]))
    header = run([readelf, "-h", elf_path])
    size_text = run([size_tool, elf_path])

    def disasm(name, elf=elf_path):
        return run([objdump, "-d", "--disassemble=" + name, elf])

    check_funcs = ["motor_init", "motor_tmr_init", "motor_verify_timer",
                   "uart_print_init", "fputc", "main", "OsMemSystemInit"]
    dis = {name: disasm(name) for name in check_funcs}
    old_dis = {
        name: disasm(name, args.baseline_elf)
        for name in ["motor_init", "motor_tmr_init", "motor_verify_timer",
                     "uart_print_init", "fputc"]
    }

    motor_c = (ROOT / MOTOR_C).read_text(encoding="utf-8")
    board_c = (ROOT / BOARD_C).read_text(encoding="utf-8")
    board_h = (ROOT / BOARD_H).read_text(encoding="utf-8")
    target_config = (ROOT / TARGET_CONFIG).read_text(encoding="utf-8")

    checks = {}

    checks["bin_exists"] = bin_path.is_file()
    checks["bin_nonempty_under_1000k"] = 0 < len(data) <= 1000 * 1024
    checks["elf_is_arm"] = "Machine:                           ARM" in header
    initial_stack, reset_vector = struct.unpack_from("<II", data, 0)
    stack_symbol = symbols.get("_estack")
    reset_symbol = symbols.get("Reset_Handler")
    checks["initial_stack_0x20018000"] = initial_stack == 0x20018000
    checks["initial_stack_matches_estack"] = (
        stack_symbol is None or initial_stack == stack_symbol["address"])
    checks["reset_vector_thumb_in_image"] = (
        (reset_vector & 1) == 1 and
        0x08000000 <= (reset_vector & ~1) < 0x08000000 + len(data))
    checks["reset_vector_matches_symbol"] = (
        reset_symbol is None or reset_vector == (reset_symbol["address"] | 1))

    # ---- Entry points and init registration ------------------------------
    if args.kind == "motor":
        entry_symbols = ["MotorEntry", "MOTOR_Task",
                         "__zinitcall_run_MotorEntry"]
    else:
        entry_symbols = ["EncoderEntry", "EncoderTask",
                         "__zinitcall_app_feature_EncoderEntry"]
    common = ["main", "uart_print_init", "fputc", "printf",
              "motor_init", "motor_verify_timer"]
    checks["entry_and_log_symbols_linked"] = all(
        name in symbols for name in entry_symbols + common)
    checks["entry_registration_symbols_present"] = all(
        name in symbols for name in entry_symbols)

    # ---- OEN gate removed, CCTRL check present ---------------------------
    new_verify = dis["motor_verify_timer"]
    old_verify = old_dis["motor_verify_timer"]
    new_tmr_init = dis["motor_tmr_init"]
    old_tmr_init = old_dis["motor_tmr_init"]
    new_motor_init = dis["motor_init"]

    checks["new_verify_has_no_0x44_read"] = not re.search(
        r"\[r\d+, #68\]|;\s*0x44", new_verify)
    checks["old_verify_had_0x44_oen_read"] = bool(re.search(
        r"\[r\d+, #68\]|;\s*0x44", old_verify))
    checks["new_verify_reads_cctrl_offset_0x20"] = bool(re.search(
        r"\[r\d+, #32\]|;\s*0x20", new_verify))
    checks["new_verify_checks_channel_mask"] = (
        "ands" in new_verify and "cmp" in new_verify)
    checks["new_tmr_init_has_tmr1_oen_call"] = (
        "tmr_output_enable" in new_tmr_init)
    checks["old_tmr_init_had_tmr_output_enable_calls"] = (
        old_tmr_init.count("tmr_output_enable") >= 1)
    checks["new_tmr_init_has_three_counter_enables"] = (
        new_tmr_init.count("tmr_counter_enable") >= 3)
    checks["tmr_output_enable_symbol_present_for_tmr1"] = (
        "tmr_output_enable" in symbols)
    checks["new_motor_init_uses_cctrl_masks"] = all(
        token in new_motor_init for token in
        ["65", "4352", "#17"])
    checks["new_motor_init_calls_verify_four_times"] = (
        new_motor_init.count("<motor_verify_timer>") == 4)

    checks["source_tmr_output_enable_only_tmr1"] = (
        motor_c.count("tmr_output_enable(") == 1 and
        "tmr_output_enable(TMR1, TRUE)" in motor_c)
    checks["source_brk_oen_present_for_tmr1_only"] = (
        motor_c.count("brk_bit.oen") == 1)
    checks["source_has_cctrl_check"] = (
        "tmr->cctrl" in motor_c and
        "(cctrl & channel_mask) != channel_mask" in motor_c)
    checks["source_has_channel_enable_masks"] = all(
        name in motor_c for name in
        ["MOTOR_CCTRL_C1EN", "MOTOR_CCTRL_C2EN", "MOTOR_CCTRL_C2CEN",
         "MOTOR_CCTRL_C3EN", "MOTOR_CCTRL_C4EN"])
    checks["source_uses_icar_pin_mapping"] = (
        "TMR1_MUX_11" in motor_c and "TMR2_MUX_10" not in motor_c and
        "PB10" not in motor_c)
    checks["source_output_channels_still_enabled"] = (
        motor_c.count("output.oc_output_state = TRUE;") == 1 and
        motor_c.count("tmr_output_channel_config(TMR") == 8)
    checks["source_counter_enable_count"] = (
        motor_c.count("tmr_counter_enable(") == 4)

    # ---- USART1 log path unchanged ---------------------------------------
    new_uart = dis["uart_print_init"]
    checks["uart1_base_present"] = "40013800" in new_uart
    checks["gpioa_base_present"] = "40010800" in new_uart
    checks["pa9_pa10_separate_pins"] = (
        ("#512" in new_uart or "#0x200" in new_uart) and
        ("#1024" in new_uart or "#0x400" in new_uart) and
        "1536" not in new_uart)
    checks["rx_disabled_source"] = (
        "usart_receiver_enable(PRINT_UART, AT_FALSE)" in board_c)
    checks["uart_init_unchanged_vs_serial"] = (
        normalize_instructions(new_uart) ==
        normalize_instructions(old_dis["uart_print_init"]))
    checks["fputc_unchanged_vs_serial"] = (
        normalize_instructions(dis["fputc"]) ==
        normalize_instructions(old_dis["fputc"]))
    checks["fputc_uses_usart1"] = "40013800" in dis["fputc"]
    checks["fputc_polls_tdbe_tdc"] = (
        ("#128" in dis["fputc"]) and ("#64" in dis["fputc"]))

    # ---- Heap fix retained ------------------------------------------------
    heap_start = symbols.get("__heap_start", {}).get("address")
    heap_end = symbols.get("__heap_end", {}).get("address")
    heap_lenth = symbols.get("__heap_lenth", {}).get("address")
    heap_len = (heap_end - heap_start) if None not in (
        heap_start, heap_end) else None
    checks["heap_symbols_present"] = None not in (
        heap_start, heap_end, heap_lenth)
    checks["heap_length_matches_linker_symbol"] = (
        heap_len is not None and heap_lenth == heap_len)
    checks["heap_not_200k"] = (
        heap_len is not None and 0 < heap_len < 200 * 1024)
    checks["heap_init_subtracts_end_start"] = (
        "subs" in dis["OsMemSystemInit"] and
        (heap_start is not None and
         ("%08x" % heap_start) in dis["OsMemSystemInit"]) and
        (heap_end is not None and
         ("%08x" % heap_end) in dis["OsMemSystemInit"]))
    checks["heap_source_is_linker_derived"] = (
        "((uint32_t)((uintptr_t)&__heap_end - "
        "(uintptr_t)&__heap_start))" in target_config)

    # ---- Behaviour functions unchanged -----------------------------------
    behavior = {}
    for func in BEHAVIOR_FUNCS[args.kind]:
        if func not in symbols or func not in baseline_symbols:
            behavior[func] = {"present": False, "match": False}
            continue
        new_ins = normalize_instructions(disasm(func))
        old_ins = normalize_instructions(disasm(func, args.baseline_elf))
        behavior[func] = {
            "present": True,
            "new_instructions": len(new_ins),
            "baseline_instructions": len(old_ins),
            "match": new_ins == old_ins,
        }
    checks["behaviour_functions_instruction_identical"] = all(
        item.get("match") for item in behavior.values())

    # ---- Strings ----------------------------------------------------------
    strings = cstrings(data)
    missing = [s for s in STRING_REQ[args.kind]
               if not any(s in actual for actual in strings)]
    checks["startup_and_periodic_strings"] = not missing

    # ---- Original files and source hashes --------------------------------
    old_bins = {}
    old_ok = True
    for name, expected in OLD_FIRMWARE.items():
        path = EXP / "firmware" / name
        actual = digest(path)
        old_bins[name] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        old_ok = old_ok and actual == expected
    checks["all_old_firmware_bins_unchanged"] = old_ok
    checks["new_bin_differs_from_old_serial_bin"] = (
        digest(bin_path) != digest(args.baseline_bin))

    original = {}
    original_ok = True
    for rel, expected in ORIGINAL_HASHES.items():
        actual = digest(BASELINE / rel)
        original[rel] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        original_ok = original_ok and actual == expected
    checks["original_course_sources_unchanged"] = original_ok

    serial_sources = {}
    serial_ok = True
    for rel, expected in SERIAL_BOARD_HASHES.items():
        actual = digest(ROOT / rel)
        serial_sources[rel] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        serial_ok = serial_ok and actual == expected
    checks["usart1_fix_sources_unchanged"] = serial_ok
    checks["motor_c_matches_corrected_source"] = (
        digest(ROOT / MOTOR_C) == ORIGINAL_HASHES[MOTOR_C])
    checks["encoder_sources_unchanged"] = all(
        digest(ROOT / rel) == ORIGINAL_HASHES[rel]
        for rel in [ENCODER_C, BSP_ENCODER_C, MOTOR_H])

    build_log = args.build_log.read_text(encoding="utf-8",
                                         errors="replace")
    checks["build_log_success"] = (
        args.product + " build success" in build_log)
    checks["build_log_no_error"] = not re.search(
        r"error:|FAILED:", build_log)

    checks["hardware_tested_false"] = True
    checks["flash_approved_false"] = True

    outputs = {}
    for path in (bin_path, hex_path, elf_path, map_path):
        if path.is_file():
            outputs[path.name] = {
                "path": str(path),
                "bytes": path.stat().st_size,
                "sha256": digest(path),
            }

    report = {
        "task": "course task4 TMR2/4/9 OEN verification fix",
        "generated_at": datetime.now(timezone.utc).astimezone().isoformat(),
        "workspace": str(ROOT),
        "product": args.product,
        "kind": args.kind,
        "fix": {
            "problem": "motor_verify_timer() read TMRx->brk_bit.oen (+0x44) "
                       "and motor_tmr_init() called tmr_output_enable() for "
                       "TMR2/4/9; these APIs only apply to TMR1/TMR8.",
            "change": "iCar pin mapping (TMR4/TMR9/TMR2/TMR1) and TMR1-only OEN; "
                      "verify PR/DIV/TMREN and CCTRL bits (TMR1 0x41, TMR2 0x11, "
                      "TMR4 0x1100, TMR9 0x11).",
            "scope": "motor.c only; USART1 log and heapfix untouched.",
        },
        "image": {
            "bytes": len(data),
            "sha256": digest(bin_path),
            "initial_stack": "0x%08x" % initial_stack,
            "reset_vector": "0x%08x" % reset_vector,
        },
        "entry_symbols": {
            name: symbols.get(name) for name in entry_symbols + common
        },
        "heap": {
            "start": None if heap_start is None else "0x%08x" % heap_start,
            "end": None if heap_end is None else "0x%08x" % heap_end,
            "length": heap_len,
            "length_hex": None if heap_len is None else "0x%x" % heap_len,
        },
        "behaviour_functions": behavior,
        "missing_required_strings": missing,
        "old_firmware_bins": old_bins,
        "original_course_sources": original,
        "usart1_fix_sources": serial_sources,
        "checks": checks,
        "all_checks_pass": all(checks.values()),
        "outputs": outputs,
        "hardware_tested": False,
        "serial_opened": False,
        "flash_approved": False,
        "notes": [
            "No hardware, serial, reset, erase or flash operation was performed.",
            "This is static ELF/source evidence; motor_init runtime success still needs a bench run.",
            "Only TMR1 uses BRK.OEN; TMR2/4/9 use CCTRL CxEN bits. PB10/PB11 are not motor pins.",
        ],
    }

    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(
        json.dumps(report, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8")

    failed = [name for name, ok in checks.items() if not ok]
    if failed:
        print(args.product + ": FAILED: " + ", ".join(failed))
        print("missing strings:", missing)
        return 1
    print(args.product + ": all static checks passed")
    print("BIN sha256:", digest(bin_path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
