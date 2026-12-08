#!/usr/bin/env python3
"""Static verification of Task 8 firmware variants.

This script only reads the isolated build tree and ELF/BIN files.  It never
opens a serial port, resets the board, or writes to ~/ohos or the course
attachments.  Results are written to exp_3/task8/logs.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import re
import subprocess
import tempfile
from pathlib import Path

TOOLS = Path("/home/chest/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin")
NM = TOOLS / "arm-none-eabi-nm"
OBJDUMP = TOOLS / "arm-none-eabi-objdump"
OBJCOPY = TOOLS / "arm-none-eabi-objcopy"
READELF = TOOLS / "arm-none-eabi-readelf"
SIZE = TOOLS / "arm-none-eabi-size"

FLASH_BASE = 0x08000000
RAM_END = 0x20018000
FLASH_SIZE = 0x40000

VARIANTS = {
    "task8_delay": {
        "banner": b"general-wait",
        "forbidden": [b"[Mutex Test]", b"[Message Test]", b"[Semp Test]",
                      b"[Chassis]"],
        "entry": "DelayTestTask",
        "demo_func": "rtosv2_delay_main",
        "extra_symbols": ["rtosv2_delay_main"],
        "calls": {
            "rtosv2_delay_main": [
                "printf", "osKernelGetTickFreq", "osKernelGetTickCount",
                "osDelay", "osDelayUntil",
            ],
        },
        "strings": [
            b"[Delay Test] number of kernel ticks per second",
            b"[Delay Test] osDelay",
            b"[Delay Test] osDelayUntil",
            b"[Delay Test] general-wait demo done.",
        ],
    },
    "task8_thread": {
        "banner": b"thread-management",
        "forbidden": [b"[Mutex Test]", b"[Message Test]", b"[Semp Test]",
                      b"[Chassis]"],
        "entry": "ThreadTestTask",
        "demo_func": "rtosv2_thread_main",
        "extra_symbols": ["rtosv2_thread_main", "rtosv2_thread_worker"],
        "calls": {
            "rtosv2_thread_main": [
                "osThreadNew", "osThreadGetId", "osThreadGetState",
                "osThreadGetPriority", "osThreadGetStackSize",
                "osThreadGetStackSpace", "osThreadGetCount", "osThreadSuspend",
                "osThreadResume", "osThreadSetPriority", "osThreadYield",
                "osThreadTerminate", "printf", "Task8ThreadName", "Task8DelayMs",
            ],
            "rtosv2_thread_worker": ["printf", "Task8DelayMs"],
            "Task8ThreadName": ["osThreadGetName"],
            "Task8DelayMs": ["osDelay", "Task8MsToTicks"],
            "Task8MsToTicks": ["osKernelGetTickFreq"],
        },
        "strings": [
            b"[Thread Test] worker started",
            b"[Thread Test] osThreadSuspend",
            b"[Thread Test] osThreadResume",
            b"[Thread Test] osThreadSetPriority",
            b"[Thread Test] thread-management demo done.",
        ],
    },
    "task8_mutex": {
        "banner": b"mutex",
        "forbidden": [b"[Message Test]", b"[Semp Test]", b"[Chassis]"],
        "entry": "MutexTestTask",
        "demo_func": "rtosv2_mutex_main",
        "extra_symbols": ["rtosv2_mutex_main", "number_thread", "newThread"],
        "calls": {
            "rtosv2_mutex_main": [
                "osMutexNew", "osMutexAcquire", "osMutexGetOwner",
                "osMutexRelease", "osMutexDelete",
                "osThreadTerminate", "Task8DelayMs", "printf",
            ],
            "number_thread": [
                "osMutexAcquire", "osMutexRelease", "osThreadGetId",
                "Task8ThreadName", "printf", "Task8DelayMs",
            ],
            "newThread": ["osThreadNew", "printf"],
            "Task8ThreadName": ["osThreadGetName"],
            "Task8DelayMs": ["osDelay", "Task8MsToTicks"],
            "Task8MsToTicks": ["osKernelGetTickFreq"],
        },
        "strings": [
            b"[Mutex Test]osMutexNew, create mutex success.",
            b"gets an even value",
            b"gets an odd value",
            b"[Mutex Test]mutex demo done.",
        ],
    },
    "task8_msgq": {
        "banner": b"message-queue",
        "forbidden": [b"[Mutex Test]", b"[Semp Test]", b"[Chassis]"],
        "entry": "MessageTestTask",
        "demo_func": "rtosv2_msgq_main",
        "extra_symbols": ["rtosv2_msgq_main", "sender_thread",
                          "receiver_thread", "newThread"],
        "calls": {
            "rtosv2_msgq_main": [
                "osMessageQueueNew", "osMessageQueueGetCapacity",
                "osMessageQueueGetMsgSize", "osMessageQueueGetCount",
                "osMessageQueueGetSpace", "osMessageQueueDelete",
                "osThreadTerminate", "Task8DelayMs", "printf",
            ],
            "sender_thread": [
                "osMessageQueuePut", "osThreadGetId", "Task8ThreadName",
                "printf", "Task8DelayMs",
            ],
            "receiver_thread": [
                "osMessageQueueGet", "Task8ThreadName", "printf",
                "Task8DelayMs",
            ],
            "newThread": ["osThreadNew", "printf"],
            "Task8ThreadName": ["osThreadGetName"],
            "Task8DelayMs": ["osDelay", "Task8MsToTicks"],
            "Task8MsToTicks": ["osKernelGetTickFreq"],
        },
        "strings": [
            b"[Message Test] osMessageQueueNew success",
            b"[Message Test] osMessageQueueGetCapacity",
            b"by message queue.",
            b"[Message Test] message-queue demo done.",
        ],
    },
    "task8_semaphore": {
        "banner": b"semaphore",
        "forbidden": [b"[Mutex Test]", b"[Message Test]", b"[Chassis]"],
        "entry": "SempTestTask",
        "demo_func": "rtosv2_semp_main",
        "extra_symbols": ["rtosv2_semp_main", "worker_thread", "newThread"],
        "calls": {
            "rtosv2_semp_main": [
                "osSemaphoreNew", "osSemaphoreGetCount", "osSemaphoreDelete",
                "osThreadTerminate", "osThreadGetCount",
                "Task8DelayMs", "printf",
            ],
            "worker_thread": [
                "osSemaphoreAcquire", "osSemaphoreRelease",
                "osSemaphoreGetCount", "osThreadGetId", "Task8ThreadName",
                "printf", "Task8DelayMs",
            ],
            "newThread": ["osThreadNew", "printf"],
            "Task8ThreadName": ["osThreadGetName"],
            "Task8DelayMs": ["osDelay", "Task8MsToTicks"],
            "Task8MsToTicks": ["osKernelGetTickFreq"],
        },
        "strings": [
            b"[Semp Test] osSemaphoreNew(%d, %d) success",
            b"GOT a machine!",
            b"RETURN a machine!",
            b"[Semp Test] semaphore demo done.",
        ],
    },
    "task8_chassis": {
        "banner": b"chassis-scheduler",
        "forbidden": [b"[Mutex Test]", b"[Message Test]", b"[Semp Test]"],
        "entry": "ChassisTestTask",
        "demo_func": "rtosv2_chassis_main",
        "extra_symbols": [
            "rtosv2_chassis_main", "ChassisProducer", "ChassisWorker",
            "ChassisMonitor", "ChassisCreateThread",
        ],
        "calls": {
            "rtosv2_chassis_main": [
                "osMessageQueueNew", "osSemaphoreNew", "osMutexNew",
                "osThreadTerminate", "osMessageQueueDelete",
                "osSemaphoreDelete", "osMutexDelete", "osMessageQueueGetCount",
                "osMessageQueueGetCapacity", "osMessageQueueGetMsgSize",
                "osSemaphoreGetCount", "Task8DelayMs", "printf",
            ],
            "ChassisProducer": [
                "osKernelGetTickCount", "osMessageQueuePut", "osDelayUntil",
                "printf", "Task8MsToTicks",
            ],
            "ChassisWorker": [
                "osMessageQueueGet", "osSemaphoreAcquire", "osSemaphoreRelease",
                "osMutexAcquire", "osMutexRelease", "Task8DelayMs", "printf",
            ],
            "ChassisMonitor": [
                "osMutexAcquire", "osMutexRelease", "osMessageQueueGetCount",
                "osMessageQueueGetCapacity", "osSemaphoreGetCount",
                "osThreadGetCount", "Task8DelayMs", "printf",
            ],
            "ChassisCreateThread": ["osThreadNew", "printf"],
            "Task8DelayMs": ["osDelay", "Task8MsToTicks"],
            "Task8MsToTicks": ["osKernelGetTickFreq"],
        },
        "strings": [
            b"[Chassis] producer start",
            b"[Chassis] monitor t=",
            b"[Chassis] summary executed=",
            b"[Chassis] chassis-scheduler demo done.",
        ],
    },
}


def run(args: list[object]) -> str:
    completed = subprocess.run(
        [str(arg) for arg in args],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    if completed.returncode != 0:
        raise RuntimeError(
            f"command failed: {' '.join(str(arg) for arg in args)}\n"
            f"{completed.stdout}"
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


def parse_nm(elf: Path) -> tuple[dict[str, int], dict[str, str]]:
    addresses: dict[str, int] = {}
    types: dict[str, str] = {}
    for line in run([NM, "-n", elf]).splitlines():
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


def disassemble(elf: Path, name: str) -> str:
    return run([OBJDUMP, "-d", f"--disassemble={name}", elf])


def parse_vector_section(elf: Path) -> tuple[int, int, bytes]:
    header = run([READELF, "-SW", elf])
    match = re.search(
        r"\.isr_vector\s+\w+\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)",
        header,
    )
    if not match:
        raise RuntimeError("cannot locate .isr_vector in readelf output")
    address, offset, size = (int(value, 16) for value in match.groups())
    with tempfile.TemporaryDirectory(prefix="task8-vector-") as temp_dir:
        path = Path(temp_dir) / "isr_vector.bin"
        run([OBJCOPY, "--dump-section", f".isr_vector={path}", elf])
        data = path.read_bytes()
    if len(data) != size:
        raise RuntimeError(f"vector size mismatch: readelf={size} dump={len(data)}")
    return address, offset, data


def last_reg_before_call(disasm: str, symbol: str, register: str) -> int | None:
    lines = disasm.splitlines()
    for index, line in enumerate(lines):
        if f"<{symbol}>" not in line:
            continue
        for previous in reversed(lines[max(0, index - 10):index]):
            match = re.search(rf"\b{register}, #(0x[0-9a-fA-F]+|\d+)", previous)
            if match:
                return int(match.group(1), 0)
    return None


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--variant", required=True, choices=sorted(VARIANTS))
    parser.add_argument("--bin", required=True, type=Path)
    parser.add_argument("--elf", required=True, type=Path)
    parser.add_argument("--hex", required=True, type=Path)
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--out-dir", required=True, type=Path)
    args = parser.parse_args()

    info = VARIANTS[args.variant]
    root = args.root
    out_dir = args.out_dir
    out_dir.mkdir(parents=True, exist_ok=True)

    bin_path: Path = args.bin
    elf_path: Path = args.elf
    hex_path: Path = args.hex
    if not bin_path.is_file() or not elf_path.is_file():
        raise SystemExit(f"missing BIN/ELF: {bin_path} / {elf_path}")

    data = bin_path.read_bytes()
    bin_sha = sha256(bin_path)
    elf_sha = sha256(elf_path)
    hex_sha = sha256(hex_path) if hex_path.is_file() else ""
    size_output = run([SIZE, elf_path]).strip()
    syms, sym_types = parse_nm(elf_path)
    vector_addr, vector_offset, vector_data = parse_vector_section(elf_path)
    words = [
        int.from_bytes(vector_data[index:index + 4], "little")
        for index in range(0, len(vector_data) - 3, 4)
    ]
    initial_sp = words[0]
    reset_vector = words[1]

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
        "image_fits_256k_flash",
        len(data) <= FLASH_SIZE,
        f"{len(data)} bytes <= {FLASH_SIZE} bytes",
    )

    # ---- source configuration -------------------------------------------------
    board_h = read_text(
        root / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
    )
    board_c = read_text(
        root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
    )
    target_h = read_text(
        root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
    )
    demo_src = read_text(
        root
        / "vendor/hihope/HIHOPE-HH-SLHSP104/demo"
        / args.variant
        / f"{args.variant}.c"
    )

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
        "PA9 only: TX MUX push-pull; PA10 left in reset input state; receiver disabled",
    )
    check(
        "source_no_usart1_remap",
        "gpio_pin_remap_config(USART1" not in board_c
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
        "source_heap_size_from_linker",
        "((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))" in target_h
        and "200*1024" not in target_h,
        "LOSCFG_SYS_HEAP_SIZE derives from linker boundaries; no 200*1024",
    )

    # ---- disassembly-level serial configuration ------------------------------
    uart_init_disasm = disassemble(elf_path, "uart_print_init")
    send_disasm = disassemble(elf_path, "Usart1_send_byte")
    fputc_disasm = disassemble(elf_path, "fputc")
    device_main_disasm = disassemble(elf_path, "main")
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
        "tx_enable_call": "<usart_transmitter_enable>" in uart_init_disasm
        and tx_arg == 1,
        "rx_disable_call": "<usart_receiver_enable>" in uart_init_disasm
        and rx_arg == 0,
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
        "<Usart1_send_byte>" in fputc_disasm
        and "<Usart2_send_byte>" not in fputc_disasm,
        "fputc -> Usart1_send_byte",
    )

    # ---- heap boundary fix ----------------------------------------------------
    heap_start = syms.get("__heap_start", 0)
    heap_end = syms.get("__heap_end", 0)
    heap_lenth = syms.get("__heap_lenth", 0)
    stack_limit = syms.get("__stack_limit", 0)
    stack_end = syms.get("__stack_end", 0)
    heap_disasm = disassemble(elf_path, "OsMemSystemInit")
    heap_size_ok = heap_end > heap_start and heap_lenth == heap_end - heap_start
    heap_within_ram = heap_end <= stack_limit <= stack_end == RAM_END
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
        "heap_boundary_fix_effective",
        heap_size_ok and heap_within_ram
        and heap_checks["no_old_200k_constant"] and heap_has_linker_operands,
        heap_checks,
    )

    # ---- demo-specific symbols and calls -------------------------------------
    entry = info["entry"]
    demo_func = info["demo_func"]
    required = ["main", "uart_print_init", "Usart1_send_byte", "fputc",
                "OsMemSystemInit", "LOS_MemInit", entry, demo_func]
    required += list(info["extra_symbols"])
    missing_symbols = [name for name in required if name not in syms]
    check(
        "required_symbols_linked",
        not missing_symbols,
        {
            "missing": missing_symbols,
            "present": {
                name: f"0x{syms.get(name, 0):08x}" for name in required
            },
        },
    )

    call_checks: dict[str, dict[str, bool]] = {}
    for function, expected_calls in info["calls"].items():
        function_disasm = disassemble(elf_path, function)
        call_checks[function] = {
            f"calls_{name}": f"<{name}>" in function_disasm
            for name in expected_calls
        }
        call_checks[function]["function_present"] = f"<{function}>" in function_disasm
    check(
        "demo_api_calls_in_disassembly",
        all(all(values.values()) for values in call_checks.values()),
        call_checks,
    )

    # ---- strings and variant isolation ---------------------------------------
    string_checks = {
        marker.decode("ascii", "replace"): marker in data
        for marker in info["strings"]
    }
    check(
        "binary_contains_demo_strings",
        all(string_checks.values()),
        string_checks,
    )
    check(
        "binary_contains_variant_banner",
        info["banner"] in data,
        info["banner"].decode("ascii", "replace"),
    )
    forbidden_present = [
        marker.decode("ascii", "replace")
        for marker in info["forbidden"]
        if marker in data
    ]
    check(
        "other_demo_markers_absent",
        not forbidden_present,
        forbidden_present or "no other demo log prefix present",
    )

    # ---- source-level traceability -------------------------------------------
    source_markers = [
        '#include "task8_common.h"',
        "APP_FEATURE_INIT(",
        f"void {demo_func}(",
    ]
    missing_source = [marker for marker in source_markers if marker not in demo_src]
    check(
        "demo_source_markers_present",
        not missing_source,
        missing_source or "source includes common helpers and APP_FEATURE_INIT",
    )

    # ---- reports --------------------------------------------------------------
    stamp = dt.datetime.now().astimezone().isoformat(timespec="seconds")
    failed = [entry for entry in checks if not entry["ok"]]
    result = {
        "generated_at": stamp,
        "scope": (
            f"{args.variant} static host-side checks only; no serial port opened, "
            "no flash/reset, no hardware access"
        ),
        "source_root": str(root),
        "demo_source": str(
            root
            / "vendor/hihope/HIHOPE-HH-SLHSP104/demo"
            / args.variant
            / f"{args.variant}.c"
        ),
        "bin": {
            "path": str(bin_path),
            "size": len(data),
            "sha256": bin_sha,
        },
        "hex": {"path": str(hex_path), "sha256": hex_sha, "exists": hex_path.is_file()},
        "elf": {"path": str(elf_path), "sha256": elf_sha,
                "size": elf_path.stat().st_size},
        "size": size_output,
        "symbols": {
            name: f"0x{syms.get(name, 0):08x}" for name in required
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
            "rx_pin_state": (
                "PA10 left in reset input state; not configured as MUX; "
                "receiver disabled"
            ),
            "disassembly": uart_init_checks,
        },
        "heap": heap_checks,
        "checks": checks,
        "failed_checks": [entry["name"] for entry in failed],
        "pass": not failed,
    }

    (out_dir / f"{args.variant}.symbols.txt").write_text(
        run([NM, "-n", elf_path]), encoding="utf-8"
    )
    disassembly_sections = [
        ("uart_print_init", uart_init_disasm),
        ("Usart1_send_byte", send_disasm),
        ("fputc", fputc_disasm),
        ("main (baud call site)", device_main_disasm),
        ("OsMemSystemInit", heap_disasm),
    ]
    for function in info["calls"]:
        disassembly_sections.append((function, disassemble(elf_path, function)))
    (out_dir / f"{args.variant}.disassembly.txt").write_text(
        "\n\n".join(
            f"=== {title} ===\n{text}"
            for title, text in disassembly_sections
        ),
        encoding="utf-8",
    )
    (out_dir / f"{args.variant}.size.txt").write_text(
        size_output + "\n", encoding="utf-8"
    )
    (out_dir / f"{args.variant}.header.txt").write_text(
        "\n".join(
            [
                f"BIN={bin_path}",
                f"BIN_SIZE={len(data)}",
                f"BIN_SHA256={bin_sha}",
                f"ELF={elf_path}",
                f"ELF_SHA256={elf_sha}",
                f"HEX={hex_path}",
                f"HEX_SHA256={hex_sha}",
                f"VECTOR_ADDRESS=0x{vector_addr:08x}",
                f"VECTOR_OFFSET=0x{vector_offset:x}",
                f"INITIAL_SP=0x{initial_sp:08x}",
                f"RESET_VECTOR=0x{reset_vector:08x}",
                f"RESET_HANDLER=0x{syms.get('Reset_Handler', 0):08x}",
                "",
                size_output,
            ]
        )
        + "\n",
        encoding="utf-8",
    )
    (out_dir / f"{args.variant}.check.json").write_text(
        json.dumps(result, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )
    (out_dir / f"{args.variant}.verify.log").write_text(
        "\n".join(
            [
                f"=== {args.variant} static verification {stamp} ===",
                f"pass={not failed}",
                f"checks={len(checks)} failed={len(failed)}",
                *[
                    f"[{'OK' if entry['ok'] else 'FAIL'}] {entry['name']}: "
                    f"{json.dumps(entry['detail'], ensure_ascii=False)}"
                    for entry in checks
                ],
                "",
                f"bin_size={len(data)}",
                f"bin_sha256={bin_sha}",
                f"elf_sha256={elf_sha}",
                f"hex_sha256={hex_sha}",
                f"size={size_output}",
            ]
        )
        + "\n",
        encoding="utf-8",
    )

    print(f"PASS={not failed} variant={args.variant} checks={len(checks)} "
          f"failed={len(failed)}")
    for entry in failed:
        print(f"FAIL {entry['name']}: {entry['detail']}")
    print(f"BIN={bin_path}")
    print(f"SHA256={bin_sha}")
    print(f"REPORT={out_dir / (args.variant + '.check.json')}")
    return 0 if not failed else 1


if __name__ == "__main__":
    raise SystemExit(main())
