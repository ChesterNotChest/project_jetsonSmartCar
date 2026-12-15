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
FLASH_LIMIT = 0x08000000 + 1000 * 1024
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
    r"route_car_test_hook",
    r"ROUTE_CAR_TEST_HOOKS",
    r"__test_hook",
)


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
        sections[name] = {
            "type": stype,
            "address": int(addr, 16),
            "offset": int(offset, 16),
            "size": int(size, 16),
        }
    return sections


def parse_elf_symbols(text: str) -> list[dict[str, Any]]:
    symbols: list[dict[str, Any]] = []
    pattern = re.compile(
        r"^\s*\d+:\s+([0-9a-fA-F]+)\s+(\d+|0x[0-9a-fA-F]+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(\S+)\s+(.+)$"
    )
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
        symbols.append(
            {
                "name": name,
                "value": int(value, 16),
                "size": size_int,
                "type": stype,
                "bind": bind,
                "vis": vis,
                "ndx": ndx,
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

    # ---- EXINT reserved for 02 --------------------------------------------
    exint_report: dict[str, Any] = {}
    any_exint_strong = False
    all_exint_valid = True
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
            )
            status = "implemented"
        else:
            valid = True
            status = "reserved_for_02"
        all_exint_valid = all_exint_valid and valid
        exint_report[handler] = {
            "status": status,
            "strong_count": strong_count,
            "weak_count": len(bindings["weak"]),
            "vector": vec,
            "vector_valid": valid,
            "owner_phase": "02-calibrate-wheel-motion",
            "note": (
                "reserved for 02; vector currently uses weak default handler"
                if status == "reserved_for_02"
                else "strong handler present in ELF"
            ),
        }
    add_check(
        "exint_vectors_consistent_with_phase_01_reservation",
        all_exint_valid,
        exint_report,
    )
    # Expose a concise phase-01 statement: weak handlers are reserved, not faked.
    exint_summary = {
        "phase_01_status": "reserved_for_02" if not any_exint_strong else "strong_handler_present",
        "any_strong_definition": any_exint_strong,
        "reserved_handlers": [
            name
            for name, info in exint_report.items()
            if info["status"] == "reserved_for_02"
        ],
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
        and len(route_entry_defs) >= 1,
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
    test_hooks = sorted(
        {
            symbol["name"]
            for symbol in elf_symbols
            if symbol["ndx"] != "UND"
            and any(
                re.search(pattern, symbol["name"], re.I) for pattern in TEST_HOOK_PATTERNS
            )
        }
    )
    string_hooks = [
        marker.decode("ascii", "replace")
        for marker in (b"ROUTE_CAR_TEST_HOOKS", b"route_car_test_")
        if marker in bin_data
    ]
    add_check(
        "release_build_has_no_test_hooks",
        not test_hooks and not string_hooks,
        {"symbols": test_hooks, "strings": string_hooks},
    )

    # ---- BSP wrapper / boot order disassembly -----------------------------
    def disassemble(symbol: str) -> str:
        return run_tool(objdump, ["-d", f"--disassemble={symbol}", str(elf)])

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
    memory["flash"] = {
        "base": f"0x{FLASH_BASE:08x}",
        "limit_bytes": FLASH_LIMIT - FLASH_BASE,
        "bin_bytes": len(bin_data),
        "flash_end_symbol": map_symbols.get("_flash_end"),
        "flash_used_bytes": (
            map_symbols["_flash_end"] - FLASH_BASE
            if "_flash_end" in map_symbols
            else None
        ),
        "fits": len(bin_data) <= (FLASH_LIMIT - FLASH_BASE)
        and (
            "_flash_end" not in map_symbols
            or map_symbols["_flash_end"] <= FLASH_LIMIT
        ),
    }
    memory["checks"]["flash_fits"] = bool(memory["flash"]["fits"])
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
        # Do not claim EXINT implemented in resource metadata while the ELF
        # only carries weak default handlers (change 02 owns the strong ones).
        reserved_handlers = set(exint_summary["reserved_handlers"])
        overclaimed = []
        for entry in resource_table.get("peripherals", []):
            text = " ".join(
                str(entry.get(key, "") or "")
                for key in ("resource", "purpose", "irq", "vector")
            )
            if not any(handler in text for handler in reserved_handlers):
                continue
            if "implemented" in str(entry.get("status", "")).lower():
                overclaimed.append(entry)
        add_check(
            "resource_table_exint_status_reserved_not_implemented",
            not overclaimed,
            {
                "reserved_handlers": sorted(reserved_handlers),
                "overclaimed": overclaimed,
            },
        )

    # ---- result ------------------------------------------------------------
    failed = [entry for entry in checks if not entry["ok"]]
    result: dict[str, Any] = {
        "schema_version": 1,
        "product": PRODUCT,
        "generated_at": common.now_iso(),
        "scope": (
            "host-side ELF/MAP/resource verification only; strong EXINT handlers "
            "belong to change 02 and are reported as reserved_for_02 when weak"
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
            "test_hooks": {"symbols": test_hooks, "strings": string_hooks},
        },
        "boot": {
            "main_calls": main_calls,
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
        },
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
        "--out",
        default=str(PROJECT_ROOT / "evidence/build/foundation_check.json"),
    )
    args = parser.parse_args(argv)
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
