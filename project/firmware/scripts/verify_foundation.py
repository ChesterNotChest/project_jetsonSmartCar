#!/usr/bin/env python3
"""Static verification of the route_car foundation firmware.

Checks use the real ELF (arm-none-eabi-nm/readelf/objdump/objcopy): vector
table entries, ELF entry point, initcall array pointer, strong/weak symbol
bindings, heap linker boundaries, MAP sections and memory budget.  Source
inspection is only supplementary.

Strong EXINT handlers are owned by change 02.  In change 01 they are reported
as status="reserved_for_02" (weak default handler) rather than as implemented.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import shutil
import struct
import sys
import tempfile
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))

import route_car_common as common  # noqa: E402
import route_car_resources as resources  # noqa: E402

PRODUCT = common.PRODUCT
PROJECT_ROOT = common.PROJECT_ROOT

FLASH_BASE = 0x08000000
FLASH_LIMIT = 0x0803F000  # 252 KiB application + two 2 KiB calibration pages
FLASH_TOTAL_END = 0x08040000
FLASH_LIMIT_BYTES = FLASH_LIMIT - FLASH_BASE  # 258048
CALIBRATION_START = 0x0803F000
CALIBRATION_END = 0x08040000
CALIBRATION_PAGE_BYTES = 2048
CALIBRATION_SLOTS = 2
CALIBRATION_REGION = {
    "start": "0x0803f000",
    "end": "0x08040000",
    "start_address": CALIBRATION_START,
    "end_address": CALIBRATION_END,
    "page_bytes": CALIBRATION_PAGE_BYTES,
    "slots": CALIBRATION_SLOTS,
    "page_starts": ["0x0803f000", "0x0803f800"],
}
RAM_BASE = 0x20000000
RAM_SIZE = 96 * 1024
RAM_TOP = RAM_BASE + RAM_SIZE  # 0x20018000, linker _estack

# AT32F403A/Cortex-M4 vector word indices (0-based).
VECTOR_INDICES = {
    "initial_sp": 0,
    "reset": 1,
    "sys_tick": 15,
    "EXINT0_IRQHandler": 16 + 6,
    "EXINT2_IRQHandler": 16 + 8,
    "EXINT9_5_IRQHandler": 16 + 23,
    "USART1_IRQHandler": 16 + 37,
    "EXINT15_10_IRQHandler": 16 + 40,
}
EXINT_HANDLERS = (
    "EXINT0_IRQHandler",
    "EXINT2_IRQHandler",
    "EXINT9_5_IRQHandler",
    "EXINT15_10_IRQHandler",
)
EXPECTED_APP_FEATURE = "RouteCarEntry"

FORBIDDEN_SYMBOL_PATTERNS = (
    r"^MainEntry$",
    r"^LED_Task$",
    r"^bsp_led_(init|on|off|toggle)$",
    r"^rtosv2_",
    r"^Task8",
    r"^Chassis(Producer|Worker|Monitor|TestTask)?$",
    r"^task8_",
)
FORBIDDEN_STRING_MARKERS = (
    b"course_led_serial boot",
    b"led_demo",
    b"[LED Test]",
    b"task8_",
    b"rtosv2_",
)
TEST_HOOK_PATTERNS = (
    r"^route_car_test_",
    r"route_car_test_hook",
    r"ROUTE_CAR_TEST_HOOKS",
    r"ROUTE_CAR_HOST_TEST",
    r"__test_hook",
)
EXPECTED_TEST_HOOK_SYMBOLS = (
    "route_car_test_sampling_set_adc_timeout",
    "route_car_test_sampling_set_adc_raw",
)
# Retained as an explicit legacy label only: phase-01 weak EXINT handlers were
# reported as "reserved_for_02"; the integrated delivery gate now requires all
# four encoder EXINT handlers to be strong, unique and vectored.
LEGACY_PHASE_01_EXINT_STATUS = "reserved_for_02"

# Every integrated module must contribute its real runtime symbols to the ELF.
# This is an ELF symbol-table check (not a source grep): each name must have a
# defined symbol in the linked image.
REQUIRED_MODULE_SYMBOLS = {
    "app": (
        "RouteCarEntry",
    ),
    "platform": (
        "board_init",
        "board_early_park",
        "board_park_motors",
        "board_check_linker_heap",
        "route_car_resources_init",
        "route_car_resources_start",
        "route_car_resources_abort",
        "route_car_modules_init",
        "route_car_calibration_restore",
        "flash_store_init",
        "flash_store_load",
        "flash_store_save",
        "flash_store_info",
        "flash_store_at32_init",
        "calibration_persist_command",
    ),
    "motion": (
        "motor_driver_init",
        "motor_driver_ready",
        "motor_driver_set_pulse",
        "motor_driver_stop",
        "encoder_init",
        "encoder_read_logical",
        "encoder_clear_counts",
        "motion_control_init",
        "motion_control_step",
        "motion_cmd_straight",
        "motion_cmd_turn",
        "motion_cmd_stop",
        "motion_get_pose",
        "motion_get_wheel_state",
        "motion_calibration_submit",
        "calibration_init",
        "calibration_command",
        "calibration_diag_execute",
        "calibration_export_blob",
        "calibration_import_blob",
        "calibration_import_state",
        "calibration_params_valid",
        "route_car_motion_init",
        "route_car_motion_step",
        "wheel_map_is_valid",
        "wheel_signs_valid",
        "wheel_map_encoder_to_logical",
    ),
    "mission": (
        "mission_init",
        "mission_step",
        "mission_get_status",
        "mission_task_active",
        "mission_get_state",
        "mission_on_route_committed",
        "mission_accept_execute",
        "mission_request_stop",
        "route_store_init",
        "route_store_begin",
        "route_store_point",
        "route_store_validate_commit",
        "route_store_commit",
        "route_store_get_active",
        "result_store_init",
        "result_store_begin_run",
        "result_store_finalize",
        "result_store_append_trace",
        "result_store_append_sample",
        "result_store_get_summary",
        "result_store_read_trace_page",
        "result_store_read_sample_page",
        "mission_hal_motion_straight",
        "mission_hal_motion_turn",
        "mission_hal_motion_stop",
        "mission_hal_sample_submit",
        "mission_hal_sample_poll",
        "mission_hal_command_post",
        "mission_hal_command_poll",
        "mission_hal_persist_execute",
        "mission_state_name",
        "mission_fault_name",
    ),
    "serial": (
        "protocol_crc16",
        "protocol_parse_u32",
        "protocol_encode_frame",
        "route_port_now_ms",
        "route_port_rx_read",
        "route_port_uart_write",
        "route_port_tx_control_put",
        "route_port_tx_control_get",
        "route_port_tx_telemetry_put",
        "route_port_calibration_dispatch",
        "route_service_init",
        "route_service_poll",
        "route_service_tx_poll",
        "route_service_feed_byte",
        "route_car_serial_init",
        "route_car_serial_rx_thread_body",
        "route_car_serial_tx_thread_body",
        "route_uart_board_init",
        "route_uart_putchar",
        "uart1_port_ensure_init",
        "uart1_write",
        "uart1_read",
        "USART1_IRQHandler",
    ),
    "sampling": (
        "route_car_sampling_init",
        "route_car_sampling_thread_body",
        "sampling_request",
        "sampling_poll_result",
        "sampling_fault_from_quality",
        "sampling_service_step",
        "sensor_adc_init",
        "sensor_adc_lock_channel",
        "sensor_adc_convert_locked",
        "sensor_adc_unlock",
        "sensor_adc_timer_ensure_init",
        "sensor_adc_delay_us",
        "sensor_mq2_read",
        "sensor_pm25_init",
        "sensor_pm25_force_high",
        "sensor_pm25_read",
    ),
}


def find_tool(name: str) -> Path:
    candidates: list[Path] = []
    for env_key in ("ROUTE_CAR_ARM_BIN", "ARM_TOOLCHAIN_BIN"):
        value = os.environ.get(env_key)
        if value:
            candidates.append(Path(value) / name)
    candidates.append(
        Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin" / name
    )
    which = shutil.which(name)
    if which:
        candidates.append(Path(which))
    for candidate in candidates:
        if candidate.is_file() and os.access(candidate, os.X_OK):
            return candidate
    raise FileNotFoundError(f"required ARM tool not found: {name}")


def run_tool(tool: Path, args: list[str], *, text: bool = True) -> Any:
    completed = common.run_command([str(tool)] + args)
    if completed.returncode != 0:
        raise RuntimeError(
            f"tool failed ({completed.returncode}): {tool} {' '.join(args)}\n"
            + completed.stdout.decode("utf-8", "replace")
        )
    return completed.stdout.decode("utf-8", "replace") if text else completed.stdout


def parse_readelf_sections(text: str) -> dict[str, dict[str, Any]]:
    sections: dict[str, dict[str, Any]] = {}
    pattern = re.compile(
        r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)\s+([0-9a-fA-F]+)"
    )
    for line in text.splitlines():
        match = pattern.match(line)
        if not match:
            continue
        name, stype, addr, offset, size = match.groups()
        rest = line[match.end():].split()
        entry_size = rest[0] if len(rest) > 0 else ""
        flags = rest[1] if len(rest) > 1 else ""
        sections[name] = {
            "type": stype,
            "address": int(addr, 16),
            "offset": int(offset, 16),
            "size": int(size, 16),
            "entry_size": entry_size,
            "flags": flags,
        }
    return sections


def parse_readelf_program_headers(text: str) -> list[dict[str, Any]]:
    headers: list[dict[str, Any]] = []
    pattern = re.compile(
        r"^\s*(\S+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)"
        r"\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)\s+([A-Za-z ]+?)\s+0x([0-9a-fA-F]+)\s*$"
    )
    for line in text.splitlines():
        match = pattern.match(line)
        if not match:
            continue
        ptype, offset, vaddr, paddr, filesz, memsz, flags, align = match.groups()
        headers.append(
            {
                "type": ptype,
                "offset": int(offset, 16),
                "vaddr": int(vaddr, 16),
                "paddr": int(paddr, 16),
                "filesz": int(filesz, 16),
                "memsz": int(memsz, 16),
                "flags": flags.strip(),
                "align": int(align, 16),
            }
        )
    return headers


def _range_overlaps(
    start: int, size: int, region_start: int, region_end: int
) -> bool:
    if size <= 0:
        return False
    end = start + size
    return start < region_end and end > region_start


def check_flash_layout(
    *,
    elf_sections: dict[str, dict[str, Any]],
    program_headers: list[dict[str, Any]],
    map_sections: dict[str, dict[str, Any]],
    symbols: dict[str, int],
    bin_size: int,
    flash_base: int = FLASH_BASE,
    flash_limit: int = FLASH_LIMIT,
    calibration_start: int = CALIBRATION_START,
    calibration_end: int = CALIBRATION_END,
    total_flash_end: int = FLASH_TOTAL_END,
) -> dict[str, Any]:
    """Verify the 252 KiB flash image, segment LMAs and calibration reserve.

    Every file-backed LOAD segment, every ALLOC ELF section and every
    file-backed MAP section must stay inside [flash_base, flash_limit); nothing
    may enter or overlap [calibration_start, calibration_end).  The linker
    symbols __calibration_start/__calibration_end and _flash_end must exist and
    match the reserved region / limit.
    """
    checks: dict[str, bool] = {}
    details: dict[str, Any] = {}

    calibration_start_sym = symbols.get("__calibration_start")
    calibration_end_sym = symbols.get("__calibration_end")
    flash_end_sym = symbols.get("_flash_end")
    calibration_symbols_present = (
        calibration_start_sym is not None and calibration_end_sym is not None
    )
    checks["calibration_symbols_present"] = calibration_symbols_present
    checks["calibration_symbols_match_reserved_region"] = (
        calibration_start_sym == calibration_start
        and calibration_end_sym == calibration_end
    )
    checks["flash_end_symbol_present"] = flash_end_sym is not None
    checks["flash_end_symbol_within_limit"] = (
        flash_end_sym is not None
        and flash_base <= flash_end_sym <= flash_limit
    )
    checks["bin_within_252k_limit"] = (
        0 < bin_size <= (flash_limit - flash_base)
    )

    lma_violations: list[dict[str, Any]] = []
    out_of_bounds_segments: list[dict[str, Any]] = []
    for index, segment in enumerate(program_headers):
        if segment.get("type") != "LOAD":
            continue
        paddr = int(segment.get("paddr", 0))
        filesz = int(segment.get("filesz", 0))
        memsz = int(segment.get("memsz", 0))
        if filesz <= 0:
            continue
        end = paddr + filesz
        touches_flash = paddr < total_flash_end and end > flash_base
        if touches_flash:
            if paddr < calibration_end and end > calibration_start:
                lma_violations.append(
                    {
                        "kind": "elf_load_segment",
                        "index": index,
                        "paddr": f"0x{paddr:08x}",
                        "filesz": filesz,
                        "memsz": memsz,
                        "end": f"0x{end:08x}",
                    }
                )
            if end > flash_limit:
                out_of_bounds_segments.append(
                    {
                        "kind": "elf_load_segment",
                        "index": index,
                        "paddr": f"0x{paddr:08x}",
                        "filesz": filesz,
                        "memsz": memsz,
                        "end": f"0x{end:08x}",
                    }
                )
            if paddr < flash_base or end > total_flash_end:
                out_of_bounds_segments.append(
                    {
                        "kind": "elf_load_segment_outside_256k",
                        "index": index,
                        "paddr": f"0x{paddr:08x}",
                        "filesz": filesz,
                        "end": f"0x{end:08x}",
                    }
                )

    section_violations: list[dict[str, Any]] = []
    section_out_of_bounds: list[dict[str, Any]] = []
    for name, info in elf_sections.items():
        flags = str(info.get("flags", ""))
        if flags and "A" not in flags:
            continue
        addr = int(info.get("address", 0))
        size = int(info.get("size", 0))
        if size <= 0:
            continue
        end = addr + size
        if not (addr < total_flash_end and end > flash_base):
            continue
        if addr < calibration_end and end > calibration_start:
            section_violations.append(
                {
                    "kind": "elf_section",
                    "name": name,
                    "address": f"0x{addr:08x}",
                    "size": size,
                    "end": f"0x{end:08x}",
                }
            )
        if end > flash_limit:
            section_out_of_bounds.append(
                {
                    "kind": "elf_section",
                    "name": name,
                    "address": f"0x{addr:08x}",
                    "size": size,
                    "end": f"0x{end:08x}",
                }
            )

    map_violations: list[dict[str, Any]] = []
    map_out_of_bounds: list[dict[str, Any]] = []
    for name, info in map_sections.items():
        elf_type = str(elf_sections.get(name, {}).get("type", ""))
        if elf_type == "NOBITS":
            # NOBITS has an LMA assignment in the GNU ld MAP but no file bytes.
            continue
        size = int(info.get("size", 0))
        if size <= 0:
            continue
        load_address = info.get("load_address")
        address = int(info.get("address", 0))
        lma = int(load_address) if load_address is not None else address
        end = lma + size
        if not (lma < total_flash_end and end > flash_base):
            continue
        if lma < calibration_end and end > calibration_start:
            map_violations.append(
                {
                    "kind": "map_section_lma",
                    "name": name,
                    "lma": f"0x{lma:08x}",
                    "size": size,
                    "end": f"0x{end:08x}",
                }
            )
        if end > flash_limit:
            map_out_of_bounds.append(
                {
                    "kind": "map_section_lma",
                    "name": name,
                    "lma": f"0x{lma:08x}",
                    "size": size,
                    "end": f"0x{end:08x}",
                }
            )

    checks["no_elf_load_segment_overlaps_calibration"] = not lma_violations
    checks["no_elf_section_or_map_lma_overlaps_calibration"] = not (
        section_violations or map_violations
    )
    checks["no_load_segment_or_section_exceeds_flash_limit"] = not (
        out_of_bounds_segments or section_out_of_bounds or map_out_of_bounds
    )

    details.update(
        {
            "flash_base": f"0x{flash_base:08x}",
            "flash_limit": f"0x{flash_limit:08x}",
            "flash_limit_bytes": flash_limit - flash_base,
            "calibration_start": f"0x{calibration_start:08x}",
            "calibration_end": f"0x{calibration_end:08x}",
            "bin_bytes": bin_size,
            "symbols": {
                "__calibration_start": (
                    f"0x{calibration_start_sym:08x}"
                    if calibration_start_sym is not None
                    else None
                ),
                "__calibration_end": (
                    f"0x{calibration_end_sym:08x}"
                    if calibration_end_sym is not None
                    else None
                ),
                "_flash_end": (
                    f"0x{flash_end_sym:08x}"
                    if flash_end_sym is not None
                    else None
                ),
            },
            "load_segments": program_headers,
            "calibration_overlap_segments": lma_violations,
            "calibration_overlap_sections": section_violations + map_violations,
            "out_of_bounds_load_segments": out_of_bounds_segments,
            "out_of_bounds_sections": section_out_of_bounds + map_out_of_bounds,
        }
    )
    return {
        "checks": checks,
        "details": details,
        "pass": all(checks.values()),
    }


def collect_test_hooks(
    elf_symbols: list[dict[str, Any]], bin_data: bytes
) -> dict[str, Any]:
    symbols = sorted(
        {
            symbol["name"]
            for symbol in elf_symbols
            if symbol["ndx"] != "UND"
            and any(
                re.search(pattern, symbol["name"], re.I)
                for pattern in TEST_HOOK_PATTERNS
            )
        }
    )
    strings = [
        marker.decode("ascii", "replace")
        for marker in (b"ROUTE_CAR_TEST_HOOKS", b"route_car_test_")
        if marker in bin_data
    ]
    return {"symbols": symbols, "strings": strings}


def check_test_hook_policy(
    *,
    elf_symbols: list[dict[str, Any]],
    bin_data: bytes,
    diagnostic: bool,
    expected_symbols: tuple[str, ...] = EXPECTED_TEST_HOOK_SYMBOLS,
) -> dict[str, Any]:
    found = collect_test_hooks(elf_symbols, bin_data)
    symbols = found["symbols"]
    strings = found["strings"]
    missing_expected = [
        name for name in expected_symbols if name not in set(symbols)
    ]
    if diagnostic:
        checks = {
            "diagnostic_test_hook_symbols_present": bool(symbols),
            "diagnostic_required_test_hooks_present": not missing_expected,
        }
    else:
        checks = {
            "release_no_test_hook_symbols": not symbols,
            "release_no_test_hook_strings": not strings,
        }
    return {
        "diagnostic": diagnostic,
        "symbols": symbols,
        "strings": strings,
        "expected_symbols": list(expected_symbols),
        "missing_expected": missing_expected,
        "checks": checks,
        "pass": all(checks.values()),
    }


def parse_elf_symbols(text: str) -> list[dict[str, Any]]:
    symbols: list[dict[str, Any]] = []
    pattern = re.compile(
        r"^\s*\d+:\s+([0-9a-fA-F]+)\s+(\d+|0x[0-9a-fA-F]+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(.+)$"
    )
    current_file: str | None = None
    for line in text.splitlines():
        match = pattern.match(line)
        if not match:
            continue
        value, size, stype, bind, vis, ndx, name = match.groups()
        name = name.strip()
        if "@" in name:
            name = name.split("@", 1)[0]
        try:
            size_int = int(size, 0)
        except ValueError:
            size_int = 0
        if stype == "FILE":
            current_file = name
            file_scope = None
        else:
            file_scope = current_file if bind == "LOCAL" else None
        symbols.append(
            {
                "name": name,
                "value": int(value, 16),
                "size": size_int,
                "type": stype,
                "bind": bind,
                "vis": vis,
                "ndx": ndx,
                "file": file_scope,
            }
        )
    return symbols


def parse_nm(text: str) -> dict[str, dict[str, Any]]:
    symbols: dict[str, dict[str, Any]] = {}
    for line in text.splitlines():
        fields = line.split()
        if len(fields) < 3:
            continue
        try:
            address = int(fields[0], 16)
        except ValueError:
            continue
        symbols[fields[2]] = {"address": address, "type": fields[1]}
    return symbols


def extract_elf_file_symbol_sizes(
    elf_symbols: list[dict[str, Any]],
) -> list[dict[str, Any]]:
    """Build source-file scoped local data symbol entries from ELF symbols.

    readelf groups local symbols under their STT_FILE entry.  Keeping that
    FILE scope is essential because route_car has same-named statics in
    different translation units (for example s_stats in uart1_port.c,
    route_service.c and sensor_adc.c).
    """
    entries: list[dict[str, Any]] = []
    for symbol in elf_symbols:
        if symbol.get("type") == "FILE":
            continue
        if symbol.get("bind") != "LOCAL":
            continue
        if symbol.get("type") not in ("OBJECT", "NOTYPE"):
            continue
        if symbol.get("ndx") == "UND":
            continue
        file_scope = symbol.get("file")
        if not file_scope:
            continue
        name = str(symbol.get("name", ""))
        if not name or name.startswith("$"):
            continue
        base = os.path.basename(str(file_scope).replace("\\", "/"))
        entries.append(
            {
                "file": base,
                "symbol": name,
                "size": int(symbol.get("size", 0)),
                "address": int(symbol.get("value", 0)),
                "type": symbol.get("type"),
                "ndx": symbol.get("ndx"),
                "source": "elf_file_local_symbol",
            }
        )
    return entries


def _source_from_object_name(name: str) -> str:
    stem = os.path.basename(str(name).replace("\\", "/"))
    if stem.endswith(".o"):
        stem = stem[:-2]
    prefix = "libroute_car_app."
    if stem.startswith(prefix):
        stem = stem[len(prefix) :]
    if not stem.endswith(".c"):
        stem += ".c"
    return stem


def _parse_nm_sized_local_data(
    text: str, source_file: str, source_label: str
) -> list[dict[str, Any]]:
    entries: list[dict[str, Any]] = []
    for line in text.splitlines():
        fields = line.split()
        if len(fields) < 4:
            continue
        if not re.fullmatch(r"[0-9a-fA-F]+", fields[0]) or not re.fullmatch(
            r"[0-9a-fA-F]+", fields[1]
        ):
            continue
        try:
            address = int(fields[0], 16)
            size = int(fields[1], 16)
        except ValueError:
            continue
        symbol_type = fields[2]
        name = fields[3]
        # nm lower-case b/d/r symbols are local data in .bss/.data/.rodata.
        if symbol_type not in ("b", "d", "r"):
            continue
        if not name or name.startswith("$"):
            continue
        entries.append(
            {
                "file": source_file,
                "symbol": name,
                "size": size,
                "address": address,
                "type": symbol_type,
                "ndx": None,
                "source": source_label,
            }
        )
    return entries


def load_object_or_archive_symbol_sizes(
    root: Path, nm: Path
) -> tuple[list[dict[str, Any]], str]:
    """Fallback extraction from actual route_car_app objects or archive."""
    out_dir = root / "out/slhsp104/route_car"
    obj_dir = out_dir / "obj/vendor/hihope/route_car/demo/route_car"
    entries: list[dict[str, Any]] = []
    if obj_dir.is_dir():
        objects = sorted(obj_dir.rglob("*.o"))
        if objects:
            for obj in objects:
                source_file = _source_from_object_name(obj.name)
                completed = common.run_command(
                    [str(nm), "-S", "--defined-only", str(obj)]
                )
                if completed.returncode != 0:
                    continue
                entries.extend(
                    _parse_nm_sized_local_data(
                        completed.stdout.decode("utf-8", "replace"),
                        source_file,
                        "object_file",
                    )
                )
            if entries:
                return entries, "object_files"
    archive_candidates = [
        out_dir / "libs/libroute_car_app.a",
        out_dir / "libroute_car_app.a",
    ]
    for archive in archive_candidates:
        if not archive.is_file():
            continue
        completed = common.run_command(
            [str(nm), "-S", "--defined-only", str(archive)]
        )
        if completed.returncode != 0:
            continue
        current_source: str | None = None
        for line in completed.stdout.decode("utf-8", "replace").splitlines():
            stripped = line.strip()
            header = re.match(r"^(.+\.o):$", stripped)
            if header:
                current_source = _source_from_object_name(header.group(1))
                continue
            if current_source is None:
                continue
            entries.extend(
                _parse_nm_sized_local_data(line, current_source, "archive_member")
            )
        if entries:
            return entries, "archive"
    return [], "none"


def resolve_buffer_symbol_sizes(
    table: dict[str, Any], entries: list[dict[str, Any]]
) -> dict[str, Any]:
    """Resolve declared required+optional tokens to FILE-scoped ELF sizes.

    Required tokens are in buffer["symbols"]; optional tokens are in
    buffer["optional_symbols"] and may be absent when optimized away, but are
    resolved and counted whenever present.  Duplicate declarations and
    same-symbol double counts cover both lists.
    """
    by_key: dict[tuple[str, str], list[dict[str, Any]]] = {}
    symbol_files: dict[str, set[str]] = {}
    for entry in entries:
        key = (str(entry["file"]), str(entry["symbol"]))
        by_key.setdefault(key, []).append(entry)
        symbol_files.setdefault(str(entry["symbol"]), set()).add(str(entry["file"]))

    duplicate_elf_symbols = {
        f"{file_name}:{symbol_name}": [
            {
                "size": int(item.get("size", 0)),
                "address": f"0x{int(item.get('address', 0)):08x}",
                "source": item.get("source"),
            }
            for item in items
        ]
        for (file_name, symbol_name), items in sorted(by_key.items())
        if len(items) > 1
    }
    declared_buffers: dict[str, list[str]] = {}
    token_roles: dict[str, set[str]] = {}
    for buffer in table.get("buffers", []) or []:
        buffer_name = str(buffer.get("name", ""))
        for role, field in (
            ("required", "symbols"),
            ("optional", "optional_symbols"),
        ):
            for token in buffer.get(field, []) or []:
                token_s = str(token)
                declared_buffers.setdefault(token_s, []).append(buffer_name)
                token_roles.setdefault(token_s, set()).add(role)
    declared_symbol_names = {
        token.split(":", 1)[1] for token in declared_buffers if ":" in token
    }
    cross_tu_same_name = {
        symbol_name: sorted(files)
        for symbol_name, files in sorted(symbol_files.items())
        if len(files) > 1 and symbol_name in declared_symbol_names
    }
    duplicate_declared_symbols = {
        token: owners
        for token, owners in sorted(declared_buffers.items())
        if len(owners) > 1
    }

    symbol_sizes: dict[str, int] = {}
    symbol_details: dict[str, dict[str, Any]] = {}
    missing_required: list[str] = []
    missing_optional: list[str] = []
    ambiguous_required: dict[str, Any] = {}
    ambiguous_optional: dict[str, Any] = {}
    ambiguous_symbols: dict[str, Any] = {}
    resolved_key_to_tokens: dict[str, list[str]] = {}
    for token in sorted(declared_buffers):
        roles = token_roles.get(token, {"required"})
        is_required = "required" in roles
        if ":" not in token:
            if is_required:
                missing_required.append(token)
            else:
                missing_optional.append(token)
            continue
        path_part, symbol_name = token.split(":", 1)
        file_name = os.path.basename(path_part.replace("\\", "/"))
        key = (file_name, symbol_name)
        candidates = by_key.get(key, [])
        if not candidates:
            if is_required:
                missing_required.append(token)
            else:
                missing_optional.append(token)
            continue
        if len(candidates) > 1:
            detail = {
                "elf_key": f"{file_name}:{symbol_name}",
                "candidates": [
                    {
                        "size": int(item.get("size", 0)),
                        "address": f"0x{int(item.get('address', 0)):08x}",
                        "source": item.get("source"),
                    }
                    for item in candidates
                ],
            }
            ambiguous_symbols[token] = detail
            if is_required:
                ambiguous_required[token] = detail
            else:
                ambiguous_optional[token] = detail
            continue
        entry = candidates[0]
        size = int(entry.get("size", 0))
        symbol_sizes[token] = size
        symbol_details[token] = {
            "elf_key": f"{file_name}:{symbol_name}",
            "size": size,
            "address": f"0x{int(entry.get('address', 0)):08x}",
            "type": entry.get("type"),
            "source": entry.get("source"),
            "roles": sorted(roles),
        }
        resolved_key_to_tokens.setdefault(
            f"{file_name}:{symbol_name}", []
        ).append(token)
    duplicate_resolved_symbols = {
        key: tokens
        for key, tokens in sorted(resolved_key_to_tokens.items())
        if len(tokens) > 1
    }
    optional_present = sorted(
        token
        for token in symbol_sizes
        if "optional" in token_roles.get(token, set())
    )
    required_present = sorted(
        token
        for token in symbol_sizes
        if "required" in token_roles.get(token, set())
    )
    return {
        "symbol_sizes": symbol_sizes,
        "symbol_details": symbol_details,
        "missing_symbols": sorted(set(missing_required)),
        "missing_required_symbols": sorted(set(missing_required)),
        "missing_optional_symbols": sorted(set(missing_optional)),
        "ambiguous_symbols": ambiguous_symbols,
        "ambiguous_required_symbols": ambiguous_required,
        "ambiguous_optional_symbols": ambiguous_optional,
        "optional_symbols_present": optional_present,
        "optional_symbols_absent": sorted(set(missing_optional)),
        "required_symbols_present": required_present,
        "declared_symbol_tokens": len(declared_buffers),
        "declared_required_symbol_tokens": sum(
            1 for roles in token_roles.values() if "required" in roles
        ),
        "declared_optional_symbol_tokens": sum(
            1 for roles in token_roles.values() if "optional" in roles
        ),
        "duplicate_elf_symbols": duplicate_elf_symbols,
        "duplicate_declared_symbols": duplicate_declared_symbols,
        "duplicate_resolved_symbols": duplicate_resolved_symbols,
        "cross_tu_same_name_symbols": cross_tu_same_name,
        "entry_count": len(entries),
        "file_count": len({str(entry["file"]) for entry in entries}),
    }


def check_buffer_symbol_budgets(
    table: dict[str, Any],
    elf_symbols: list[dict[str, Any]],
    *,
    root: Path | None = None,
    nm: Path | None = None,
    map_static_ram_bytes: int | None = None,
) -> dict[str, Any]:
    """Cross-check static buffer declarations against real ELF/MAP sizes."""
    source_label = "elf_file_local_symbols"
    entries = extract_elf_file_symbol_sizes(elf_symbols)
    if not entries and root is not None and nm is not None:
        entries, source_label = load_object_or_archive_symbol_sizes(root, nm)
    elif not entries:
        source_label = "none"
    resolved = resolve_buffer_symbol_sizes(table, entries)
    budget = resources.verify_buffer_symbol_budgets(
        table, resolved["symbol_sizes"]
    )

    listed_total = int(budget.get("listed_symbol_bytes_total", 0))
    compiler_local_total = sum(
        int(buffer.get("compiler_local_bytes", 0) or 0)
        for buffer in table.get("buffers", []) or []
    )
    effective_total = listed_total + compiler_local_total
    registered_buffer_bytes = int(budget.get("registered_buffer_bytes", 0))
    map_ram = int(map_static_ram_bytes) if map_static_ram_bytes is not None else 0
    all_symbols_in_ram = bool(resolved["symbol_details"]) and all(
        RAM_BASE <= int(detail["address"], 16) < RAM_TOP
        for detail in resolved["symbol_details"].values()
    )
    map_consistent = (
        map_static_ram_bytes is not None
        and effective_total <= map_ram
        and registered_buffer_bytes <= map_ram
    )
    duplicate_counting = bool(
        resolved["duplicate_declared_symbols"]
        or resolved["duplicate_resolved_symbols"]
        or resolved["duplicate_elf_symbols"]
    )
    missing_required = sorted(
        set(budget.get("missing_symbols", []))
        | set(resolved["missing_required_symbols"])
    )
    missing_optional = sorted(
        set(budget.get("missing_optional_symbols", []))
        | set(resolved["missing_optional_symbols"])
    )
    checks = {
        "buffer_symbols_resolved_from_real_binary": bool(entries)
        and bool(resolved["symbol_sizes"]),
        "buffer_symbol_budget_declaration_pass": bool(budget.get("pass"))
        and not missing_required
        and not resolved["ambiguous_required_symbols"],
        "buffer_symbol_budget_map_consistent": map_consistent,
        "buffer_symbols_in_ram": all_symbols_in_ram,
        "buffer_symbols_no_duplicate_counting": not duplicate_counting,
    }
    details = {
        "symbol_source": source_label,
        "elf_entries_scanned": resolved["entry_count"],
        "elf_file_scopes": resolved["file_count"],
        "declared_symbol_tokens": resolved["declared_symbol_tokens"],
        "declared_required_symbol_tokens": resolved[
            "declared_required_symbol_tokens"
        ],
        "declared_optional_symbol_tokens": resolved[
            "declared_optional_symbol_tokens"
        ],
        "resolved_symbol_count": len(resolved["symbol_sizes"]),
        "resolved_required_symbol_count": len(
            resolved["required_symbols_present"]
        ),
        "resolved_optional_symbol_count": len(
            resolved["optional_symbols_present"]
        ),
        "symbol_sizes": resolved["symbol_sizes"],
        "symbol_details": resolved["symbol_details"],
        "missing_symbols": missing_required,
        "missing_required_symbols": missing_required,
        "missing_optional_symbols": missing_optional,
        "optional_symbols_present": resolved["optional_symbols_present"],
        "optional_symbols_absent": missing_optional,
        "ambiguous_symbols": resolved["ambiguous_symbols"],
        "ambiguous_required_symbols": resolved["ambiguous_required_symbols"],
        "ambiguous_optional_symbols": resolved["ambiguous_optional_symbols"],
        "duplicate_declared_symbols": resolved["duplicate_declared_symbols"],
        "duplicate_resolved_symbols": resolved["duplicate_resolved_symbols"],
        "duplicate_elf_symbols": resolved["duplicate_elf_symbols"],
        "cross_tu_same_name_symbols": resolved["cross_tu_same_name_symbols"],
        "over_budget_errors": budget.get("errors", []),
        "entries": budget.get("entries", []),
        "listed_symbol_bytes_total": listed_total,
        "compiler_local_bytes_total": compiler_local_total,
        "effective_buffer_bytes_total": effective_total,
        "registered_buffer_bytes": registered_buffer_bytes,
        "map_static_ram_bytes": map_ram,
        "budget_check_pass": bool(budget.get("pass")),
        "budget_check": budget,
    }
    return {
        "pass": all(checks.values()),
        "checks": checks,
        "details": details,
        "budget": budget,
    }


def parse_map(map_path: Path) -> dict[str, Any]:
    text = map_path.read_text(encoding="utf-8", errors="replace")
    sections: dict[str, dict[str, Any]] = {}
    symbols: dict[str, dict[str, Any]] = {}
    section_re = re.compile(
        r"^(\.\S+)\s+0x([0-9a-fA-F]+)\s+0x([0-9a-fA-F]+)(?:\s+load address\s+0x([0-9a-fA-F]+))?"
    )
    symbol_re = re.compile(
        r"^\s*0x([0-9a-fA-F]+)\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(.+?)\s*$"
    )
    provide_re = re.compile(
        r"^\s*0x([0-9a-fA-F]+)\s+(?:PROVIDE(?:_HIDDEN)?\s*\(\s*)?([A-Za-z_][A-Za-z0-9_]*)\)?\s*=\s*(.+?)\s*$"
    )
    for line in text.splitlines():
        sm = section_re.match(line)
        if sm:
            name, addr, size, load = sm.groups()
            if name not in sections:
                sections[name] = {
                    "address": int(addr, 16),
                    "size": int(size, 16),
                    "load_address": int(load, 16) if load else None,
                }
            continue
        sym = symbol_re.match(line) or provide_re.match(line)
        if sym:
            addr, name, expr = sym.groups()
            symbols[name] = {"address": int(addr, 16), "expr": expr.strip()}
    flash_sections = {
        name: info
        for name, info in sections.items()
        if FLASH_BASE <= info["address"] < FLASH_LIMIT
        or (info.get("load_address") is not None and FLASH_BASE <= info["load_address"] < FLASH_LIMIT)
    }
    ram_sections = {
        name: info
        for name, info in sections.items()
        if RAM_BASE <= info["address"] < RAM_TOP
    }
    return {
        "path": str(map_path),
        "sha256": common.sha256_file(map_path),
        "size": map_path.stat().st_size,
        "sections": sections,
        "flash_sections": flash_sections,
        "ram_sections": ram_sections,
        "symbols": symbols,
    }


def check_memory_boundaries(
    *,
    heap_start: int,
    heap_end: int,
    heap_length_symbol: int | None,
    stack_limit: int,
    stack_end: int,
    estack: int,
    data_size: int,
    bss_size: int,
    reserve_text: str = "",
    os_mem_disasm: str = "",
    ram_top: int = RAM_TOP,
    ram_size: int = RAM_SIZE,
) -> dict[str, Any]:
    heap_size = heap_end - heap_start
    static_ram = data_size + bss_size
    stack_region = stack_end - stack_limit
    gap_before_heap = heap_start - (RAM_BASE + static_ram)
    stack_heap_gap = stack_limit - heap_end
    checks = {
        "heap_positive": heap_start >= RAM_BASE and heap_end > heap_start,
        "heap_length_symbol_matches": (
            heap_length_symbol is None or heap_length_symbol == heap_size
        ),
        "heap_end_le_stack_limit": heap_end <= stack_limit,
        "stack_limit_lt_stack_end": stack_limit < stack_end,
        "stack_end_equals_estack": stack_end == estack,
        "stack_top_at_or_below_ram_top": stack_end <= ram_top
        and estack <= ram_top
        and stack_end == ram_top,
        "heap_within_ram": heap_end <= ram_top and heap_start >= RAM_BASE,
        "ram_budget_fits_96k": (
            static_ram >= 0
            and heap_size > 0
            and stack_region > 0
            and heap_start >= RAM_BASE + static_ram
            and heap_end >= heap_start
            and stack_limit >= heap_end
            and stack_end <= ram_top
            and (static_ram + heap_size + stack_region + gap_before_heap + stack_heap_gap)
            <= ram_size
        ),
        "no_old_fixed_200k_heap_constant": (
            not re.search(r"\b204800\b", os_mem_disasm)
            and not re.search(r"#0x32000\b|\b0x00032000\b", os_mem_disasm.lower())
        ),
        "heap_disasm_uses_linker_symbols": (
            not os_mem_disasm
            or (
                f"{heap_start:08x}" in os_mem_disasm.lower()
                and f"{heap_end:08x}" in os_mem_disasm.lower()
            )
        ),
        "heap_disasm_subtracts_boundaries": (
            not os_mem_disasm
            or bool(re.search(r"\bsubs?\b", os_mem_disasm.lower()))
        ),
    }
    return {
        "heap_start": heap_start,
        "heap_end": heap_end,
        "heap_size": heap_size,
        "heap_length_symbol": heap_length_symbol,
        "stack_limit": stack_limit,
        "stack_end": stack_end,
        "estack": estack,
        "ram_base": RAM_BASE,
        "ram_top": ram_top,
        "ram_size": ram_size,
        "static_ram_bytes": static_ram,
        "data_bytes": data_size,
        "bss_bytes": bss_size,
        "stack_region_bytes": stack_region,
        "gap_static_to_heap_bytes": gap_before_heap,
        "gap_heap_to_stack_bytes": stack_heap_gap,
        "accounted_ram_bytes": (
            static_ram + heap_size + stack_region + gap_before_heap + stack_heap_gap
        ),
        "reserve_expr": reserve_text,
        "checks": checks,
        "pass": all(checks.values()),
    }


def strong_bindings(
    elf_symbols: list[dict[str, Any]], name: str
) -> dict[str, list[dict[str, Any]]]:
    strong: list[dict[str, Any]] = []
    weak: list[dict[str, Any]] = []
    for symbol in elf_symbols:
        if symbol["name"] != name:
            continue
        if symbol["ndx"] == "UND":
            continue
        if symbol["bind"] == "GLOBAL" and symbol["type"] in ("FUNC", "IFUNC", "NOTYPE"):
            strong.append(symbol)
        elif symbol["bind"] == "WEAK":
            weak.append(symbol)
    return {"strong": strong, "weak": weak}


def dump_section_bytes(
    objcopy: Path, elf: Path, section_name: str, temp_dir: Path
) -> bytes:
    out = temp_dir / (section_name.replace(".", "_") + ".bin")
    run_tool(objcopy, ["--dump-section", f"{section_name}={out}", str(elf)])
    return out.read_bytes()


def read_pointer(data: bytes, base: int, address: int) -> int | None:
    offset = address - base
    if offset < 0 or offset + 4 > len(data):
        return None
    return struct.unpack_from("<I", data, offset)[0]


def call_sequence(disasm: str) -> list[str]:
    return re.findall(r"\b(?:bl|b\.w)\s+[0-9a-fA-F]+\s+<([^>]+)>", disasm)


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def strip_gn_comments(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def verify(args: argparse.Namespace) -> dict[str, Any]:
    root = common.resolve_path(args.root)
    elf = common.resolve_path(args.elf)
    bin_path = common.resolve_path(args.bin)
    hex_path = common.resolve_path(args.hex)
    map_path = common.resolve_path(args.map)
    for label, path in (
        ("ELF", elf),
        ("BIN", bin_path),
        ("HEX", hex_path),
        ("MAP", map_path),
    ):
        if not path.is_file():
            raise SystemExit(f"missing {label}: {path}")

    nm = find_tool("arm-none-eabi-nm")
    objdump = find_tool("arm-none-eabi-objdump")
    readelf = find_tool("arm-none-eabi-readelf")
    objcopy = find_tool("arm-none-eabi-objcopy")

    checks: list[dict[str, Any]] = []

    def add_check(name: str, ok: bool, detail: Any) -> None:
        checks.append({"name": name, "ok": bool(ok), "detail": detail})

    # ---- artifact metadata -------------------------------------------------
    bin_data = bin_path.read_bytes()
    elf_meta = {
        "path": str(elf),
        "size": elf.stat().st_size,
        "sha256": common.sha256_file(elf),
    }
    bin_meta = {
        "path": str(bin_path),
        "size": len(bin_data),
        "sha256": common.sha256_file(bin_path),
    }
    hex_meta = {
        "path": str(hex_path),
        "size": hex_path.stat().st_size,
        "sha256": common.sha256_file(hex_path),
    }
    map_meta = {
        "path": str(map_path),
        "size": map_path.stat().st_size,
        "sha256": common.sha256_file(map_path),
    }

    elf_header_text = run_tool(readelf, ["-h", str(elf)])
    entry_match = re.search(r"Entry point address:\s+0x([0-9a-fA-F]+)", elf_header_text)
    elf_entry = int(entry_match.group(1), 16) if entry_match else 0
    sections_text = run_tool(readelf, ["-SW", str(elf)])
    sections = parse_readelf_sections(sections_text)
    symbols_text = run_tool(readelf, ["-sW", str(elf)])
    elf_symbols = parse_elf_symbols(symbols_text)
    nm_text = run_tool(nm, ["-n", str(elf)])
    nm_symbols = parse_nm(nm_text)
    nm_types = {name: info["type"] for name, info in nm_symbols.items()}
    program_headers_text = run_tool(readelf, ["-lW", str(elf)])
    program_headers = parse_readelf_program_headers(program_headers_text)
    diagnostic = getattr(args, "variant", "release") == "diagnostic"

    # ---- vector table ------------------------------------------------------
    if ".isr_vector" not in sections:
        raise SystemExit("ELF missing .isr_vector section")
    isr = sections[".isr_vector"]
    with tempfile.TemporaryDirectory(prefix="route-car-verify-") as td:
        temp_dir = Path(td)
        vector_data = dump_section_bytes(objcopy, elf, ".isr_vector", temp_dir)
        zinit_data = (
            dump_section_bytes(objcopy, elf, ".zinitcall_array", temp_dir)
            if ".zinitcall_array" in sections
            else b""
        )
    if len(vector_data) != isr["size"]:
        raise SystemExit(
            f".isr_vector dump size mismatch: readelf={isr['size']} dump={len(vector_data)}"
        )
    words = [
        struct.unpack_from("<I", vector_data, offset)[0]
        for offset in range(0, len(vector_data) - 3, 4)
    ]

    addr_to_symbols: dict[int, list[str]] = {}
    for name, info in nm_symbols.items():
        addr_to_symbols.setdefault(info["address"] & ~1, []).append(name)

    def resolve_word(word: int) -> list[str]:
        return sorted(addr_to_symbols.get(word & ~1, []))

    def vector_target(index: int, expected_symbol: str | None = None) -> dict[str, Any]:
        word = words[index] if index < len(words) else 0
        resolved = resolve_word(word)
        if expected_symbol and expected_symbol in resolved:
            target = expected_symbol
        elif len(resolved) == 1:
            target = resolved[0]
        elif "Default_Handler" in resolved:
            target = "Default_Handler"
        else:
            target = resolved[0] if resolved else None
        return {
            "index": index,
            "word": f"0x{word:08x}",
            "address": f"0x{word & ~1:08x}",
            "thumb_bit": bool(word & 1),
            "resolved_symbols": resolved,
            "target": target,
        }

    initial_sp = words[0] if words else 0
    reset_word = words[1] if len(words) > 1 else 0
    reset_addr = nm_symbols.get("Reset_Handler", {}).get("address", 0)
    vectors: dict[str, Any] = {
        "section": {
            "address": f"0x{isr['address']:08x}",
            "size": isr["size"],
            "word_count": len(words),
        },
        "initial_sp": {
            "word": f"0x{initial_sp:08x}",
            "expected_estack": f"0x{nm_symbols.get('_estack', {}).get('address', 0):08x}",
        },
        "reset": {
            "word": f"0x{reset_word:08x}",
            "reset_handler": f"0x{reset_addr:08x}",
            "elf_entry": f"0x{elf_entry:08x}",
        },
        "handlers": {
            name: vector_target(VECTOR_INDICES[name], name)
            for name in (
                "USART1_IRQHandler",
                "EXINT0_IRQHandler",
                "EXINT2_IRQHandler",
                "EXINT9_5_IRQHandler",
                "EXINT15_10_IRQHandler",
            )
        },
        "sys_tick": vector_target(VECTOR_INDICES["sys_tick"], "OsTickHandler"),
    }

    add_check(
        "isr_vector_at_flash_base",
        isr["address"] == FLASH_BASE,
        f"0x{isr['address']:08x}",
    )
    add_check(
        "vector_initial_sp_equals_estack",
        initial_sp == nm_symbols.get("_estack", {}).get("address")
        and initial_sp == RAM_TOP,
        f"vector=0x{initial_sp:08x} _estack=0x{nm_symbols.get('_estack', {}).get('address', 0):08x}",
    )
    add_check(
        "elf_entry_and_reset_vector_match_reset_handler",
        reset_addr != 0
        and (elf_entry & ~1) == (reset_addr & ~1)
        and (reset_word & ~1) == (reset_addr & ~1)
        and bool(elf_entry & 1)
        and bool(reset_word & 1),
        f"elf_entry=0x{elf_entry:08x} reset_vector=0x{reset_word:08x} Reset_Handler=0x{reset_addr:08x}",
    )

    # ---- SysTick / USART1 strong vectors ----------------------------------
    sys_tick_bindings = strong_bindings(elf_symbols, "OsTickHandler")
    sys_tick = vectors["sys_tick"]
    add_check(
        "systick_handler_strong_unique_and_vectored",
        len(sys_tick_bindings["strong"]) == 1
        and sys_tick["target"] == "OsTickHandler"
        and sys_tick["thumb_bit"],
        {
            "strong_count": len(sys_tick_bindings["strong"]),
            "vector": sys_tick,
        },
    )

    usart_bindings = strong_bindings(elf_symbols, "USART1_IRQHandler")
    usart_vec = vectors["handlers"]["USART1_IRQHandler"]
    usart_disasm = run_tool(objdump, ["-d", "--disassemble=USART1_IRQHandler", str(elf)])
    usart_base_ref = "40013800" in usart_disasm.lower() or "USART1" in usart_disasm
    add_check(
        "usart1_handler_strong_unique_and_vectored",
        len(usart_bindings["strong"]) == 1
        and usart_vec["target"] == "USART1_IRQHandler"
        and usart_vec["thumb_bit"]
        and len(usart_bindings["strong"]) == len(
            {s["value"] & ~1 for s in usart_bindings["strong"]}
        ),
        {
            "strong_count": len(usart_bindings["strong"]),
            "strong_definitions": usart_bindings["strong"],
            "weak_definitions": usart_bindings["weak"],
            "vector": usart_vec,
            "disasm_references_usart1_base": usart_base_ref,
        },
    )

    # ---- Encoder EXINT strong vectors (integrated gate) -------------------
    exint_report: dict[str, Any] = {}
    any_exint_strong = False
    all_exint_valid = True
    exint_strong_addresses: list[int] = []
    for handler in EXINT_HANDLERS:
        bindings = strong_bindings(elf_symbols, handler)
        vec = vectors["handlers"][handler]
        strong_count = len(bindings["strong"])
        if strong_count:
            any_exint_strong = True
        valid = (
            strong_count == 1
            and vec["target"] == handler
            and vec["thumb_bit"]
            and vec["resolved_symbols"] == [handler]
        )
        if valid:
            exint_strong_addresses.append(bindings["strong"][0]["value"] & ~1)
        all_exint_valid = all_exint_valid and valid
        exint_report[handler] = {
            "status": "implemented" if valid else "missing_or_invalid_strong_handler",
            "strong_count": strong_count,
            "weak_count": len(bindings["weak"]),
            "vector": vec,
            "vector_valid": valid,
            "owner_phase": "02-calibrate-wheel-motion",
            "legacy_status": LEGACY_PHASE_01_EXINT_STATUS if strong_count == 0 else None,
            "note": (
                "strong handler present, unique and vectored in ELF"
                if valid
                else "encoder gate requires one strong handler at the EXINT vector"
            ),
        }
    unique_exint_addresses = (
        len(exint_strong_addresses) == len(EXINT_HANDLERS)
        and len(set(exint_strong_addresses)) == len(EXINT_HANDLERS)
    )
    add_check(
        "encoder_four_exint_strong_vectors",
        all_exint_valid and unique_exint_addresses,
        {
            "all_four_strong_unique_vectored": all_exint_valid
            and unique_exint_addresses,
            "unique_handler_addresses": unique_exint_addresses,
            "handlers": exint_report,
            "legacy_phase_01_text": LEGACY_PHASE_01_EXINT_STATUS,
        },
    )
    exint_summary = {
        "phase_01_status": "strong_handler_present" if any_exint_strong else LEGACY_PHASE_01_EXINT_STATUS,
        "any_strong_definition": any_exint_strong,
        "all_four_strong_vectored": all_exint_valid and unique_exint_addresses,
        "handlers": exint_report,
    }

    # ---- initcall / single entry ------------------------------------------
    init_entries: list[dict[str, Any]] = []
    for symbol in elf_symbols:
        name = symbol["name"]
        if not name.startswith("__zinitcall_app_feature_"):
            continue
        if name in ("__zinitcall_app_feature_start", "__zinitcall_app_feature_end"):
            continue
        if symbol["ndx"] == "UND":
            continue
        init_entries.append(symbol)
    init_names = sorted({entry["name"] for entry in init_entries})
    expected_entry_symbol = f"__zinitcall_app_feature_{EXPECTED_APP_FEATURE}"
    initcall_pointer_ok = False
    initcall_detail: dict[str, Any] = {
        "entries": init_names,
        "expected": expected_entry_symbol,
        "pointer_value": None,
        "function_address": None,
    }
    route_entry_addr = nm_symbols.get(EXPECTED_APP_FEATURE, {}).get("address")
    if ".zinitcall_array" in sections and route_entry_addr is not None:
        zinit_section = sections[".zinitcall_array"]
        entry = next(
            (e for e in init_entries if e["name"] == expected_entry_symbol), None
        )
        if entry is not None:
            ptr = read_pointer(
                zinit_data, zinit_section["address"], entry["value"]
            )
            initcall_detail["pointer_value"] = f"0x{ptr:08x}" if ptr is not None else None
            initcall_detail["function_address"] = f"0x{route_entry_addr:08x}"
            initcall_pointer_ok = (
                ptr is not None
                and (ptr & ~1) == (route_entry_addr & ~1)
            )
    else:
        initcall_detail["error"] = "missing .zinitcall_array section or RouteCarEntry symbol"
    # RouteCarEntry may be declared static (LOCAL) as course MainEntry was;
    # accept either GLOBAL or LOCAL function definitions in the ELF.
    route_entry_defs = [
        s
        for s in elf_symbols
        if s["name"] == EXPECTED_APP_FEATURE
        and s["ndx"] != "UND"
        and s["type"] in ("FUNC", "IFUNC", "NOTYPE")
    ]
    add_check(
        "single_route_car_app_feature_entry",
        len(init_names) == 1
        and init_names[0] == expected_entry_symbol
        and initcall_pointer_ok
        and len(route_entry_defs) == 1,
        {
            **initcall_detail,
            "route_entry_definitions": route_entry_defs,
        },
    )

    # ---- forbidden course demos / test hooks ------------------------------
    forbidden_symbols = []
    for symbol in elf_symbols:
        if symbol["ndx"] == "UND":
            continue
        for pattern in FORBIDDEN_SYMBOL_PATTERNS:
            if re.search(pattern, symbol["name"]):
                forbidden_symbols.append(symbol["name"])
                break
    forbidden_symbols = sorted(set(forbidden_symbols))
    add_check(
        "no_course_demo_symbols",
        not forbidden_symbols,
        forbidden_symbols or "none",
    )
    forbidden_strings = [
        marker.decode("ascii", "replace")
        for marker in FORBIDDEN_STRING_MARKERS
        if marker in bin_data
    ]
    add_check(
        "no_course_demo_strings",
        not forbidden_strings,
        forbidden_strings or "none",
    )
    hook_policy = check_test_hook_policy(
        elf_symbols=elf_symbols,
        bin_data=bin_data,
        diagnostic=diagnostic,
    )
    test_hooks = hook_policy["symbols"]
    string_hooks = hook_policy["strings"]
    if diagnostic:
        add_check(
            "diagnostic_build_has_required_test_hooks",
            hook_policy["pass"],
            {
                "diagnostic": True,
                "expected_symbols": hook_policy["expected_symbols"],
                "symbols": test_hooks,
                "missing_expected": hook_policy["missing_expected"],
                "strings": string_hooks,
            },
        )
    else:
        add_check(
            "release_build_has_no_test_hooks",
            hook_policy["pass"],
            {"symbols": test_hooks, "strings": string_hooks},
        )

    # ---- integrated module / runtime symbols ------------------------------
    defined_elf_names = {
        symbol["name"] for symbol in elf_symbols if symbol["ndx"] != "UND"
    }
    nm_names = set(nm_symbols)
    module_symbol_report: dict[str, Any] = {}
    missing_module_symbols: dict[str, list[str]] = {}
    for module, names in REQUIRED_MODULE_SYMBOLS.items():
        missing = [
            name
            for name in names
            if name not in defined_elf_names and name not in nm_names
        ]
        module_symbol_report[module] = {
            "required": list(names),
            "missing": missing,
            "count": len(names),
        }
        if missing:
            missing_module_symbols[module] = missing
    add_check(
        "integrated_module_runtime_symbols_present",
        not missing_module_symbols,
        {
            "missing": missing_module_symbols,
            "modules": module_symbol_report,
        },
    )

    # ---- BSP wrapper / boot order disassembly -----------------------------
    def disassemble(symbol: str) -> str:
        return run_tool(objdump, ["-d", f"--disassemble={symbol}", str(elf)])

    def try_disassemble(symbol: str) -> str:
        if symbol not in nm_symbols and not any(
            s["name"] == symbol for s in elf_symbols
        ):
            return ""
        completed = common.run_command(
            [str(objdump), "-d", f"--disassemble={symbol}", str(elf)]
        )
        if completed.returncode != 0:
            return ""
        return completed.stdout.decode("utf-8", "replace")

    installed_src = root / "vendor/hihope/route_car/demo/route_car"

    uart_init_disasm = disassemble("uart_print_init")
    fputc_disasm = disassemble("fputc")
    main_disasm = disassemble("main")
    route_board_init_disasm = disassemble("route_uart_board_init")
    route_putchar_disasm = disassemble("route_uart_putchar")

    wrapper_ok = (
        "<route_uart_board_init>" in uart_init_disasm
        and "<route_uart_putchar>" in fputc_disasm
        and all(
            token not in uart_init_disasm
            for token in ("<usart_init>", "<dma_init>", "<dma_channel_enable>", "<Usart2_send_byte>")
        )
        and "<Usart2_send_byte>" not in fputc_disasm
    )
    add_check(
        "bsp_uart_wrapper_delegates_to_route_uart_interface",
        wrapper_ok,
        {
            "uart_print_init_calls": call_sequence(uart_init_disasm),
            "fputc_calls": call_sequence(fputc_disasm),
        },
    )
    main_calls = call_sequence(main_disasm)
    uart_idx = next((i for i, c in enumerate(main_calls) if c == "uart_print_init"), -1)
    kernel_idx = next((i for i, c in enumerate(main_calls) if c == "LOS_KernelInit"), -1)
    ohos_idx = next((i for i, c in enumerate(main_calls) if c == "OHOS_SystemInit"), -1)
    add_check(
        "bsp_main_initializes_uart_before_kernel_and_ohos",
        uart_idx >= 0
        and kernel_idx > uart_idx
        and (ohos_idx < 0 or ohos_idx > uart_idx),
        {"calls": main_calls, "uart_index": uart_idx, "kernel_index": kernel_idx, "ohos_index": ohos_idx},
    )
    route_uart_symbols_ok = (
        nm_symbols.get("route_uart_board_init", {}).get("type", "") in ("T", "t")
        and nm_symbols.get("route_uart_putchar", {}).get("type", "") in ("T", "t")
    )
    route_board_init_usart1_ref = (
        "40013800" in route_board_init_disasm.lower()
        or "<usart_init>" in route_board_init_disasm
        or "<route_uart_hw_init>" in route_board_init_disasm
    )
    add_check(
        "route_uart_interface_symbols_present",
        route_uart_symbols_ok,
        {
            "route_uart_board_init": nm_symbols.get("route_uart_board_init"),
            "route_uart_putchar": nm_symbols.get("route_uart_putchar"),
            "usart1_initialization_reference": route_board_init_usart1_ref,
            "board_init_calls": call_sequence(route_board_init_disasm),
        },
    )
    add_check(
        "no_usart2_dma_console_strong_handler",
        len(strong_bindings(elf_symbols, "USART2_IRQHandler")["strong"]) == 0
        and "Usart2_send_byte" not in nm_symbols,
        {
            "usart2_handler_strong": len(strong_bindings(elf_symbols, "USART2_IRQHandler")["strong"]),
            "Usart2_send_byte": nm_symbols.get("Usart2_send_byte"),
        },
    )

    # ---- early motor parking / fail-safe parking disassembly --------------
    early_idx = next(
        (i for i, c in enumerate(main_calls) if c == "board_early_park"), -1
    )
    board_init_idx = next(
        (i for i, c in enumerate(main_calls) if c == "at32_board_init"), -1
    )
    early_park_before_boot = (
        early_idx >= 0
        and (board_init_idx < 0 or early_idx < board_init_idx)
        and (uart_idx < 0 or early_idx < uart_idx)
        and (kernel_idx < 0 or early_idx < kernel_idx)
        and (ohos_idx < 0 or early_idx < ohos_idx)
    )
    board_early_disasm = try_disassemble("board_early_park")
    board_park_disasm = try_disassemble("board_park_motors")
    board_early_calls = call_sequence(board_early_disasm)
    board_park_calls = call_sequence(board_park_disasm)
    early_park_reaches_motors = (
        "board_park_motors" in board_early_calls
        or ("gpio_bits_reset" in board_early_disasm and "gpio_init" in board_early_disasm)
    )
    park_motors_resets_eight_pins = (
        "gpio_bits_reset" in board_park_calls
        and "gpio_init" in board_park_calls
    ) or (
        "gpio_bits_reset" in board_park_disasm
        and "gpio_init" in board_park_disasm
    )
    route_entry_disasm = try_disassemble("RouteCarEntry")
    fail_safe_disasm = try_disassemble("route_car_fail_safe")
    route_entry_calls = call_sequence(route_entry_disasm)
    fail_safe_calls = call_sequence(fail_safe_disasm)
    fail_safe_parks = (
        "board_park_motors" in fail_safe_calls
        or "board_park_motors" in route_entry_calls
        or (
            "route_car_fail_safe" in route_entry_calls
            and "board_park_motors" in fail_safe_calls
        )
    )
    add_check(
        "early_park_before_board_and_kernel_in_main",
        early_park_before_boot,
        {
            "main_calls": main_calls,
            "board_early_park_index": early_idx,
            "at32_board_init_index": board_init_idx,
            "uart_print_init_index": uart_idx,
            "los_kernel_init_index": kernel_idx,
            "ohos_system_init_index": ohos_idx,
        },
    )
    add_check(
        "early_park_and_fail_safe_park_motor_pins",
        early_park_reaches_motors
        and park_motors_resets_eight_pins
        and fail_safe_parks,
        {
            "early_park_calls": board_early_calls,
            "board_park_motors_calls": board_park_calls,
            "route_car_entry_calls": route_entry_calls,
            "fail_safe_calls": fail_safe_calls,
            "early_park_reaches_motors": early_park_reaches_motors,
            "park_motors_resets_eight_pins": park_motors_resets_eight_pins,
            "fail_safe_parks": fail_safe_parks,
        },
    )

    # ---- motor TMR1 OEN / CCTRL mask / iCar pin mapping gate ----------------
    motor_c_path = installed_src / "motion/motor_driver.c"
    motor_h_path = installed_src / "motion/motor_driver.h"
    board_c_path = installed_src / "platform/board_init.c"
    motor_source_text = ""
    for motor_path in (motor_c_path, motor_h_path):
        if motor_path.is_file():
            motor_source_text += strip_c_comments(
                motor_path.read_text(encoding="utf-8", errors="replace")
            )
            motor_source_text += "\n"
    board_source_text = ""
    if board_c_path.is_file():
        board_source_text = strip_c_comments(
            board_c_path.read_text(encoding="utf-8", errors="replace")
        )
    motor_legacy_tokens = [
        token
        for token in ("TMR2_MUX_10", "PB10", "PB11")
        if token in motor_source_text
    ]
    board_legacy_tokens = [
        token for token in ("PB10", "PB11") if token in board_source_text
    ]
    required_tmr1_tokens = (
        "TMR1_MUX_11",
        "CRM_TMR1_PERIPH_CLOCK",
        "tmr_output_enable(TMR1",
        "brk_bit.oen",
    )
    missing_tmr1_tokens = [
        token for token in required_tmr1_tokens if token not in motor_source_text
    ]
    general_timer_oen_calls = [
        tmr
        for tmr in ("TMR2", "TMR4", "TMR9")
        if f"tmr_output_enable({tmr}" in motor_source_text
    ]
    motor_symbol_names = set(nm_symbols) | {
        s["name"] for s in elf_symbols if s["ndx"] != "UND"
    }
    has_tmr1_oen_symbol = "tmr_output_enable" in motor_symbol_names
    motor_func_names = sorted(
        {
            name
            for name in motor_symbol_names
            if name.startswith("motor_")
            and (
                nm_symbols.get(name, {}).get("type") in ("T", "t")
                or any(
                    s["name"] == name and s["type"] in ("FUNC", "IFUNC")
                    for s in elf_symbols
                )
            )
        }
    )
    motor_disasm = "\n".join(try_disassemble(name) for name in motor_func_names)
    motor_numeric_constants: set[int] = set()
    for match in re.finditer(r"0x([0-9a-fA-F]+)", motor_disasm):
        motor_numeric_constants.add(int(match.group(1), 16))
    for match in re.finditer(r"#(\d+)\b", motor_disasm):
        motor_numeric_constants.add(int(match.group(1), 10))
    required_cctrl_masks = {
        "0x00c3": 0x00C3,
        "0x0033": 0x0033,
        "0x3300": 0x3300,
    }
    missing_cctrl_masks = [
        label
        for label, value in required_cctrl_masks.items()
        if value not in motor_numeric_constants
    ]
    add_check(
        "motor_driver_uses_cctrl_masks_and_no_oen_misuse",
        not motor_legacy_tokens
        and not board_legacy_tokens
        and not missing_tmr1_tokens
        and not general_timer_oen_calls
        and has_tmr1_oen_symbol
        and not missing_cctrl_masks,
        {
            "source_legacy_tokens": motor_legacy_tokens,
            "board_legacy_tokens": board_legacy_tokens,
            "missing_tmr1_tokens": missing_tmr1_tokens,
            "general_timer_oen_calls": general_timer_oen_calls,
            "has_tmr1_oen_symbol": has_tmr1_oen_symbol,
            "motor_functions": motor_func_names,
            "required_cctrl_masks": sorted(required_cctrl_masks),
            "missing_cctrl_masks": missing_cctrl_masks,
        },
    )

    # ---- long console print interrupt lock / USART reset -------------------
    dprintf_path = root / "device/soc/artery/at32f4xx/liteos_m/system/dprintf.c"
    dprintf_active = ""
    dputs_source_ok = False
    if dprintf_path.is_file():
        dprintf_active = strip_c_comments(
            dprintf_path.read_text(encoding="utf-8", errors="replace")
        )
        dputs_match = re.search(
            r"dputs\s*\([^)]*\)\s*\{(.*?)\}", dprintf_active, re.S
        )
        dputs_body = dputs_match.group(1) if dputs_match else dprintf_active
        dputs_source_ok = (
            "LOS_IntLock" not in dputs_body
            and "LOS_IntRestore" not in dputs_body
            and "LOS_IntLock" not in dprintf_active
            and "LOS_IntRestore" not in dprintf_active
        )
    dputs_disasm = try_disassemble("dputs") or try_disassemble("printf")
    dputs_elf_no_intlock = (
        "LOS_IntLock" not in dputs_disasm
        and "LOS_IntRestore" not in dputs_disasm
    )
    runtime_console_offenders: list[str] = []
    if installed_src.is_dir():
        for source_path in sorted(installed_src.rglob("*.c")):
            rel = source_path.relative_to(installed_src).as_posix()
            if rel in ("app/route_car_main.c", "motion/calibration_diag.c"):
                continue
            active = strip_c_comments(
                source_path.read_text(encoding="utf-8", errors="replace")
            )
            calls_console_write = (
                rel != "serial/uart1_port.c"
                and "uart1_port_console_write" in active
            )
            if re.search(r"\b(?:printf|dputs)\s*\(", active) or calls_console_write:
                runtime_console_offenders.append(rel)
    add_check(
        "no_long_console_print_with_interrupts_disabled",
        dputs_source_ok and dputs_elf_no_intlock and not runtime_console_offenders,
        {
            "dprintf_source_ok": dputs_source_ok,
            "dputs_elf_no_intlock": dputs_elf_no_intlock,
            "runtime_console_offenders": runtime_console_offenders,
        },
    )
    uart_port_c_path = installed_src / "serial/uart1_port.c"
    uart_port_source = ""
    if uart_port_c_path.is_file():
        uart_port_source = strip_c_comments(
            uart_port_c_path.read_text(encoding="utf-8", errors="replace")
        )
    route_uart_init_calls = call_sequence(route_board_init_disasm)
    reset_idx = next(
        (i for i, c in enumerate(route_uart_init_calls) if c == "usart_reset"), -1
    )
    usart_init_idx = next(
        (i for i, c in enumerate(route_uart_init_calls) if c == "usart_init"), -1
    )
    usart_enable_indices = [
        i for i, c in enumerate(route_uart_init_calls) if c == "usart_enable"
    ]
    usart_enable_idx = usart_enable_indices[-1] if usart_enable_indices else -1
    usart_reset_before_config = (
        reset_idx >= 0
        and (usart_init_idx < 0 or reset_idx < usart_init_idx)
        and (usart_enable_idx < 0 or reset_idx < usart_enable_idx)
    )
    add_check(
        "uart_board_init_resets_usart_before_config",
        "usart_reset(USART1)" in uart_port_source
        and usart_reset_before_config,
        {
            "source_has_usart_reset_usart1": "usart_reset(USART1)" in uart_port_source,
            "route_uart_board_init_calls": route_uart_init_calls,
            "usart_reset_index": reset_idx,
            "usart_init_index": usart_init_idx,
            "usart_enable_index": usart_enable_idx,
        },
    )

    # ---- heap / MAP / memory budget ---------------------------------------
    map_info = parse_map(map_path)
    map_symbols = {name: info["address"] for name, info in map_info["symbols"].items()}

    def sym_addr(name: str) -> int:
        value = nm_symbols.get(name, {}).get("address")
        if value is None:
            value = map_symbols.get(name, 0)
        return value

    heap_start = sym_addr("__heap_start")
    heap_end = sym_addr("__heap_end")
    heap_length_symbol = sym_addr("__heap_lenth") or sym_addr("__heap_lenth")
    stack_limit = sym_addr("__stack_limit")
    stack_end = sym_addr("__stack_end")
    estack = sym_addr("_estack")
    data_section = map_info["sections"].get(".data", {"size": 0})
    bss_section = map_info["sections"].get(".bss", {"size": 0})
    os_mem_disasm = disassemble("OsMemSystemInit")
    fence_disasm = disassemble("LOS_MemInit")
    memory = check_memory_boundaries(
        heap_start=heap_start,
        heap_end=heap_end,
        heap_length_symbol=heap_length_symbol or None,
        stack_limit=stack_limit,
        stack_end=stack_end,
        estack=estack,
        data_size=data_section["size"],
        bss_size=bss_section["size"],
        reserve_text=map_info["symbols"].get("__stack_limit", {}).get("expr", ""),
        os_mem_disasm=os_mem_disasm,
    )
    memory["map_vs_elf_symbols_match"] = all(
        sym_addr(name) == map_symbols.get(name, sym_addr(name))
        for name in (
            "__heap_start",
            "__heap_end",
            "__stack_limit",
            "__stack_end",
            "_estack",
        )
    )
    memory["checks"]["map_vs_elf_symbols_match"] = memory["map_vs_elf_symbols_match"]
    memory["checks"]["osmem_init_calls_los_mem_init"] = "<LOS_MemInit>" in os_mem_disasm
    memory["pass"] = all(memory["checks"].values())
    flash_symbols = dict(map_symbols)
    for name in (
        "__calibration_start",
        "__calibration_end",
        "_flash_end",
    ):
        if name not in flash_symbols and name in nm_symbols:
            flash_symbols[name] = nm_symbols[name]["address"]
    flash_layout = check_flash_layout(
        elf_sections=sections,
        program_headers=program_headers,
        map_sections=map_info["sections"],
        symbols=flash_symbols,
        bin_size=len(bin_data),
    )
    flash_checks = flash_layout["checks"]
    flash_intact = (
        flash_checks["bin_within_252k_limit"]
        and flash_checks["flash_end_symbol_present"]
        and flash_checks["flash_end_symbol_within_limit"]
        and flash_checks["no_load_segment_or_section_exceeds_flash_limit"]
    )
    add_check(
        "flash_image_and_load_segments_within_252k",
        flash_intact,
        {
            "bin_bytes": len(bin_data),
            "flash_limit_bytes": FLASH_LIMIT_BYTES,
            "flash_end_symbol": flash_layout["details"]["symbols"]["_flash_end"],
            "out_of_bounds_load_segments": flash_layout["details"][
                "out_of_bounds_load_segments"
            ],
            "out_of_bounds_sections": flash_layout["details"]["out_of_bounds_sections"],
        },
    )
    add_check(
        "calibration_region_symbols_present_and_match",
        flash_checks["calibration_symbols_present"]
        and flash_checks["calibration_symbols_match_reserved_region"],
        flash_layout["details"]["symbols"],
    )
    add_check(
        "no_load_or_section_overlap_calibration_region",
        flash_checks["no_elf_load_segment_overlaps_calibration"]
        and flash_checks["no_elf_section_or_map_lma_overlaps_calibration"],
        {
            "calibration_region": CALIBRATION_REGION,
            "overlap_segments": flash_layout["details"]["calibration_overlap_segments"],
            "overlap_sections": flash_layout["details"]["calibration_overlap_sections"],
        },
    )
    memory["flash"] = {
        "base": f"0x{FLASH_BASE:08x}",
        "limit_bytes": FLASH_LIMIT_BYTES,
        "limit": f"0x{FLASH_LIMIT:08x}",
        "flash_end_symbol": flash_symbols.get("_flash_end"),
        "bin_bytes": len(bin_data),
        "flash_used_bytes": (
            flash_symbols["_flash_end"] - FLASH_BASE
            if "_flash_end" in flash_symbols
            else None
        ),
        "calibration_region": CALIBRATION_REGION,
        "fits": bool(flash_intact),
        "layout_checks": flash_checks,
    }
    memory["checks"]["flash_fits"] = bool(flash_intact)
    add_check(
        "calibration_flash_is_reserved",
        flash_symbols.get("__calibration_start") == CALIBRATION_START
        and flash_symbols.get("__calibration_end") == CALIBRATION_END
        and bool(flash_intact),
        {
            "start": (
                hex(flash_symbols["__calibration_start"])
                if "__calibration_start" in flash_symbols
                else None
            ),
            "end": (
                hex(flash_symbols["__calibration_end"])
                if "__calibration_end" in flash_symbols
                else None
            ),
            "application_bytes": len(bin_data),
        },
    )
    memory["ram"] = {
        "base": f"0x{RAM_BASE:08x}",
        "top": f"0x{RAM_TOP:08x}",
        "size_bytes": RAM_SIZE,
        "data_bytes": data_section["size"],
        "bss_bytes": bss_section["size"],
        "static_bytes": data_section["size"] + bss_section["size"],
        "heap_bytes": heap_end - heap_start,
        "stack_region_bytes": stack_end - stack_limit,
        "accounted_bytes": memory["accounted_ram_bytes"],
        "remaining_bytes": RAM_SIZE - memory["accounted_ram_bytes"],
    }
    memory["map_sections"] = {
        "flash": {
            name: {"address": info["address"], "size": info["size"]}
            for name, info in map_info["flash_sections"].items()
        },
        "ram": {
            name: {"address": info["address"], "size": info["size"]}
            for name, info in map_info["ram_sections"].items()
        },
    }
    add_check(
        "heap_and_stack_linker_boundaries",
        memory["pass"],
        {key: value for key, value in memory.items() if key not in ("map_sections",)},
    )
    add_check(
        "target_config_heap_uses_linker_symbols",
        _target_config_ok(root),
        "LOSCFG_SYS_HEAP_SIZE must reference __heap_end - __heap_start and not 200*1024",
    )

    # ---- product layout / serial configuration ----------------------------
    layout = check_layout(root)
    for name, ok in layout["checks"].items():
        add_check(f"layout_{name}", ok, layout["details"].get(name))
    serial_source_ok = check_serial_source(root)
    add_check(
        "source_serial_init_uses_usart1_pa9_pa10_and_rx",
        serial_source_ok["ok"],
        serial_source_ok["detail"],
    )

    # ---- resource table ----------------------------------------------------
    resource_path_arg = common.resolve_path(args.resource_table) if args.resource_table else None
    resource_source_sha = None
    if resource_path_arg and resource_path_arg.is_file():
        resource_json = common.read_json(resource_path_arg)
        resource_table = resources._normalize_table(resource_json)
        resource_source = resource_table.get(
            "source_export",
            {
                "format": "json",
                "path": str(resource_path_arg),
                "relative_path": resource_path_arg.name,
                "sha256": common.sha256_file(resource_path_arg),
                "export_complete": False,
            },
        )
        resource_source_sha = common.sha256_file(resource_path_arg)
        resource_table_path = str(resource_path_arg)
    else:
        src_root = root / "vendor/hihope/route_car/demo/route_car"
        try:
            resource_table, resource_source = resources.load_source_export(src_root)
            resource_table_path = resource_source["path"]
            resource_source_sha = resource_source["sha256"]
        except (FileNotFoundError, ValueError, json.JSONDecodeError) as exc:
            resource_table = None
            resource_source = {"error": str(exc)}
            resource_table_path = None
    resource_validation = (
        resources.validate_resource_table(resource_table)
        if resource_table is not None
        else {"checks": {"resource_table_export_present": False}, "details": {"error": resource_source}, "pass": False}
    )
    add_check(
        "resource_table_exported_and_valid",
        resource_validation["pass"],
        {
            "path": resource_table_path,
            "source_export": resource_source,
            "checks": resource_validation["checks"],
            "details": resource_validation["details"],
        },
    )
    resource_summary = None
    if resource_table is not None:
        resource_summary = {
            "threads": resource_table.get("threads", []),
            "queues": resource_table.get("queues", []),
            "mutexes": resource_table.get("mutexes", []),
            "buffers": resource_table.get("buffers", []),
            "peripherals": resource_table.get("peripherals", []),
            "reserved_unused": resource_table.get("reserved_unused", []),
            "source_export": resource_source,
        }
        # Cross-check USART1 pins/vector against resource table.
        usart_entries = [
            p
            for p in resource_table.get("peripherals", [])
            if "usart1" in str(p.get("resource", "") + " " + p.get("purpose", "")).lower()
        ]
        usart_table_ok = bool(usart_entries) and any(
            {"PA9", "PA10"}.issubset(
                {str(pin).upper() for pin in entry.get("pins", [])}
            )
            and entry.get("vector") == "USART1_IRQHandler"
            for entry in usart_entries
        )
        add_check(
            "resource_table_usart1_pins_and_vector",
            usart_table_ok,
            usart_entries,
        )
        # Verify allocation order numbers are unique across objects.
        orders: list[int] = []
        for key in ("threads", "queues", "mutexes", "buffers"):
            for item in resource_table.get(key, []):
                if isinstance(item.get("create_order"), int):
                    orders.append(item["create_order"])
        add_check(
            "resource_create_order_unique",
            len(orders) == len(set(orders)) and bool(orders),
            {"orders": sorted(orders)},
        )
        # Integrated metadata must not claim EXINT implemented while the ELF
        # handler is weak/missing; all four strong handlers are required.
        exint_vectors_found: set[str] = set()
        exint_status_issues = []
        for entry in resource_table.get("peripherals", []):
            text = " ".join(
                str(entry.get(key, "") or "")
                for key in ("resource", "purpose", "irq", "vector")
            )
            if not any(handler in text for handler in EXINT_HANDLERS):
                continue
            if entry.get("vector"):
                exint_vectors_found.add(str(entry.get("vector")))
            status_text = str(entry.get("status", "")).lower()
            if LEGACY_PHASE_01_EXINT_STATUS in status_text or "weak" in status_text:
                exint_status_issues.append(entry)
        exint_resource_ok = all(
            handler in exint_vectors_found for handler in EXINT_HANDLERS
        ) and not exint_status_issues
        add_check(
            "resource_table_exint_vectors_match_strong_handlers",
            exint_resource_ok,
            {
                "vectors_found": sorted(exint_vectors_found),
                "required_vectors": list(EXINT_HANDLERS),
                "weak_or_reserved_entries": exint_status_issues,
            },
        )

    # ---- static buffer symbol sizes vs real ELF/MAP -----------------------
    buffer_symbol_budget_report: dict[str, Any] | None = None
    if resource_table is not None:
        buffer_symbol_budget_report = check_buffer_symbol_budgets(
            resource_table,
            elf_symbols,
            root=root,
            nm=nm,
            map_static_ram_bytes=data_section["size"] + bss_section["size"],
        )
        add_check(
            "resource_table_buffer_symbol_budgets_match_elf",
            buffer_symbol_budget_report["pass"],
            buffer_symbol_budget_report["details"],
        )
    else:
        add_check(
            "resource_table_buffer_symbol_budgets_match_elf",
            False,
            {"error": "resource table unavailable for buffer symbol budget check"},
        )

    # ---- resource table / MAP size record ---------------------------------
    declared_budget = (
        resource_validation.get("details", {}).get("static_budget_estimate", {})
        if isinstance(resource_validation, dict)
        else {}
    )
    flash_used_bytes = (
        flash_symbols["_flash_end"] - FLASH_BASE
        if "_flash_end" in flash_symbols
        else None
    )
    resource_table_map_size = {
        "declared": declared_budget,
        "map": {
            "flash_base": f"0x{FLASH_BASE:08x}",
            "flash_limit": f"0x{FLASH_LIMIT:08x}",
            "flash_limit_bytes": FLASH_LIMIT_BYTES,
            "flash_bin_bytes": len(bin_data),
            "flash_used_bytes": flash_used_bytes,
            "flash_end_symbol": flash_symbols.get("_flash_end"),
            "ram_base": f"0x{RAM_BASE:08x}",
            "ram_size_bytes": RAM_SIZE,
            "ram_static_bytes": data_section["size"] + bss_section["size"],
            "ram_accounted_bytes": memory["accounted_ram_bytes"],
            "flash_sections": memory["map_sections"]["flash"],
            "ram_sections": memory["map_sections"]["ram"],
        },
        "map_size_bytes": data_section["size"] + bss_section["size"],
    }
    add_check(
        "resource_table_and_map_sizes_recorded",
        bool(declared_budget)
        and resource_table_map_size["map"]["flash_bin_bytes"] > 0
        and resource_table_map_size["map"]["ram_static_bytes"] >= 0,
        resource_table_map_size,
    )
    buffer_symbol_budget_summary = None
    if buffer_symbol_budget_report is not None:
        budget_details = buffer_symbol_budget_report["details"]
        buffer_symbol_budget_summary = {
            "pass": buffer_symbol_budget_report["pass"],
            "checks": buffer_symbol_budget_report["checks"],
            "symbol_source": budget_details["symbol_source"],
            "elf_file_scopes": budget_details["elf_file_scopes"],
            "resolved_symbol_count": budget_details["resolved_symbol_count"],
            "resolved_required_symbol_count": budget_details[
                "resolved_required_symbol_count"
            ],
            "resolved_optional_symbol_count": budget_details[
                "resolved_optional_symbol_count"
            ],
            "missing_symbols": budget_details["missing_symbols"],
            "missing_required_symbols": budget_details[
                "missing_required_symbols"
            ],
            "missing_optional_symbols": budget_details[
                "missing_optional_symbols"
            ],
            "optional_symbols_present": budget_details[
                "optional_symbols_present"
            ],
            "optional_symbols_absent": budget_details[
                "optional_symbols_absent"
            ],
            "ambiguous_symbols": budget_details["ambiguous_symbols"],
            "duplicate_declared_symbols": budget_details[
                "duplicate_declared_symbols"
            ],
            "duplicate_resolved_symbols": budget_details[
                "duplicate_resolved_symbols"
            ],
            "duplicate_elf_symbols": budget_details["duplicate_elf_symbols"],
            "cross_tu_same_name_symbols": budget_details[
                "cross_tu_same_name_symbols"
            ],
            "over_budget_errors": budget_details["over_budget_errors"],
            "listed_symbol_bytes_total": budget_details[
                "listed_symbol_bytes_total"
            ],
            "compiler_local_bytes_total": budget_details[
                "compiler_local_bytes_total"
            ],
            "effective_buffer_bytes_total": budget_details[
                "effective_buffer_bytes_total"
            ],
            "registered_buffer_bytes": budget_details["registered_buffer_bytes"],
            "map_static_ram_bytes": budget_details["map_static_ram_bytes"],
        }

    # ---- result ------------------------------------------------------------
    failed = [entry for entry in checks if not entry["ok"]]
    result: dict[str, Any] = {
        "schema_version": 1,
        "product": PRODUCT,
        "build_variant": "diagnostic" if diagnostic else "release",
        "diagnostic": diagnostic,
        "generated_at": common.now_iso(),
        "scope": (
            "host-side ELF/MAP/resource verification of the integrated route_car "
            "image: four strong encoder EXINT vectors, 96 KiB RAM, 252 KiB flash "
            "with LMA/calibration-reserve gate, early parking, OEN/CCTRL, USART "
            "reset and bounded console output. Hardware observations are separate."
        ),
        "root": str(root),
        "artifacts": {
            "bin": bin_meta,
            "elf": elf_meta,
            "hex": hex_meta,
            "map": map_meta,
        },
        "tools": {
            "arm_nm": str(nm),
            "arm_objdump": str(objdump),
            "arm_readelf": str(readelf),
            "arm_objcopy": str(objcopy),
            "gcc_version": common.tool_version(
                [str(nm).replace("arm-none-eabi-nm", "arm-none-eabi-gcc"), "--version"]
            ).get("version", ""),
        },
        "elf": {
            "entry_point": f"0x{elf_entry:08x}",
            "sections": sections,
            "vectors": vectors,
            "exint": exint_summary,
            "initcall": {
                "entries": init_names,
                "expected_entry": expected_entry_symbol,
                "pointer_ok": initcall_pointer_ok,
                "function_address": (
                    f"0x{route_entry_addr:08x}" if route_entry_addr is not None else None
                ),
            },
            "symbols": {
                name: {
                    "address": f"0x{nm_symbols[name]['address']:08x}",
                    "type": nm_types[name],
                }
                for name in (
                    "Reset_Handler",
                    "RouteCarEntry",
                    "USART1_IRQHandler",
                    "OsTickHandler",
                    "route_uart_board_init",
                    "route_uart_putchar",
                    "EXINT0_IRQHandler",
                    "EXINT2_IRQHandler",
                    "EXINT9_5_IRQHandler",
                    "EXINT15_10_IRQHandler",
                    "Default_Handler",
                    "__heap_start",
                    "__heap_end",
                    "__stack_limit",
                    "__stack_end",
                    "_estack",
                )
                if name in nm_symbols
            },
            "forbidden_demo_symbols": forbidden_symbols,
            "test_hooks": {
                "symbols": test_hooks,
                "strings": string_hooks,
                "expected_symbols": hook_policy["expected_symbols"],
                "missing_expected": hook_policy["missing_expected"],
                "diagnostic": diagnostic,
            },
            "module_symbols": module_symbol_report,
        },
        "test_hooks": {
            "diagnostic": diagnostic,
            "symbols": test_hooks,
            "strings": string_hooks,
            "expected_symbols": hook_policy["expected_symbols"],
            "missing_expected": hook_policy["missing_expected"],
            "allowed": diagnostic,
            "pass": hook_policy["pass"],
        },
        "boot": {
            "main_calls": main_calls,
            "early_park_index": early_idx,
            "board_early_park_calls": board_early_calls,
            "board_park_motors_calls": board_park_calls,
            "route_car_entry_calls": route_entry_calls,
            "uart_print_init_calls": call_sequence(uart_init_disasm),
            "fputc_calls": call_sequence(fputc_disasm),
            "route_uart_board_init_calls": call_sequence(route_board_init_disasm),
            "route_uart_putchar_calls": call_sequence(route_putchar_disasm),
        },
        "serial": {
            "usart1": {
                "vector": usart_vec,
                "strong_bindings": usart_bindings["strong"],
                "weak_bindings": usart_bindings["weak"],
                "disasm_references_usart1_base": usart_base_ref,
            },
            "source_checks": serial_source_ok["detail"],
        },
        "heap": memory,
        "map": {
            "path": map_info["path"],
            "sha256": map_info["sha256"],
            "sections": map_info["sections"],
            "symbols": map_info["symbols"],
        },
        "layout": layout,
        "resource_table": {
            "path": resource_table_path,
            "sha256": resource_source_sha,
            "source_export": resource_source,
            "validation": resource_validation,
            "table": resource_summary,
            "map_size": resource_table_map_size,
            "buffer_symbol_budgets": buffer_symbol_budget_summary,
        },
        "resource_table_map_size": resource_table_map_size,
        "flash_layout": flash_layout,
        "checks": checks,
        "failed_checks": [entry["name"] for entry in failed],
        "pass": not failed,
    }
    return result


def _target_config_ok(root: Path) -> bool:
    path = root / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
    if not path.is_file():
        return False
    text = path.read_text(encoding="utf-8", errors="replace")
    return (
        "LOSCFG_SYS_HEAP_SIZE" in text
        and "__heap_end" in text
        and "__heap_start" in text
        and "200*1024" not in text
    )


def check_layout(root: Path) -> dict[str, Any]:
    installed = root / "vendor/hihope/route_car"
    checks: dict[str, bool] = {}
    details: dict[str, Any] = {}
    required = [
        "BUILD.gn",
        "config.json",
        "ohos.build",
        "kernel_configs/debug.config",
        "hals/utils/sys_param/BUILD.gn",
        "hals/utils/sys_param/hal_sys_param.c",
        "hals/utils/token/BUILD.gn",
        "hals/utils/token/hal_token.c",
        "demo/route_car/BUILD.gn",
    ]
    missing = [rel for rel in required if not (installed / rel).is_file()]
    checks["required_files_present"] = not missing
    details["required_files_present"] = {"missing": missing}

    try:
        config = common.read_json(installed / "config.json")
        ohos_build = common.read_json(installed / "ohos.build")
    except (OSError, ValueError) as exc:
        config, ohos_build = {}, {}
        details["json_error"] = str(exc)
    checks["config_route_car"] = (
        config.get("product_name") == PRODUCT
        and config.get("board") == "slhsp104"
        and config.get("kernel_type") == "liteos_m"
        and config.get("product_adapter_dir") == "//vendor/hihope/route_car/hals"
    )
    details["config_route_car"] = {
        "product_name": config.get("product_name"),
        "board": config.get("board"),
        "kernel_type": config.get("kernel_type"),
        "product_adapter_dir": config.get("product_adapter_dir"),
    }
    module_list = [
        module
        for part in ohos_build.get("parts", {}).values()
        for module in part.get("module_list", [])
    ]
    checks["ohos_build_route_car"] = (
        "//vendor/hihope/route_car:route_car" in module_list
        and ohos_build.get("subsystem") == "product_route_car"
    )
    details["ohos_build_route_car"] = {"module_list": module_list, "subsystem": ohos_build.get("subsystem")}
    build_gn_path = installed / "BUILD.gn"
    if build_gn_path.is_file():
        build_gn = strip_gn_comments(build_gn_path.read_text(encoding="utf-8", errors="replace"))
        checks["build_gn_links_route_car_app"] = (
            '"route_car_app"' in build_gn
            and '"bootstrap"' in build_gn
            and '"broadcast"' in build_gn
            and "led_demo" not in build_gn
            and "demo_group" not in build_gn
            and "//vendor/hihope/route_car/demo/route_car:route_car_app" in build_gn
        )
        details["build_gn_links_route_car_app"] = "whole-archive libs bootstrap/broadcast/route_car_app"
    else:
        checks["build_gn_links_route_car_app"] = False
        details["build_gn_links_route_car_app"] = "missing BUILD.gn"
    demo_dir = installed / "demo"
    demo_children = sorted(p.name for p in demo_dir.iterdir()) if demo_dir.is_dir() else []
    checks["only_route_car_demo_installed"] = demo_children == ["route_car"]
    details["only_route_car_demo_installed"] = demo_children
    course_dir = root / "vendor/hihope/HIHOPE-HH-SLHSP104"
    checks["course_product_directory_preserved"] = (
        (course_dir / "config.json").is_file() and (course_dir / "BUILD.gn").is_file()
    )
    details["course_product_directory_preserved"] = str(course_dir)
    return {"checks": checks, "details": details, "pass": all(checks.values())}


def check_serial_source(root: Path) -> dict[str, Any]:
    board_h = root / "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h"
    board_c = root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
    uart_h = root / "vendor/hihope/route_car/demo/route_car/serial/uart1_port.h"
    uart_c = root / "vendor/hihope/route_car/demo/route_car/serial/uart1_port.c"
    detail: dict[str, Any] = {"files": {}}
    ok = True
    for label, path in (
        ("board_h", board_h),
        ("board_c", board_c),
        ("uart1_port_h", uart_h),
        ("uart1_port_c", uart_c),
    ):
        detail["files"][label] = {"path": str(path), "exists": path.is_file()}
        if not path.is_file():
            if label == "uart1_port_h":
                continue  # port may declare elsewhere; reported, ELF checks enforce
            ok = False
    if board_h.is_file():
        active_h = strip_c_comments(board_h.read_text(encoding="utf-8", errors="replace"))
        detail["board_h_no_usart2_dma"] = (
            "USART2" not in active_h
            and not re.search(r"^\s*#define\s+PRINT_UART\w*\s+.*GPIOD", active_h, re.M)
            and "DMA_CH_RX" not in active_h
            and "DMA_CH_TX" not in active_h
            and "USART2_RECV_CALLBACK" not in active_h
        )
        ok = ok and detail["board_h_no_usart2_dma"]
    if board_c.is_file():
        active_c = strip_c_comments(board_c.read_text(encoding="utf-8", errors="replace"))
        detail["board_c_delegates"] = (
            "route_uart_board_init" in active_c
            and "route_uart_putchar" in active_c
            and "USART2_IRQHandler" not in active_c
            and "Usart2_send" not in active_c
            and "DMA_CH_RX" not in active_c
            and "DMA_CH_TX" not in active_c
        )
        ok = ok and detail["board_c_delegates"]
    if uart_c.is_file():
        text = uart_c.read_text(encoding="utf-8", errors="replace")
        active = strip_c_comments(text)
        detail["uart_port_markers"] = {
            "route_uart_board_init": "route_uart_board_init" in text,
            "route_uart_putchar": "route_uart_putchar" in text,
            "usart1": "USART1" in active,
            "pa9": "PA9" in active or "GPIO_PINS_9" in active,
            "pa10": "PA10" in active or "GPIO_PINS_10" in active,
            "115200": "115200" in active,
            "rx_ring_1024": "1024" in active,
            "usart1_irq_handler": "USART1_IRQHandler" in active,
        }
        # Detailed host tests own buffer semantics; here require interface names,
        # USART1 PA9/PA10 and 115200 configuration markers.
        required = [
            "route_uart_board_init",
            "route_uart_putchar",
            "USART1",
            "115200",
            "USART1_IRQHandler",
        ]
        source_ok = all(marker in active for marker in required) and (
            ("PA9" in active or "GPIO_PINS_9" in active)
            and ("PA10" in active or "GPIO_PINS_10" in active)
        )
        detail["uart_port_source_markers"] = source_ok
        ok = ok and source_ok
    detail["ok"] = ok
    return {"ok": ok, "detail": detail}


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Verify route_car foundation firmware")
    parser.add_argument("--root", default=os.environ.get("ROOT", os.path.expanduser("~/ohos-route-car")))
    parser.add_argument("--elf", required=True)
    parser.add_argument("--bin", required=True)
    parser.add_argument("--hex", required=True)
    parser.add_argument("--map", required=True)
    parser.add_argument("--resource-table", default="")
    parser.add_argument(
        "--variant",
        choices=("release", "diagnostic"),
        default="",
        help="Build variant; release (default) rejects all test hooks, "
        "diagnostic requires the ROUTE_CAR_TEST_HOOKS injection symbols.",
    )
    parser.add_argument(
        "--diagnostic",
        action="store_true",
        help="Alias for --variant diagnostic.",
    )
    parser.add_argument(
        "--out",
        default=str(PROJECT_ROOT / "evidence/build/foundation_check.json"),
    )
    args = parser.parse_args(argv)
    if args.diagnostic:
        args.variant = "diagnostic"
    elif not args.variant:
        args.variant = "release"
    result = verify(args)
    out_path = common.resolve_path(args.out)
    digest = common.write_json(out_path, result)
    print(
        f"PASS={result['pass']} checks={len(result['checks'])} "
        f"failed={len(result['failed_checks'])}"
    )
    for entry in result["checks"]:
        if not entry["ok"]:
            print(f"FAIL {entry['name']}: {entry['detail']}")
    print(f"OUT={out_path}")
    print(f"OUT_SHA256={digest}")
    return 0 if result["pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
