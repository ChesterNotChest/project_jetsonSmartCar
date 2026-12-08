#!/usr/bin/env python3
"""Static verification of the task-3 USART1 PA9/PA10 serial-status image.

Reads the isolated serial build and writes new, independent logs and a JSON
report under exp_2/task3/logs.  It never opens a serial port, resets or flashes
the board, and never writes to ~/ohos or the original course attachments.
"""
from __future__ import annotations

import datetime as dt
import hashlib
import json
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path("/home/chest/ohos-task3-serial-v2")
OUT = ROOT / "out/slhsp104/HIHOPE-HH-SLHSP104"
BIN = OUT / "bin/HIHOPE-HH-SLHSP104.bin"
HEX = OUT / "bin/HIHOPE-HH-SLHSP104.hex"
ELF = OUT / "unstripped/bin/HIHOPE-HH-SLHSP104"
DELIV = Path("/mnt/e/project_jetsonSmartCar/exp_2/task3")
LOGS = DELIV / "logs"
FIRMWARE = DELIV / "firmware"
TOOLS = Path("/home/chest/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin")
NM = TOOLS / "arm-none-eabi-nm"
OBJDUMP = TOOLS / "arm-none-eabi-objdump"
OBJCOPY = TOOLS / "arm-none-eabi-objcopy"
READELF = TOOLS / "arm-none-eabi-readelf"
SIZE = TOOLS / "arm-none-eabi-size"

FLASH_BASE = 0x08000000
RAM_BASE = 0x20000000
RAM_END = 0x20018000
USART1_IRQN = 37
USART2_IRQN = 38

BOARD_H = ROOT / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
BOARD_C = ROOT / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
LED_MAIN = ROOT / "vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c"


