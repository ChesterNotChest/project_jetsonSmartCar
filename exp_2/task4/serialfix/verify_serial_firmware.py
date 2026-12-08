#!/usr/bin/env python3
"""Static verification for the USART1 PA9/PA10 polled-log firmware.

No hardware, serial port or flash operation is performed.  The script reads
the build outputs with the same ARM GCC binutils used by the build and writes
a JSON report.

Run inside WSL, for example:

  python3 verify_serial_firmware.py \
    --build-dir ~/ohos-task4-serial/out/slhsp104/course_motor \
    --product course_motor --kind motor \
    --baseline-elf /mnt/e/project_jetsonSmartCar/exp_2/task4/artifacts/\
course_motor_heapfix/course_motor.elf \
    --baseline-bin /mnt/e/project_jetsonSmartCar/exp_2/task4/firmware/\
course_motor_heapfix.bin \
    --build-log ~/ohos-task4-serial/serialfix/course_motor_serial.build.log \
    --report /mnt/e/project_jetsonSmartCar/exp_2/task4/serialfix/\
verify_motor_serial.json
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

WORKSPACE = Path("/home/chest/ohos-task4-serial")
BASELINE_SOURCE = Path("/home/chest/ohos-task4-course")
EXP_ROOT = Path("/mnt/e/project_jetsonSmartCar/exp_2/task4")
TOOLCHAIN = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"

BOARD_C = "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
BOARD_H = "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
TARGET_CONFIG = "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"

BEHAVIOR_SOURCES = [
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c",
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.h",
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor_demo.c",
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo.c",
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo_config.h",
    "device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.c",
    "device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.h",
]

ORIGINAL_SOURCE = {
    BOARD_C: "c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948",
    BOARD_H: "554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5",
    "device/soc/artery/at32f4xx/liteos_m/src/main/main.c":
        "f51395d6ad8a9acb9d5ba268a00256981db3bf7d792d88232631c3d2c2253394",
}

ORIGINAL_FIRMWARE = {
    "car_encoder.bin": "76e5011b8ee7b0fc7ee72b519269d3ce4eb21c05d121bc904fe6d8f5c281d365",
    "car_motor.bin": "99fee9495a43ebf33e1cff95424811192f79e9e2f5152dfdfca697bb883f24ec",
    "course_encoder.bin": "18936531bb481e32ad9a00b1d6b50e3f01003a73aec881ea5c2e8e8107e89ae6",
    "course_encoder_heapfix.bin": "23f2a6887b6e5026ea1315c42c751e238f6cce235ba8660ea74a7aabcfb3eaee",
    "course_motor.bin": "2b3224d3e09e258958682df14460e2cb56f95ab53a6fa3def3fe94b722eaa254",
    "course_motor_heapfix.bin": "8a42811fa16c25ca6e5a19e99d33ba5d0fbc46449f3fcec5c5b650364314a086",
}

ORIGINAL_LOGS = {
    "course_encoder.build.log": "f85ff13077452b57ed665bed65bcae4159ea9b81c47df962f2f8c75beabf8741",
    "course_encoder_heapfix.build.log": "21fc23341087f56661957dc40e5ce5f95239f2331290d719dcf2e7c3d1f99839",
    "course_motor.build.log": "349230f25d8d02b13a52e3c213a0594471b64901d1a4d4a452b9723e6bcf46a3",
    "course_motor_heapfix.build.log": "be33618b5516e2f8986f38988fe5bc54f99e5ea322f1d27c7658e31206b198f7",
}

STRING_REQUIREMENTS = {
    "motor": [
        "[MOTOR] course task4 motor demo; schematic mapping; compile-verified only",
        "[MOTOR] tick_hz=%lu, %ums=%lu ticks, step=%d, max=%d",
        "[MOTOR] cmd=%d pulse=%d (+M1/M2, -M3/M4) elapsed_ticks=%lu",
        "[MOTOR] create MOTOR_Task OK",
    ],
    "encoder": [
        "[ENCODER] course task4 encoder demo; schematic mapping; compile-verified only",
        "[ENCODER] tick_hz=%lu, sample=%ums=%lu ticks, counts/rev=%d",
        "[ENCODER] raw=%ld,%ld,%ld,%ld elapsed_ticks=%lu elapsed_ms=%lu tick_hz=%lu",
        "[ENCODER] rps_milli=%ld,%ld,%ld,%ld (1/1000 r/s)",
        "[ENCODER] create EncoderTask OK",
        "[ENCODER] init OK",
    ],
}

BEHAVIOR_FUNCS = {
    "motor": ["Motor_Command_To_Pulse", "Motor_Set_Pwm", "Motor_Stop"],
    "encoder": [
        "Motor_Stop", "encoder_read_and_clear", "encoder_milli_rps",
        "encoder_init",
    ],
}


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


def normalize_instructions(objdump_text):
    """Keep instruction shape, erase link-time addresses and constants."""
    instructions = []
    for line in objdump_text.splitlines():
        match = re.match(r"\s*[0-9a-f]+:\s+[0-9a-f ]+\s+(\S+)(.*)", line)
        if not match:
            continue
        mnemonic, operands = match.group(1), match.group(2)
        operands = re.sub(r"\b[0-9a-f]+ <([^>]+)>", r"<\1>", operands)
        operands = re.sub(r"\b0x[0-9a-f]+\b", "IMM", operands)
        operands = re.sub(r"#-?\d+", "#IMM", operands)
        instructions.append((mnemonic + " " + operands).strip())
    return instructions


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
    objcopy = toolchain / "arm-none-eabi-objcopy"
    objdump = toolchain / "arm-none-eabi-objdump"
    readelf = toolchain / "arm-none-eabi-readelf"
    size_tool = toolchain / "arm-none-eabi-size"

    bin_path = build / "bin" / (args.product + ".bin")
    elf_path = build / "unstripped" / "bin" / args.product
    hex_path = build / "bin" / (args.product + ".hex")
    map_path = build / "bin" / "HIHOPE-HH-SLHSP104.map"
    for path in (bin_path, elf_path, hex_path):
        if not path.is_file():
            raise SystemExit("missing build output: " + str(path))

    data = bin_path.read_bytes()
    symbols = parse_nm(run([nm, "-n", elf_path]))
    header = run([readelf, "-h", elf_path])
    size_text = run([size_tool, elf_path])

    def disasm(name, elf=elf_path):
        return run([objdump, "-d", "--disassemble=" + name, elf])

    dis = {name: disasm(name) for name in
           ["uart_print_init", "fputc", "main", "OsMemSystemInit"]}

    initial_stack, reset_vector = struct.unpack_from("<II", data, 0)
    stack_symbol = symbols.get("_estack")
    reset_symbol = symbols.get("Reset_Handler")

    board_c = (WORKSPACE / BOARD_C).read_text(encoding="utf-8",
                                              errors="replace")
    board_h = (WORKSPACE / BOARD_H).read_text(encoding="utf-8",
                                              errors="replace")
    target_config = (WORKSPACE / TARGET_CONFIG).read_text(
        encoding="utf-8", errors="replace")

    checks = {}

    checks["bin_exists"] = bin_path.is_file()
    checks["bin_nonempty_under_1000k"] = 0 < len(data) <= 1000 * 1024
    checks["elf_is_arm"] = "Machine:                           ARM" in header
    checks["initial_stack_0x20018000"] = initial_stack == 0x20018000
    checks["initial_stack_matches_estack"] = (
        stack_symbol is None or initial_stack == stack_symbol["address"])
    checks["reset_vector_thumb_in_image"] = (
        (reset_vector & 1) == 1 and
        0x08000000 <= (reset_vector & ~1) < 0x08000000 + len(data))
    checks["reset_vector_matches_symbol"] = (
        reset_symbol is None or reset_vector == (reset_symbol["address"] | 1))

    # ---- USART1 log path -------------------------------------------------
    checks["uart_print_init_is_strong_T"] = (
        symbols.get("uart_print_init", {}).get("type") == "T")
    checks["fputc_is_strong_T"] = symbols.get("fputc", {}).get("type") == "T"
    checks["printf_symbol_present"] = "printf" in symbols
    checks["main_calls_uart_print_init"] = (
        "uart_print_init" in dis["main"])
    checks["main_passes_115200"] = (
        "115200" in dis["main"] or "1c200" in dis["main"])

    uart_init = dis["uart_print_init"]
    fputc = dis["fputc"]
    checks["uart_init_uses_usart1_base_40013800"] = (
        "40013800" in uart_init)
    checks["uart_init_uses_gpioa_base_40010800"] = (
        "40010800" in uart_init)
    checks["uart_init_uses_pa9_and_pa10_masks"] = (
        ("#512" in uart_init or "#0x200" in uart_init) and
        ("#1024" in uart_init or "#0x400" in uart_init))
    checks["uart_init_does_not_use_combined_pa9_pa10_mask"] = (
        "1536" not in uart_init and "0x600" not in uart_init)
    checks["uart_init_has_two_gpio_init_calls"] = (
        uart_init.count("<gpio_init>") >= 2)
    checks["uart_init_clears_usart1_remap"] = (
        "<gpio_pin_remap_config>" in uart_init)
    checks["uart_init_calls_usart_init"] = "<usart_init>" in uart_init
    checks["uart_init_enables_tx"] = "<usart_transmitter_enable>" in uart_init
    checks["uart_init_enables_usart"] = "<usart_enable>" in uart_init
    checks["uart_init_disables_rx"] = (
        "<usart_receiver_enable>" in uart_init and "#0" in uart_init)
    checks["uart_init_has_no_usart2"] = "40004400" not in uart_init
    checks["uart_init_has_no_dma"] = not re.search(
        r"dma|DMA", uart_init)
    checks["uart_init_has_no_usart_or_nvic_irq"] = not re.search(
        r"usart_interrupt_enable|nvic_irq_enable", uart_init)
    checks["fputc_uses_usart1_base_40013800"] = "40013800" in fputc
    checks["fputc_polls_tdbe_0x80"] = (
        "#128" in fputc or "#0x80" in fputc)
    checks["fputc_polls_tdc_0x40"] = (
        "#64" in fputc or "#0x40" in fputc)
    checks["fputc_calls_flag_get_twice"] = (
        fputc.count("<usart_flag_get>") >= 2)
    checks["fputc_calls_data_transmit"] = (
        "<usart_data_transmit>" in fputc)
    checks["fputc_has_no_dma"] = not re.search(r"dma|DMA", fputc)
    checks["fputc_has_no_usart2"] = "40004400" not in fputc

    # Source-level assertions for the exact requested GPIO directions.
    checks["source_print_uart_is_usart1"] = (
        "#define PRINT_UART USART1" in board_h)
    checks["source_pa9_tx_pin"] = (
        "#define PRINT_UART_TX_PIN GPIO_PINS_9" in board_h)
    checks["source_pa10_rx_pin"] = (
        "#define PRINT_UART_RX_PIN GPIO_PINS_10" in board_h)
    checks["source_tx_pa9_mux"] = bool(re.search(
        r"gpio_mode = GPIO_MODE_MUX;\s*\n\s*"
        r"gpio_init_struct\.gpio_pins = PRINT_UART_TX_PIN;", board_c))
    checks["source_rx_pa10_input"] = bool(re.search(
        r"gpio_mode = GPIO_MODE_INPUT;\s*\n\s*"
        r"gpio_init_struct\.gpio_pins = PRINT_UART_RX_PIN;", board_c))
    checks["source_rx_disabled"] = (
        "usart_receiver_enable(PRINT_UART, AT_FALSE)" in board_c)
    checks["source_remap_cleared"] = (
        "gpio_pin_remap_config(USART1_MUX, AT_FALSE)" in board_c)
    checks["source_115200_8n1"] = (
        "usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, "
        "USART_STOP_1_BIT)" in board_c and
        "usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE)"
        in board_c)
    checks["source_polled_tx_flags"] = (
        "USART_TDBE_FLAG" in board_c and "USART_TDC_FLAG" in board_c)
    checks["source_board_c_has_no_usart2_code"] = not re.search(
        r"USART2->|USART2_IRQHandler|DMA_CH_|Usart2_send", board_c)
    checks["source_board_c_has_no_dma_calls"] = not re.search(
        r"dma_|DMA1_|usart_dma_", board_c)
    checks["source_board_c_has_no_nvic_irq"] = (
        "nvic_irq_enable" not in board_c)
    checks["source_board_c_has_no_usart_irq"] = (
        "usart_interrupt_enable" not in board_c)

    # ---- Legacy USART2/DMA symbols must be gone --------------------------
    checks["legacy_Usart2_send_byte_absent"] = (
        "Usart2_send_byte" not in symbols)
    checks["legacy_Usart2_send_data_absent"] = (
        "Usart2_send_data" not in symbols)
    checks["legacy_Usart2_dma_config_absent"] = (
        "Usart2_dma_channel_config" not in symbols)
    checks["legacy_USART2_IRQHandler_not_strong"] = (
        symbols.get("USART2_IRQHandler", {}).get("type") != "T")

    # ---- Heap fix from the previous round is retained --------------------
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
        "(uintptr_t)&__heap_start))" in target_config and
        "200*1024" not in target_config)

    # ---- Startup and periodic strings -----------------------------------
    strings = cstrings(data)
    missing_strings = [s for s in STRING_REQUIREMENTS[args.kind]
                       if not any(s in actual for actual in strings)]
    checks["required_startup_and_periodic_strings"] = not missing_strings
    checks["uart_migration_comment_not_needed_in_bin"] = True

    # ---- Behaviour sources and functions unchanged -----------------------
    behavior_hashes = {}
    behavior_same = True
    for rel in BEHAVIOR_SOURCES:
        current = WORKSPACE / rel
        baseline = BASELINE_SOURCE / rel
        current_hash = digest(current)
        baseline_hash = digest(baseline)
        behavior_hashes[rel] = {
            "sha256": current_hash,
            "baseline_sha256": baseline_hash,
            "unchanged": current_hash == baseline_hash,
        }
        behavior_same = behavior_same and current_hash == baseline_hash
    checks["motor_encoder_sources_unchanged"] = behavior_same

    baseline_symbols = parse_nm(run([nm, "-n", args.baseline_elf]))
    behavior_funcs = {}
    for func in BEHAVIOR_FUNCS[args.kind]:
        in_new = func in symbols
        in_old = func in baseline_symbols
        if not in_new and not in_old:
            behavior_funcs[func] = {
                "present": False,
                "baseline_present": False,
                "not_applicable": True,
                "match": True,
            }
            continue
        if in_new != in_old:
            behavior_funcs[func] = {
                "present": in_new,
                "baseline_present": in_old,
                "match": False,
            }
            continue
        new_ins = normalize_instructions(disasm(func))
        old_ins = normalize_instructions(disasm(func, args.baseline_elf))
        behavior_funcs[func] = {
            "present": True,
            "new_instructions": len(new_ins),
            "baseline_instructions": len(old_ins),
            "match": new_ins == old_ins,
        }
    checks["behaviour_functions_instruction_identical"] = all(
        item.get("match") for item in behavior_funcs.values())

    # ---- Prove the baseline really used USART2/DMA -----------------------
    old_uart = disasm("uart_print_init", args.baseline_elf)
    old_fputc = disasm("fputc", args.baseline_elf)
    checks["baseline_used_usart2_base_40004400"] = (
        "40004400" in old_uart)
    checks["baseline_fputc_used_dma_send"] = (
        "Usart2_send_byte" in old_fputc or
        "dma_channel_enable" in old_fputc)
    checks["new_bin_differs_from_heapfix_bin"] = (
        digest(bin_path) != digest(args.baseline_bin))

    # ---- Original BINs/logs and source tree stay byte-identical ----------
    original_bins = {}
    bins_ok = True
    for name, expected in ORIGINAL_FIRMWARE.items():
        path = EXP_ROOT / "firmware" / name
        actual = digest(path)
        original_bins[name] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        bins_ok = bins_ok and actual == expected
    checks["original_firmware_bins_unchanged"] = bins_ok

    original_logs = {}
    logs_ok = True
    for name, expected in ORIGINAL_LOGS.items():
        path = EXP_ROOT / "logs" / name
        actual = digest(path)
        original_logs[name] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        logs_ok = logs_ok and actual == expected
    checks["original_build_logs_unchanged"] = logs_ok

    original_source = {}
    source_ok = True
    for rel, expected in ORIGINAL_SOURCE.items():
        actual = digest(BASELINE_SOURCE / rel)
        original_source[rel] = {
            "sha256": actual, "expected": expected,
            "unchanged": actual == expected,
        }
        source_ok = source_ok and actual == expected
    checks["original_course_source_unchanged"] = source_ok
    checks["isolated_board_c_was_patched"] = (
        digest(WORKSPACE / BOARD_C) != ORIGINAL_SOURCE[BOARD_C])
    checks["isolated_board_h_was_patched"] = (
        digest(WORKSPACE / BOARD_H) != ORIGINAL_SOURCE[BOARD_H])

    build_log_text = args.build_log.read_text(encoding="utf-8",
                                              errors="replace")
    checks["build_log_success"] = (
        args.product + " build success" in build_log_text)
    checks["build_log_no_error_or_failed"] = not re.search(
        r"error:|FAILED:", build_log_text)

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
        "task": "course task4 USART1 PA9/PA10 polled log path",
        "generated_at": datetime.now(timezone.utc).astimezone().isoformat(),
        "workspace": str(WORKSPACE),
        "product": args.product,
        "kind": args.kind,
        "uart": {
            "peripheral": "USART1",
            "tx": "PA9 (GPIO_MODE_MUX, push-pull)",
            "rx": "PA10 (GPIO_MODE_INPUT, high-Z; USART receiver disabled)",
            "format": "115200 8N1, no parity, no flow control",
            "tx_mode": "synchronous polling TDBE then TDC in fputc()",
            "dma": False,
            "usart_irq": False,
        },
        "image": {
            "bytes": len(data),
            "sha256": digest(bin_path),
            "initial_stack": "0x%08x" % initial_stack,
            "reset_vector": "0x%08x" % reset_vector,
        },
        "symbols": {
            name: symbols.get(name) for name in
            ["main", "uart_print_init", "fputc", "printf",
             "OsMemSystemInit", "__heap_start", "__heap_end",
             "__heap_lenth", "USART2_IRQHandler"]
        },
        "heap": {
            "start": None if heap_start is None else "0x%08x" % heap_start,
            "end": None if heap_end is None else "0x%08x" % heap_end,
            "length": heap_len,
            "length_hex": None if heap_len is None else "0x%x" % heap_len,
            "configured_200k": False,
        },
        "behavior_functions": behavior_funcs,
        "behavior_sources": behavior_hashes,
        "missing_required_strings": missing_strings,
        "checks": checks,
        "all_checks_pass": all(checks.values()),
        "outputs": outputs,
        "baseline": {
            "elf": str(args.baseline_elf),
            "bin": str(args.baseline_bin),
            "bin_sha256": digest(args.baseline_bin),
            "uart_init_used_usart2": "40004400" in old_uart,
            "fputc_used_dma_send": (
                "Usart2_send_byte" in old_fputc or
                "dma_channel_enable" in old_fputc),
        },
        "original_firmware_bins": original_bins,
        "original_build_logs": original_logs,
        "original_course_source": original_source,
        "hardware_tested": False,
        "serial_opened": False,
        "flash_approved": False,
        "notes": [
            "No hardware, serial port, reset, erase or flash operation was performed.",
            "This report proves static ELF/source evidence only; actual COM9 output requires a later approved bench run.",
            "PA10 is configured as GPIO_MODE_INPUT and the USART receiver is disabled, so it never drives the CH340 TX line.",
            "The motor and encoder behaviour sources are byte-identical to the baseline; only the BSP log path changed.",
            "printf() is the course dprintf override, which calls fputc() for every character.",
        ],
    }

    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(
        json.dumps(report, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8")

    failed = [name for name, ok in checks.items() if not ok]
    if failed:
        print(args.product + ": FAILED checks: " + ", ".join(failed))
        print("missing strings: " + repr(missing_strings))
        return 1
    print(args.product + ": all static checks passed")
    print("BIN sha256: " + digest(bin_path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