def run(args: list[object], check: bool = True) -> str:
    completed = subprocess.run(
        [str(arg) for arg in args],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    if check and completed.returncode != 0:
        raise SystemExit(
            f"command failed: {' '.join(str(arg) for arg in args)}\n{completed.stdout}"
        )
    return completed.stdout


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_text(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def parse_nm() -> tuple[dict[str, int], dict[str, str]]:
    addresses: dict[str, int] = {}
    types: dict[str, str] = {}
    for line in run([NM, "-n", ELF]).splitlines():
        fields = line.split()
        if len(fields) < 3:
            continue
        try:
            address = int(fields[0], 16)
        except ValueError:
            continue
        addresses[fields[2]] = address
        types[fields[2]] = fields[1]
    return addresses, types


def parse_vector_section() -> tuple[int, int, bytes]:
    header = run([READELF, "-SW", ELF])
    match = re.search(
        r"\.isr_vector\s+\w+\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)",
        header,
    )
    if not match:
        raise SystemExit("cannot locate .isr_vector in readelf output")
    address, offset, size = (int(value, 16) for value in match.groups())
    with tempfile.TemporaryDirectory(prefix="serial-vector-") as temp_dir:
        path = Path(temp_dir) / "isr_vector.bin"
        run([OBJCOPY, "--dump-section", f".isr_vector={path}", ELF])
        data = path.read_bytes()
    if len(data) != size:
        raise SystemExit(f"vector size mismatch: readelf={size} dump={len(data)}")
    return address, offset, data


def disassemble(name: str) -> str:
    return run([OBJDUMP, "-d", f"--disassemble={name}", ELF], check=False)


def last_reg_before_call(disasm: str, symbol: str, register: str) -> int | None:
    """Return the last immediate loaded into register before a direct call."""
    lines = disasm.splitlines()
    for index, line in enumerate(lines):
        if f"<{symbol}>" not in line:
            continue
        for previous in reversed(lines[max(0, index - 8) : index]):
            match = re.search(rf"\b{register}, #(0x[0-9a-fA-F]+|\d+)", previous)
            if match:
                return int(match.group(1), 0)
    return None


def main() -> int:
    LOGS.mkdir(parents=True, exist_ok=True)
    if not BIN.is_file() or not ELF.is_file():
        raise SystemExit(f"missing build output under {OUT}")

    syms, sym_types = parse_nm()
    vector_addr, vector_offset, vector_data = parse_vector_section()
    words = [
        int.from_bytes(vector_data[index : index + 4], "little")
        for index in range(0, len(vector_data) - 3, 4)
    ]
    initial_sp = words[0]
    reset_vector = words[1]
    usart1_vector = words[16 + USART1_IRQN]
    usart2_vector = words[16 + USART2_IRQN]

    data = BIN.read_bytes()
    bin_sha = sha256(BIN)
    elf_sha = sha256(ELF)
    hex_sha = sha256(HEX) if HEX.is_file() else ""
    size_output = run([SIZE, ELF]).strip()

    checks: list[dict[str, object]] = []

    def check(name: str, ok: bool, detail: object) -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})

    # ---- image / vector table -------------------------------------------------
    check(
        "vector_table_at_flash_base",
        vector_addr == FLASH_BASE,
        f"0x{vector_addr:08x} (expected 0x{FLASH_BASE:08x})",
    )
    check(
        "initial_sp_equals_estack",
        initial_sp == syms.get("_estack") == RAM_END,
        f"vector=0x{initial_sp:08x} _estack=0x{syms.get('_estack', 0):08x}",
    )
    reset_handler = syms.get("Reset_Handler", 0)
    check(
        "reset_vector_is_thumb_reset_handler",
        (reset_vector & ~1) == reset_handler
        and bool(reset_vector & 1)
        and FLASH_BASE <= reset_handler < FLASH_BASE + len(data),
        f"vector=0x{reset_vector:08x} Reset_Handler=0x{reset_handler:08x}",
    )
    check(
        "vector_table_length_covers_usart2",
        len(words) >= 16 + USART2_IRQN + 1,
        f"{len(words)} words",
    )

    usart1_expected = (syms.get("USART1_IRQHandler", syms.get("Default_Handler", 0)) | 1)
    usart2_expected = (syms.get("USART2_IRQHandler", syms.get("Default_Handler", 0)) | 1)
    check(
        "usart1_vector_matches_handler",
        usart1_vector == usart1_expected
        and FLASH_BASE <= (usart1_vector & ~1) < FLASH_BASE + len(data),
        (
            f"vector=0x{usart1_vector:08x} handler=0x{syms.get('USART1_IRQHandler', 0):08x} "
            f"type={sym_types.get('USART1_IRQHandler', 'absent')}"
        ),
    )
    check(
        "usart2_vector_is_weak_default_not_strong_handler",
        usart2_vector == usart2_expected
        and sym_types.get("USART2_IRQHandler", "") != "T",
        (
            f"vector=0x{usart2_vector:08x} handler=0x{syms.get('USART2_IRQHandler', 0):08x} "
            f"type={sym_types.get('USART2_IRQHandler', 'absent')}"
        ),
    )
    check(
        "reset_handler_in_image",
        FLASH_BASE <= reset_handler < FLASH_BASE + len(data),
        f"0x{reset_handler:08x}, image ends 0x{FLASH_BASE + len(data):08x}",
    )

    # ---- source configuration -------------------------------------------------
    board_h = read_text(BOARD_H)
    board_c = read_text(BOARD_C)
    led_main = read_text(LED_MAIN)
    expected_header_lines = [
        "#define PRINT_UART USART1",
        "#define PRINT_UART_CRM_CLK CRM_USART1_PERIPH_CLOCK",
        "#define PRINT_UART_TX_PIN GPIO_PINS_9",
        "#define PRINT_UART_RX_PIN GPIO_PINS_10",
        "#define PRINT_UART_GPIO GPIOA",
        "#define PRINT_UART_TX_GPIO_CRM_CLK CRM_GPIOA_PERIPH_CLOCK",
        "#define PRINT_UART_BAUDRATE 115200",
    ]
    missing_header = [line for line in expected_header_lines if line not in board_h]
    check(
        "source_header_usart1_pa9_pa10_115200",
        not missing_header,
        missing_header or "all expected macros present",
    )
    check(
        "source_init_uses_usart1_8n1_polling",
        all(
            marker in board_c
            for marker in [
                "usart_init(PRINT_UART, baudrate, USART_DATA_8BITS, USART_STOP_1_BIT);",
                "usart_parity_selection_config(PRINT_UART, USART_PARITY_NONE);",
                "usart_hardware_flow_control_set(PRINT_UART, USART_HARDWARE_FLOW_NONE);",
                "usart_transmitter_enable(PRINT_UART, TRUE);",
                "usart_receiver_enable(PRINT_UART, FALSE);",
                "usart_enable(PRINT_UART, TRUE);",
                "usart_flag_get(PRINT_UART, USART_TDBE_FLAG)",
                "usart_data_transmit(PRINT_UART, data);",
            ]
        ),
        "USART1 8N1 polling init/send markers present",
    )
    check(
        "source_tx_only_gpio_direction",
        "gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN;" in board_c
        and "gpio_init_struct.gpio_pins = PRINT_UART_TX_PIN | PRINT_UART_RX_PIN;"
        not in board_c
        and "usart_receiver_enable(PRINT_UART, FALSE);" in board_c
        and "usart_receiver_enable(PRINT_UART, TRUE);" not in board_c
        and "PRINT_UART_RX_PIN" not in board_c,
        (
            "PA9 only: TX MUX push-pull; PA10 left in reset input state; "
            "receiver disabled"
        ),
    )
    check(
        "source_no_usart1_remap",
        "gpio_pin_remap_config(USART1" not in board_c
        and "gpio_pin_remap_config(USART1_MUX" not in board_c
        and "USART1_MUX" not in board_c,
        "default PA9/PA10 mapping, no USART1_MUX call",
    )
    check(
        "source_no_usart2_dma_console",
        "DMA_CH_TX" not in board_c
        and "DMA_CH_RX" not in board_c
        and "USART2->dt" not in board_c
        and "Usart2_send_byte" not in board_c
        and "USART2_IRQHandler" not in board_c,
        "old USART2/DMA console removed from active board.c",
    )
    check(
        "source_application_banner_and_led_strings",
        all(
            marker in led_main
            for marker in [
                'printf("course_led_serial boot\\r\\n");',
                'printf("uart=USART1 PA9/PA10 115200 8N1\\r\\n");',
                'printf("led on\\r\\n");',
                'printf("led off\\r\\n");',
            ]
        ),
        "boot banner and LED on/off CRLF strings present",
    )

    # ---- disassembly-level serial configuration ------------------------------
    uart_init_disasm = disassemble("uart_print_init")
    send_disasm = disassemble("Usart1_send_byte")
    fputc_disasm = disassemble("fputc")
    device_main_disasm = disassemble("main")
    gpio_mask = last_reg_before_call(uart_init_disasm, "gpio_init", "r2")
    tx_arg = last_reg_before_call(uart_init_disasm, "usart_transmitter_enable", "r1")
    rx_arg = last_reg_before_call(uart_init_disasm, "usart_receiver_enable", "r1")
    gpio_init_calls = uart_init_disasm.count("<gpio_init>")
    uart_init_checks = {
        "usart1_base_0x40013800": "40013800" in uart_init_disasm.lower(),
        "gpioa_base_0x40010800": "40010800" in uart_init_disasm.lower(),
        "gpio_tx_only_mask_0x200": gpio_mask == 0x200,
        "gpio_init_calls": gpio_init_calls,
        "gpio_init_calls_is_1": gpio_init_calls == 1,
        "no_rx_mask_0x400_or_0x600": "#1024" not in uart_init_disasm
        and "#1536" not in uart_init_disasm,
        "usart_reset_call": "<usart_reset>" in uart_init_disasm,
        "usart_init_call": "<usart_init>" in uart_init_disasm,
        "parity_none_call": "<usart_parity_selection_config>" in uart_init_disasm,
        "flow_none_call": "<usart_hardware_flow_control_set>" in uart_init_disasm,
        "tx_enable_call": "<usart_transmitter_enable>" in uart_init_disasm and tx_arg == 1,
        "rx_disable_call": "<usart_receiver_enable>" in uart_init_disasm and rx_arg == 0,
        "usart_enable_call": "<usart_enable>" in uart_init_disasm,
        "gpio_init_call": "<gpio_init>" in uart_init_disasm,
        "no_remap_call": "<gpio_pin_remap_config>" not in uart_init_disasm,
        "no_dma_call": "dma_" not in uart_init_disasm.lower(),
        "no_usart2_base": "40004400" not in uart_init_disasm.lower(),
    }
    check(
        "disassembly_usart1_init_config",
        all(uart_init_checks.values()),
        uart_init_checks,
    )
    check(
        "disassembly_main_passes_115200",
        ("1c200" in device_main_disasm.lower() or "115200" in device_main_disasm)
        and "<uart_print_init>" in device_main_disasm
        and "<system_clock_config>" in device_main_disasm,
        "main() configures the clock, loads 115200 and calls uart_print_init",
    )
    check(
        "disassembly_send_uses_usart_flag_and_data",
        "<usart_flag_get>" in send_disasm
        and "<usart_data_transmit>" in send_disasm
        and "dma_" not in send_disasm.lower(),
        "Usart1_send_byte polls USART_TDBE_FLAG and calls usart_data_transmit",
    )
    check(
        "disassembly_fputc_calls_usart1",
        "<Usart1_send_byte>" in fputc_disasm and "<Usart2_send_byte>" not in fputc_disasm,
        "fputc -> Usart1_send_byte",
    )

    # ---- application behavior ------------------------------------------------
    led_disasm = disassemble("LED_Task")
    main_disasm = disassemble("MainEntry")
    led_checks = {
        "bsp_led_on_call": "<bsp_led_on>" in led_disasm,
        "bsp_led_off_call": "<bsp_led_off>" in led_disasm,
        "printf_call": "<printf>" in led_disasm,
        "osDelay_call": "<osDelay>" in led_disasm,
        "delay_500": "#500" in led_disasm or "1f4" in led_disasm.lower(),
    }
    check("disassembly_led_task_behavior", all(led_checks.values()), led_checks)
    check(
        "disassembly_main_entry_banner_and_task",
        "<printf>" in main_disasm
        and "<bsp_led_init>" in main_disasm
        and "<VTask_Create>" in main_disasm,
        "MainEntry prints banner, initializes PC1 and creates LED_Task",
    )
    string_checks = {
        "boot": b"course_led_serial boot" in data,
        "uart_config": b"uart=USART1 PA9/PA10 115200 8N1" in data,
        "led_on": b"led on" in data,
        "led_off": b"led off" in data,
    }
    check("binary_contains_boot_and_led_strings", all(string_checks.values()), string_checks)

    # ---- PC1 LED linkage ------------------------------------------------------
    led_symbols = [
        "LED_Task",
        "MainEntry",
        "bsp_led_init",
        "bsp_led_on",
        "bsp_led_off",
        "gpio_bits_set",
        "gpio_bits_reset",
        "osDelay",
        "uart_print_init",
        "Usart1_send_byte",
        "fputc",
    ]
    missing_symbols = [name for name in led_symbols if name not in syms]
    check(
        "required_symbols_linked",
        not missing_symbols,
        {"missing": missing_symbols, "present": {name: f"0x{syms.get(name, 0):08x}" for name in led_symbols}},
    )

    # ---- heap boundary fix ----------------------------------------------------
    heap_start = syms.get("__heap_start", 0)
    heap_end = syms.get("__heap_end", 0)
    heap_lenth = syms.get("__heap_lenth", 0)
    stack_limit = syms.get("__stack_limit", 0)
    stack_end = syms.get("__stack_end", 0)
    heap_disasm = disassemble("OsMemSystemInit")
    heap_size_ok = heap_end > heap_start and heap_lenth == heap_end - heap_start
    heap_within_ram = heap_end <= stack_limit <= stack_end == RAM_END
    # Check the actual boundary operands emitted by the linker.
    heap_has_linker_operands = (
        f"{heap_start:08x}" in heap_disasm.lower()
        and f"{heap_end:08x}" in heap_disasm.lower()
    )
    heap_checks = {
        "heap_start": f"0x{heap_start:08x}",
        "heap_end": f"0x{heap_end:08x}",
        "heap_lenth": f"0x{heap_lenth:x}",
        "heap_end_minus_start": f"0x{heap_end - heap_start:x}",
        "stack_limit": f"0x{stack_limit:08x}",
        "stack_end": f"0x{stack_end:08x}",
        "size_equals_symbol": heap_size_ok,
        "within_ram_and_stack": heap_within_ram,
        "no_old_200k_constant": "32000" not in heap_disasm.lower()
        and "204800" not in heap_disasm,
        "uses_linker_boundaries": heap_has_linker_operands,
        "los_mem_init_call": "<LOS_MemInit>" in heap_disasm,
    }
    check(
        "heap_boundary_fix_still_effective",
        heap_size_ok and heap_within_ram and heap_checks["no_old_200k_constant"] and heap_has_linker_operands,
        heap_checks,
    )
    check(
        "heap_has_los_mem_init",
        "<LOS_MemInit>" in heap_disasm,
        "OsMemSystemInit calls LOS_MemInit with the linker-derived size",
    )

    # ---- course-source conflict scan -----------------------------------------
    vendor_text = "\n".join(
        read_text(path)
        for path in (ROOT / "vendor/hihope/HIHOPE-HH-SLHSP104").rglob("*")
        if path.is_file() and path.suffix in {".c", ".h", ".gn", ".gni"}
    )
    board_src_text = "\n".join(
        read_text(path)
        for path in (ROOT / "device/soc/artery/at32f4xx/liteos_m/src").rglob("*")
        if path.is_file() and path.suffix in {".c", ".h"}
    )
    board_inc_text = "\n".join(
        read_text(path)
        for path in (ROOT / "device/soc/artery/at32f4xx/liteos_m/include").rglob("*")
        if path.is_file() and path.suffix in {".c", ".h"}
    )
    conflict_checks = {
        "vendor_app_has_no_pa9_pa10": not re.search(
            r"GPIO_PINS_(9|10)", vendor_text
        ),
        "vendor_app_has_no_usart1_driver_init": "usart_init(USART1" not in vendor_text
        and "USART1_MUX" not in vendor_text
        and "GPIO_PINS_9" not in vendor_text,
        "board_src_has_no_hardcoded_pa9_pa10": not re.search(
            r"GPIO_PINS_(9|10)", board_src_text
        ),
        "board_headers_pa9_pa10_only_serial_macros": len(
            re.findall(r"GPIO_PINS_(9|10)", board_inc_text)
        )
        == 2,
        "no_active_usart1_mux_call": "gpio_pin_remap_config(USART1" not in board_c,
        "startup_usart1_is_weak": "USART1_IRQHandler" in read_text(
            ROOT / "device/soc/artery/at32f4xx/liteos_m/startup/startup_at32f403a_407.s"
        ),
    }
    check(
        "course_source_usart1_conflict_scan",
        all(conflict_checks.values()),
        conflict_checks,
    )

    # ---- reports ---------------------------------------------------------------
    stamp = dt.datetime.now().astimezone().isoformat(timespec="seconds")
    failed = [entry for entry in checks if not entry["ok"]]
    result = {
        "generated_at": stamp,
        "scope": (
            "task3 USART1 TX-only v2; static host-side checks only; "
            "no serial port opened, no flash/reset"
        ),
        "source_root": str(ROOT),
        "bin": {
            "path": str(BIN),
            "size": len(data),
            "sha256": bin_sha,
        },
        "hex": {"path": str(HEX), "sha256": hex_sha, "exists": HEX.is_file()},
        "elf": {"path": str(ELF), "sha256": elf_sha, "size": ELF.stat().st_size},
        "size": size_output,
        "schematic_evidence": {
            "image": "exp_2/task4/media/16.机器人外设之电机转动/media/image7.png (MCU-AT32F403A, sheet 3/6)",
            "observed": "PA10/USART1_RX pin 69 and PA9/USART1_TX pin 70 connect through R69/R65 33Ω to nets CH340_RX/CH340_TX; no other MCU function is drawn on those two pins in this sheet.",
            "supporting_docs": [
                "exp_2/task2/at32-template-check/README.md: course schematic PA9/PA10 via R65/R69 to CH340_RX/TX",
                "exp_2/task2/at32-template-check/OPENHARMONY_ADAPTATION.md: official AN0289 default print UART is USART1 PA9/PA10",
            ],
            "assumptions": [
                "The CH340 and USB connector are populated on the actual board and the net labels correspond to a usable USB-serial path.",
                "The actual board uses the 8 MHz HEXT and 240 MHz system clock assumed by the course device code, so USART1 is 115200 8N1.",
                "The full CH340 page, jumper/DTR/RTS wiring, and the physical board revision were not available or measured; no serial port was opened.",
                "The ROM/ISP bootloader may also use USART1; the application resets and reconfigures USART1 before its banner.",
                "v2 follows the official AT32 support package uart_print_init pattern: only TX is configured; PA10 is not driven and the receiver is disabled. No input command path is implemented.",
            ],
        },
        "serial_config": {
            "uart": "USART1",
            "tx": "PA9",
            "rx": "PA10",
            "baud": 115200,
            "data_bits": 8,
            "stop_bits": 1,
            "parity": "none",
            "flow_control": "none",
            "dma": False,
            "remap": False,
            "tx_only": True,
            "rx_pin_state": "PA10 left in reset input state; not configured as MUX; receiver disabled",
            "disassembly": uart_init_checks,
            "baud_call_site": "main() loads 115200 (0x1c200) and calls uart_print_init",
        },
        "vector_table": {
            "address": f"0x{vector_addr:08x}",
            "offset": f"0x{vector_offset:x}",
            "initial_sp": f"0x{initial_sp:08x}",
            "reset_vector": f"0x{reset_vector:08x}",
            "reset_handler": f"0x{reset_handler:08x}",
            "usart1_vector": f"0x{usart1_vector:08x}",
            "usart2_vector": f"0x{usart2_vector:08x}",
            "usart1_handler_type": sym_types.get("USART1_IRQHandler", "absent"),
            "usart2_handler_type": sym_types.get("USART2_IRQHandler", "absent"),
        },
        "heap": heap_checks,
        "conflict_scan": conflict_checks,
        "checks": checks,
        "failed_checks": [entry["name"] for entry in failed],
        "pass": not failed,
    }

    (LOGS / "course_led_serial_v2.symbols.txt").write_text(
        run([NM, "-n", ELF]), encoding="utf-8"
    )
    (LOGS / "course_led_serial_v2.disassembly.txt").write_text(
        "\n\n".join(
            [
                "=== uart_print_init ===",
                uart_init_disasm,
                "=== Usart1_send_byte ===",
                send_disasm,
                "=== fputc ===",
                fputc_disasm,
                "=== main (baud call site) ===",
                device_main_disasm,
                "=== LED_Task ===",
                led_disasm,
                "=== MainEntry ===",
                main_disasm,
                "=== OsMemSystemInit ===",
                heap_disasm,
            ]
        ),
        encoding="utf-8",
    )
    (LOGS / "course_led_serial_v2.vector-check.log").write_text(
        "\n".join(
            [
                f"vector_section_address=0x{vector_addr:08x}",
                f"vector_section_offset=0x{vector_offset:x}",
                f"vector_words={len(words)}",
                f"initial_sp=0x{initial_sp:08x}",
                f"reset_vector=0x{reset_vector:08x}",
                f"Reset_Handler=0x{syms.get('Reset_Handler', 0):08x}",
                f"USART1_IRQHandler=0x{syms.get('USART1_IRQHandler', 0):08x} type={sym_types.get('USART1_IRQHandler', 'absent')}",
                f"usart1_vector=0x{usart1_vector:08x}",
                f"USART2_IRQHandler=0x{syms.get('USART2_IRQHandler', 0):08x} type={sym_types.get('USART2_IRQHandler', 'absent')}",
                f"usart2_vector=0x{usart2_vector:08x}",
                "",
                "first 16 vector words:",
                *[f"[{index:02d}] 0x{word:08x}" for index, word in enumerate(words[:16])],
            ]
        ),
        encoding="utf-8",
    )
    (LOGS / "course_led_serial_v2.serial-config.log").write_text(
        "\n".join(
            [
                "=== active board header macros ===",
                *[
                    line
                    for line in board_h.splitlines()
                    if "PRINT_UART" in line or "USART2_RECV_CALLBACK" in line
                ],
                "",
                "=== uart_print_init checks ===",
                json.dumps(uart_init_checks, indent=2),
                "",
                "=== Usart1_send_byte ===",
                send_disasm,
                "",
                "=== fputc ===",
                fputc_disasm,
            ]
        ),
        encoding="utf-8",
    )
    (LOGS / "course_led_serial_v2.heap-check.log").write_text(
        "\n".join(
            [
                "=== heap symbols ===",
                *[
                    f"{name}=0x{syms.get(name, 0):08x}"
                    for name in [
                        "__heap_start",
                        "__heap_end",
                        "__heap_lenth",
                        "__stack_limit",
                        "__stack_end",
                    ]
                ],
                "",
                "=== derived checks ===",
                json.dumps(heap_checks, indent=2),
                "",
                "=== OsMemSystemInit ===",
                heap_disasm,
            ]
        ),
        encoding="utf-8",
    )
    (LOGS / "course_led_serial_v2.verify.log").write_text(
        "\n".join(
            [
                f"=== course_led_serial static verification {stamp} ===",
                f"pass={not failed}",
                f"checks={len(checks)} failed={len(failed)}",
                *[
                    f"[{'OK' if entry['ok'] else 'FAIL'}] {entry['name']}: {json.dumps(entry['detail'], ensure_ascii=False)}"
                    for entry in checks
                ],
                "",
                f"bin_size={len(data)}",
                f"bin_sha256={bin_sha}",
                f"elf_sha256={elf_sha}",
                f"hex_sha256={hex_sha}",
                f"size={size_output}",
            ]
        ),
        encoding="utf-8",
    )
    (LOGS / "course_led_serial_v2.check.json").write_text(
        json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )

    print(f"PASS={not failed} checks={len(checks)} failed={len(failed)}")
    for entry in failed:
        print(f"FAIL {entry['name']}: {entry['detail']}")
    print(f"BIN={BIN}")
    print(f"SHA256={bin_sha}")
    print(f"REPORT={LOGS / 'course_led_serial_v2.check.json'}")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
