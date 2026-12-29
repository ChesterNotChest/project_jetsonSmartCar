#!/usr/bin/env python3
"""Verify thread stack budgets against real ARM stack-usage records.

The gate compiles all 28 route_car application sources from the prepared
workspace/source tree with the course ARM GCC 10.3 toolchain and the real
release flags (including the BUILD.gn cflags_c ordering that overrides the
toolchain's global -O0), then collects GCC -fstack-usage records and checks
explicitly reviewed call chains for the critical first-connect operations
LOAD / DEFAULTS / SAVE / GET / DIAG.

Application frames are measured; libc formatting and RTOS/kernel calls are
accounted for with explicit conservative reserves. Indirect calls are detected with
arm-none-eabi-objdump and are either resolved to reviewed target frames or
marked unresolved and charged a conservative reserve.

This script is intentionally self-contained (standard library only) and is
safe to call from verify.ps1 after prepare_workspace.sh and before build.
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any, Iterable

SCHEMA_VERSION = 1
PRODUCT = "route_car"
EXPECTED_SOURCE_COUNT = 28

# Conservative reserves.  These are deliberately documented as budget reserves,
# not exact measurements of libc/kernel stacks; only the 28 application TUs are
# compiled with -fstack-usage.
LIBC_FORMAT_RESERVE_BYTES = 512
# Cortex-M4F extended exception frame plus software-saved core/FP registers.
RTOS_CONTEXT_RESERVE_BYTES = 256
RTOS_API_RESERVE_BYTES = 256
UNRESOLVED_INDIRECT_CALL_RESERVE_BYTES = 256

RESERVE_POLICY = {
    "libc_format_reserve_bytes": LIBC_FORMAT_RESERVE_BYTES,
    "rtos_context_reserve_bytes": RTOS_CONTEXT_RESERVE_BYTES,
    "rtos_api_reserve_bytes": RTOS_API_RESERVE_BYTES,
    "unresolved_indirect_call_reserve_bytes": UNRESOLVED_INDIRECT_CALL_RESERVE_BYTES,
    "statement": (
        "libc 与 RTOS/内核调用使用显式保守预算。应用代码栈帧来自课程 ARM GCC 10.3 "
        "对当前 28 源的 -fstack-usage 记录。间接调用由 objdump 检测，已审查"
        "目标按目标函数栈帧计入，未解析的间接调用按次数加保守余量并在报告中列出。"
    ),
    "measured_scope": "28 application .c files only (firmware/src), not libc/kernel",
}

# Toolchain global defaults observed in the course OpenHarmony build.  Target
# BUILD.gn cflags come first, then these defaults (which include -O0), then
# cflags_c last.  Thus cflags_c ["-Os"] is what actually selects -Os.
TOOLCHAIN_DEFAULT_FLAGS = [
    "-mcpu=cortex-m4",
    "-march=armv7e-m",
    "-mthumb",
    "-mfloat-abi=hard",
    "-mfpu=fpv4-sp-d16",
    "-O0",
    "-ffunction-sections",
    "-g",
    "-DAT_START_F403A_V1",
    "-DTRACE",
    "-DOS_USE_TRACE_SEMIHOSTING_DEBUG",
    "-DAT32F403AVGT7",
    "-DUSE_STDPERIPH_DRIVER",
    "-std=c99",
    "-fno-common",
    "-fno-builtin",
    "-fno-strict-aliasing",
    "-Wall",
    "-fsigned-char",
    "-fstack-protector-all",
    "-Wno-array-bounds",
]

SRC_INCLUDE_SUBDIRS = [
    ".",
    "app",
    "platform",
    "serial",
    "motion",
    "mission",
    "sampling",
]

ROOT_INCLUDE_REQUIRED = [
    "commonlibrary/utils_lite/include",
    "kernel/liteos_m/kal/cmsis",
    "kernel/liteos_m/kernel/include",
    "kernel/liteos_m/utils",
    "kernel/liteos_m/arch/include",
    "kernel/liteos_m/arch/arm/cortex-m4/gcc",
    "device/soc/artery/at32f4xx/liteos_m/include",
    "device/soc/artery/at32f4xx/libraries/drivers/inc",
    "device/soc/artery/at32f4xx/libraries/cmsis/cm4/inc",
    "third_party/cmsis/CMSIS/Core/Include",
    "third_party/cmsis/CMSIS/RTOS2/Include",
]

ROOT_INCLUDE_OPTIONAL = [
    "kernel/liteos_m/arch/arm/common",
    "kernel/liteos_m/arch/arm/include",
    "kernel/liteos_m/kal/libc/newlib/porting/include",
    "kernel/liteos_m/kal/posix/include",
    "third_party/bounds_checking_function/include",
    "device/soc/artery/at32f4xx/liteos_m",
]

THREAD_NAMES = ("motion", "serial_rx_cmd", "serial_tx", "sampling")
FOCUS_OPERATIONS = ("LOAD", "DEFAULTS", "SAVE", "GET", "DIAG")

# Indirect functions whose target is known from the product initialization
# (flash_store_at32_init installs these three callbacks).  The target frame is
# explicitly present in the reviewed chains below; no unresolved reserve is
# charged for these calls, but they remain listed in resolved_indirect_calls.
FLASH_FLASH_STORE_INDIRECT = {
    "platform/flash_store.c:valid_slot": [
        ("platform/flash_store_at32.c", "read_reserved"),
    ],
    "platform/flash_store.c:flash_store_load": [
        ("platform/flash_store_at32.c", "read_reserved"),
    ],
    "platform/flash_store.c:flash_store_save": [
        ("platform/flash_store_at32.c", "read_reserved"),
        ("platform/flash_store_at32.c", "erase_reserved"),
        ("platform/flash_store_at32.c", "program_reserved"),
    ],
}

MOTION_PREFIX = [
    ("platform/route_car_resources.c", "route_car_thread_entry"),
    ("motion/route_car_motion_hooks.c", "route_car_motion_step"),
    ("mission/polyline_mission.c", "mission_step"),
]
MOTION_PERSIST_PREFIX = MOTION_PREFIX + [
    ("mission/mission_hal.c", "mission_hal_persist_execute"),
    ("platform/calibration_persist.c", "calibration_persist_command"),
]
RX_PREFIX = [
    ("platform/route_car_resources.c", "route_car_thread_entry"),
    ("serial/route_service.c", "route_car_serial_rx_thread_body"),
    ("serial/route_service.c", "route_service_poll"),
    ("serial/route_service.c", "route_service_feed_byte"),
    ("serial/route_service.c", "process_frame"),
]

# Explicit reviewed sibling/branch chains.  The gate reports the deepest chain
# per focus operation.  Chains deliberately include the conservative libc/RTOS
# reserves and list every indirect call found by objdump below.
REVIEWED_CHAINS: list[dict[str, Any]] = [
    {
        "id": "MOTION:CALIBRATE_LOAD_read",
        "operation": "LOAD",
        "thread": "motion",
        "frames": MOTION_PERSIST_PREFIX + [
            ("platform/calibration_persist.c", "restore"),
            ("platform/flash_store.c", "flash_store_load"),
            ("platform/flash_store.c", "newest"),
            ("platform/flash_store.c", "valid_slot"),
            ("platform/flash_store_at32.c", "read_reserved"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": FLASH_FLASH_STORE_INDIRECT,
        "notes": "empty/corrupt and read path of CALIBRATE LOAD; flash callback frame included",
    },
    {
        "id": "MOTION:CALIBRATE_LOAD_import",
        "operation": "LOAD",
        "thread": "motion",
        "frames": MOTION_PERSIST_PREFIX + [
            ("platform/calibration_persist.c", "restore"),
            ("motion/calibration.c", "calibration_import_blob"),
            ("motion/calibration.c", "calibration_import_state"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": {},
        "notes": "valid-record restore path; import_blob calls import_state",
    },
    {
        "id": "MOTION:CALIBRATE_DEFAULTS",
        "operation": "DEFAULTS",
        "thread": "motion",
        "frames": MOTION_PERSIST_PREFIX + [
            ("motion/calibration.c", "calibration_command"),
            ("motion/calibration.c", "result_ok"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": {},
        "notes": "DEFAULTS dispatches RESET through calibration_command/result_ok",
    },
    {
        "id": "MOTION:CALIBRATE_SAVE_export",
        "operation": "SAVE",
        "thread": "motion",
        "frames": MOTION_PERSIST_PREFIX + [
            ("motion/calibration.c", "calibration_export_blob"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": {},
        "notes": "SAVE export path before Flash write",
    },
    {
        "id": "MOTION:CALIBRATE_SAVE_flash",
        "operation": "SAVE",
        "thread": "motion",
        "frames": MOTION_PERSIST_PREFIX + [
            ("platform/flash_store.c", "flash_store_save"),
            ("platform/flash_store.c", "newest"),
            ("platform/flash_store.c", "valid_slot"),
            ("platform/flash_store_at32.c", "read_reserved"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": FLASH_FLASH_STORE_INDIRECT,
        "notes": "SAVE erase/program/read callbacks are indirect; max callback frame 24 B included",
    },
    {
        "id": "RX:CALIBRATE_GET_dispatch",
        "operation": "GET",
        "thread": "serial_rx_cmd",
        "frames": RX_PREFIX + [
            ("serial/protocol_port.c", "route_port_calibration_dispatch"),
            ("motion/calibration.c", "calibration_command"),
            ("motion/calibration.c", "result_ok"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": {},
        "notes": "GET parse/build payload/result_ok path",
    },
    {
        "id": "RX:CALIBRATE_GET_reply",
        "operation": "GET",
        "thread": "serial_rx_cmd",
        "frames": RX_PREFIX + [
            ("serial/route_service.c", "send_ok"),
            ("serial/route_service.c", "format_reply"),
            ("serial/protocol_codec.c", "protocol_encode_frame"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": {},
        "notes": "generic OK response formatting path after GET",
    },
    {
        "id": "RX:CALIBRATE_DIAG_dispatch",
        "operation": "DIAG",
        "thread": "serial_rx_cmd",
        "frames": RX_PREFIX + [
            ("serial/protocol_port.c", "route_port_calibration_dispatch"),
            ("platform/calibration_persist.c", "calibration_persist_command"),
            ("platform/flash_store.c", "flash_store_info"),
            ("platform/flash_store.c", "newest"),
            ("platform/flash_store.c", "valid_slot"),
            ("platform/flash_store_at32.c", "read_reserved"),
        ],
        "uses_libc_format": True,
        "uses_rtos_api": True,
        "resolved_indirect_functions": FLASH_FLASH_STORE_INDIRECT,
        "notes": "DIAG reads flash info via indirect read callback then formats payload",
    },
]


class GateError(RuntimeError):
    def __init__(self, message: str, check: str = "gate") -> None:
        super().__init__(message)
        self.check = check


def now_iso() -> str:
    return dt.datetime.now(dt.timezone.utc).astimezone().isoformat(timespec="seconds")


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def resolve_tool(value: str, tool_name: str) -> Path:
    raw = os.path.expanduser(str(value))
    candidate = Path(raw)
    if candidate.is_dir():
        candidate = candidate / tool_name
    if candidate.is_file():
        return candidate.resolve()
    if "/" not in raw and "\\" not in raw:
        found = shutil.which(raw)
        if found:
            return Path(found).resolve()
    raise GateError(f"tool not found: {value!r} (expected {tool_name})", "tools_present")


def parse_gn_list(text: str, key: str) -> list[str]:
    match = re.search(rf"(?m)^\s*{re.escape(key)}\s*=\s*\[(.*?)\]", text, re.S)
    if not match:
        return []
    return re.findall(r'"([^"]*)"', match.group(1))


def parse_gn_sources(text: str) -> list[str]:
    match = re.search(r"(?m)^\s*sources\s*=\s*\[(.*?)\]", text, re.S)
    if not match:
        raise GateError("BUILD.gn missing sources = [...]", "sources_and_build_gn")
    sources = [item for item in re.findall(r'"([^"]*)"', match.group(1)) if item.endswith(".c")]
    return sources


def parse_header_stack_sizes(header_text: str) -> dict[str, int]:
    common_match = re.search(
        r"#define\s+ROUTE_CAR_THREAD_STACK_BYTES\s+\(?\s*(\d+)U?\s*\)?",
        header_text,
    )
    if not common_match:
        raise GateError(
            "ROUTE_CAR_THREAD_STACK_BYTES macro missing from route_car_resources.h",
            "thread_stack_declarations_consistent",
        )
    common = int(common_match.group(1))
    result: dict[str, int] = {}
    for name in THREAD_NAMES:
        macro_names = (
            f"ROUTE_CAR_THREAD_{name.upper()}_STACK_BYTES",
            f"ROUTE_CAR_THREAD_{name.upper()}_STACK",
        )
        value = common
        for macro in macro_names:
            override = re.search(
                rf"#define\s+{macro}\s+\(?\s*(\d+)U?\s*\)?", header_text
            )
            if override:
                value = int(override.group(1))
                break
        result[name] = value
    return result


def parse_resource_json_threads(json_path: Path) -> dict[str, int]:
    data = json.loads(json_path.read_text(encoding="utf-8-sig"))
    result: dict[str, int] = {}
    for entry in data.get("threads", []):
        name = str(entry.get("name", ""))
        if name in THREAD_NAMES:
            result[name] = int(entry.get("stack_bytes", -1))
    return result


def parse_resource_c_threads(c_text: str) -> dict[str, str]:
    result: dict[str, str] = {}
    pattern = re.compile(
        r"\{\s*ROUTE_CAR_RES_THREAD_([A-Z0-9_]+),\s*\"([^\"]+)\",\s*\"[^\"]*\","
        r"\s*ROUTE_CAR_RESTYPE_THREAD,\s*([A-Za-z_][A-Za-z0-9_]*|\d+)U?,",
        re.S,
    )
    for _, name, stack in pattern.findall(c_text):
        if name in THREAD_NAMES:
            result[name] = stack
    return result


def resolve_c_stack_token(
    token: str,
    header_stacks: dict[str, int],
    header_text: str,
) -> int | None:
    if token.isdigit():
        return int(token)
    macro_re = re.search(
        rf"#define\s+{re.escape(token)}\s+\(?\s*(\d+)U?\s*\)?",
        header_text,
    )
    if macro_re:
        return int(macro_re.group(1))
    if token == "ROUTE_CAR_THREAD_STACK_BYTES":
        return header_stacks.get("motion")
    return None


def parse_su_records(su_path: Path, source_root: Path, source_rel: str) -> list[dict[str, Any]]:
    records: list[dict[str, Any]] = []
    text = su_path.read_text(encoding="utf-8", errors="replace")
    for line in text.splitlines():
        if not line.strip():
            continue
        parts = line.split("\t")
        if len(parts) < 3:
            raise GateError(f"malformed stack-usage record in {su_path}: {line!r}", "stack_usage_records_present")
        location, bytes_text, qualifier = parts[0], parts[1], "\t".join(parts[2:])
        match = re.match(r"^(.*):(\d+):(\d+):([^\t]+)$", location)
        if not match:
            raise GateError(f"cannot parse stack-usage location in {su_path}: {location!r}", "stack_usage_records_present")
        raw_path, line_no, col_no, function = match.groups()
        try:
            file_rel = Path(raw_path).resolve().relative_to(source_root.resolve()).as_posix()
        except ValueError:
            file_rel = source_rel
        try:
            frame_bytes = int(bytes_text)
        except ValueError as exc:
            raise GateError(f"invalid stack-usage bytes in {su_path}: {bytes_text!r}") from exc
        records.append(
            {
                "file": file_rel,
                "function": function,
                "bytes": frame_bytes,
                "qualifier": qualifier,
                "source_line": int(line_no),
                "source_col": int(col_no),
            }
        )
    return records


def normalize_function_name(name: str) -> str:
    base = re.sub(r"\.(constprop|part|isra|lto_priv|localalias)(\.\d+)*$", "", name)
    base = re.sub(r"\.\d+$", "", base)
    return base


def function_names_match(spec_name: str, record_name: str) -> bool:
    if spec_name == record_name:
        return True
    if normalize_function_name(spec_name) == normalize_function_name(record_name):
        return True
    return record_name.startswith(spec_name + ".") or spec_name.startswith(record_name + ".")


def find_frame_record(
    records: list[dict[str, Any]],
    file_rel: str,
    function_name: str,
) -> dict[str, Any] | None:
    candidates = [
        record
        for record in records
        if record["file"] == file_rel and function_names_match(function_name, record["function"])
    ]
    if not candidates:
        # Some compilers may inline a wrapper into another file; only accept a
        # unique exact base-name match when the file is not present at all.
        same_name = [
            record
            for record in records
            if function_names_match(function_name, record["function"])
        ]
        if len(same_name) == 1:
            return same_name[0]
        return None
    candidates.sort(key=lambda item: (-item["bytes"], item["function"]))
    return candidates[0]


def scan_indirect_calls(obj_path: Path, objdump: Path) -> dict[str, list[str]]:
    completed = subprocess.run(
        [str(objdump), "-d", str(obj_path)],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
    )
    if completed.returncode != 0:
        raise GateError(
            f"objdump failed for {obj_path.name}: {completed.stdout[-500:]}",
            "indirect_call_scan",
        )
    result: dict[str, list[str]] = {}
    current: str | None = None
    function_re = re.compile(r"^[0-9a-fA-F]+ <([^>]+)>:$")
    indirect_re = re.compile(r"\bblx\s+[a-zA-Z][a-zA-Z0-9]*\b")
    for line in completed.stdout.splitlines():
        match = function_re.match(line.strip())
        if match:
            current = match.group(1)
            continue
        if current and indirect_re.search(line):
            result.setdefault(current, []).append(line.strip())
    return result


def find_disasm_entries(
    disasm_by_file: dict[str, dict[str, list[str]]],
    file_rel: str,
    function_name: str,
) -> list[tuple[str, list[str]]]:
    entries = disasm_by_file.get(file_rel, {})
    matched: list[tuple[str, list[str]]] = []
    for raw_name, instructions in entries.items():
        if function_names_match(function_name, raw_name):
            matched.append((raw_name, instructions))
    return matched


def compiler_version(compiler: Path) -> str:
    try:
        completed = subprocess.run(
            [str(compiler), "--version"],
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=30,
        )
    except OSError as exc:
        raise GateError(f"cannot execute compiler {compiler}: {exc}", "compiler_available") from exc
    output = completed.stdout.strip()
    if completed.returncode != 0 or not output:
        raise GateError(f"compiler --version failed: {output[-500:]}", "compiler_available")
    return output.splitlines()[0].strip()


def effective_optimization(flags: Iterable[str]) -> str | None:
    result: str | None = None
    for flag in flags:
        if re.match(r"^-O(0|1|2|3|g|s|z|fast)$", flag):
            result = flag
    return result


def write_json(path: Path, data: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)


def evaluate_chain(
    chain: dict[str, Any],
    records: list[dict[str, Any]],
    disasm_by_file: dict[str, dict[str, list[str]]],
) -> tuple[dict[str, Any], list[str]]:
    missing: list[str] = []
    frames: list[dict[str, Any]] = []
    frame_sum = 0
    resolved_map = chain.get("resolved_indirect_functions", {})
    resolved_indirect: list[dict[str, Any]] = []
    unresolved_indirect: list[dict[str, Any]] = []
    unresolved_count = 0

    for file_rel, function_name in chain["frames"]:
        record = find_frame_record(records, file_rel, function_name)
        if record is None:
            missing.append(f"{file_rel}:{function_name}")
            continue
        frames.append(
            {
                "file": record["file"],
                "function": record["function"],
                "bytes": record["bytes"],
                "qualifier": record["qualifier"],
                "source_line": record["source_line"],
            }
        )
        frame_sum += record["bytes"]

        disasm_entries = find_disasm_entries(disasm_by_file, record["file"], record["function"])
        for raw_name, instructions in disasm_entries:
            if not instructions:
                continue
            key = f"{record['file']}:{function_name}"
            resolved_targets = resolved_map.get(key)
            if resolved_targets:
                resolved_indirect.append(
                    {
                        "file": record["file"],
                        "function": raw_name,
                        "instruction_count": len(instructions),
                        "instructions": instructions,
                        "status": "resolved_by_reviewed_target",
                        "targets": [f"{f}:{fn}" for f, fn in resolved_targets],
                    }
                )
            else:
                unresolved_count += len(instructions)
                unresolved_indirect.append(
                    {
                        "file": record["file"],
                        "function": raw_name,
                        "instruction_count": len(instructions),
                        "instructions": instructions,
                        "status": "unresolved_indirect_call",
                    }
                )

    libc_reserve = LIBC_FORMAT_RESERVE_BYTES if chain.get("uses_libc_format") else 0
    rtos_context = RTOS_CONTEXT_RESERVE_BYTES
    rtos_api = RTOS_API_RESERVE_BYTES if chain.get("uses_rtos_api") else 0
    indirect_reserve = unresolved_count * UNRESOLVED_INDIRECT_CALL_RESERVE_BYTES
    total = frame_sum + libc_reserve + rtos_context + rtos_api + indirect_reserve
    chain_result = {
        "id": chain["id"],
        "operation": chain["operation"],
        "thread": chain["thread"],
        "frames": frames,
        "frame_sum_bytes": frame_sum,
        "libc_format_reserve_bytes": libc_reserve,
        "rtos_context_reserve_bytes": rtos_context,
        "rtos_api_reserve_bytes": rtos_api,
        "unresolved_indirect_call_count": unresolved_count,
        "unresolved_indirect_call_reserve_bytes": indirect_reserve,
        "required_bytes": total,
        "declared_stack_bytes": None,
        "headroom_bytes": None,
        "pass": False,
        "resolved_indirect_calls": resolved_indirect,
        "unresolved_indirect_calls": unresolved_indirect,
        "notes": chain.get("notes", ""),
    }
    return chain_result, missing


def build_report(args: argparse.Namespace) -> tuple[dict[str, Any], int]:
    root = Path(os.path.expanduser(args.root)).resolve()
    project_root = Path(os.path.expanduser(args.project_root)).resolve()
    out_path = (
        Path(os.path.expanduser(args.out)).resolve()
        if args.out
        else (project_root / "evidence" / "build" / "stack_usage.json").resolve()
    )
    report: dict[str, Any] = {
        "schema_version": SCHEMA_VERSION,
        "product": PRODUCT,
        "generated_at": now_iso(),
        "pass": False,
        "root": str(root),
        "project_root": str(project_root),
        "out": str(out_path),
        "checks": [],
        "failed_checks": [],
        "errors": [],
        "warnings": [],
        "reserve_policy": RESERVE_POLICY,
        "focus_operations": list(FOCUS_OPERATIONS),
        "reviewed_chains": [],
        "operations": {},
        "max_chain": None,
    }

    def add_check(name: str, ok: bool, detail: Any = None) -> bool:
        report["checks"].append({"name": name, "ok": bool(ok), "detail": detail})
        if not ok:
            report["failed_checks"].append(name)
        return bool(ok)

    try:
        add_check("project_root_exists", project_root.is_dir(), str(project_root))
        add_check("root_exists", root.is_dir(), str(root))
        if not project_root.is_dir():
            raise GateError(f"project root missing: {project_root}", "project_root_exists")
        if not root.is_dir():
            raise GateError(f"prepared root missing: {root}", "root_exists")

        # Resolve source tree.
        if args.source_root:
            source_root = Path(os.path.expanduser(args.source_root)).resolve()
        else:
            installed = root / "vendor/hihope/route_car/demo/route_car"
            project_src = project_root / "firmware/src"
            if installed.is_dir():
                source_root = installed.resolve()
            elif project_src.is_dir():
                source_root = project_src.resolve()
            else:
                source_root = installed.resolve()
        report["source_root"] = str(source_root)
        add_check("source_root_exists", source_root.is_dir(), str(source_root))
        if not source_root.is_dir():
            raise GateError(f"source root missing: {source_root}", "source_root_exists")

        # Parse BUILD.gn sources/flags.
        build_gn_path = source_root / "BUILD.gn"
        add_check("build_gn_present", build_gn_path.is_file(), str(build_gn_path))
        if not build_gn_path.is_file():
            raise GateError(f"BUILD.gn missing: {build_gn_path}", "build_gn_present")
        build_gn_text = build_gn_path.read_text(encoding="utf-8")
        sources = parse_gn_sources(build_gn_text)
        cflags = parse_gn_list(build_gn_text, "cflags")
        cflags_c = parse_gn_list(build_gn_text, "cflags_c")
        report["build_flags"] = {
            "build_gn": str(build_gn_path),
            "target_cflags": cflags,
            "target_cflags_c": cflags_c,
            "toolchain_default_flags": TOOLCHAIN_DEFAULT_FLAGS,
            "note": "flag order mirrors OpenHarmony cc: target cflags, toolchain defaults (including -O0), then cflags_c last",
        }
        add_check(
            "build_gn_sources_28",
            len(sources) == EXPECTED_SOURCE_COUNT,
            {"count": len(sources), "expected": EXPECTED_SOURCE_COUNT, "sources": sources},
        )
        missing_sources = [rel for rel in sources if not (source_root / rel).is_file()]
        add_check("required_sources_present", not missing_sources and len(sources) == EXPECTED_SOURCE_COUNT, {"missing": missing_sources})

        header_path = source_root / "platform/route_car_resources.h"
        json_path = source_root / "platform/route_car_resources.json"
        c_path = source_root / "platform/route_car_resources.c"
        header_ok = header_path.is_file()
        json_ok = json_path.is_file()
        c_ok = c_path.is_file()
        add_check(
            "stack_declaration_sources_present",
            header_ok and json_ok and c_ok,
            {"header": header_ok, "json": json_ok, "source": c_ok},
        )
        header_text = header_path.read_text(encoding="utf-8") if header_ok else ""
        header_stacks = parse_header_stack_sizes(header_text) if header_ok else {}
        json_stacks = parse_resource_json_threads(json_path) if json_ok else {}
        c_raw_stacks = parse_resource_c_threads(c_path.read_text(encoding="utf-8")) if c_ok else {}
        c_stacks: dict[str, int] = {}
        for name, token in c_raw_stacks.items():
            value = resolve_c_stack_token(token, header_stacks, header_text)
            if value is not None:
                c_stacks[name] = value
        report["thread_stacks"] = {
            "route_car_resources_h": header_stacks,
            "route_car_resources_json": json_stacks,
            "route_car_resources_c_tokens": c_raw_stacks,
            "route_car_resources_c": c_stacks,
        }
        declarations_ok = (
            header_ok
            and json_ok
            and c_ok
            and all(name in header_stacks for name in THREAD_NAMES)
            and all(header_stacks.get(name) == json_stacks.get(name) for name in THREAD_NAMES)
            and all(header_stacks.get(name) == c_stacks.get(name) for name in THREAD_NAMES)
        )
        add_check(
            "thread_stack_declarations_consistent",
            declarations_ok,
            {
                "header": header_stacks,
                "json": json_stacks,
                "source": c_stacks,
            },
        )

        # Include roots.
        missing_include_roots = [
            rel for rel in ROOT_INCLUDE_REQUIRED if not (root / rel).is_dir()
        ]
        add_check(
            "include_roots_present",
            not missing_include_roots,
            {"missing": missing_include_roots, "root": str(root)},
        )

        # Tools.
        gcc_value = args.compiler or os.environ.get("ROUTE_CAR_ARM_BIN") or os.environ.get("COMPILER") or str(
            Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
        )
        objdump_value = args.objdump or (
            str(Path(os.path.expanduser(gcc_value)).parent / "arm-none-eabi-objdump")
            if not Path(os.path.expanduser(gcc_value)).is_dir()
            else str(Path(os.path.expanduser(gcc_value)) / "arm-none-eabi-objdump")
        )
        compiler: Path | None = None
        objdump: Path | None = None
        try:
            compiler = resolve_tool(gcc_value, "arm-none-eabi-gcc")
            objdump = resolve_tool(objdump_value if args.objdump else str(compiler.parent / "arm-none-eabi-objdump"), "arm-none-eabi-objdump")
        except GateError as exc:
            add_check("tools_present", False, str(exc))
            raise
        report["toolchain"] = {
            "compiler": str(compiler),
            "objdump": str(objdump),
        }
        add_check("tools_present", compiler is not None and objdump is not None, report["toolchain"])

        # Source/header/tool checks must be clean before compiling.
        prerequisite_failed = [
            c["name"] for c in report["checks"] if not c["ok"]
        ]
        if prerequisite_failed:
            raise GateError(
                "prerequisite checks failed: " + ", ".join(prerequisite_failed),
                "prerequisites",
            )

        version = compiler_version(compiler)
        report["toolchain"]["version"] = version
        version_ok = ("10.3" in version) and ("arm-none-eabi" in version.lower())
        add_check("compiler_version_gcc_10_3", version_ok, version)

        # Include flags and effective flags (config.h is only used if already
        # generated by a previous build; it is not a hard prerequisite).
        include_dirs = [source_root / rel for rel in SRC_INCLUDE_SUBDIRS]
        include_dirs += [root / rel for rel in ROOT_INCLUDE_REQUIRED]
        include_dirs += [root / rel for rel in ROOT_INCLUDE_OPTIONAL if (root / rel).is_dir()]
        flags = list(cflags) + list(TOOLCHAIN_DEFAULT_FLAGS) + list(cflags_c)
        config_h = root / "out/slhsp104/route_car/config.h"
        if config_h.is_file():
            flags += ["-imacros", str(config_h)]
        effective_opt = effective_optimization(flags)
        include_flags: list[str] = []
        for include_dir in include_dirs:
            include_flags.extend(["-I", str(include_dir)])
        report["effective_flags"] = {
            "flags": flags,
            "include_flags": include_flags,
            "effective_optimization": effective_opt,
            "cflags_c_used": bool(cflags_c),
            "config_h": str(config_h) if config_h.is_file() else None,
            "config_h_used": config_h.is_file(),
            "include_dirs": [str(path) for path in include_dirs],
        }
        if not cflags_c:
            report["warnings"].append(
                "BUILD.gn has no cflags_c; the toolchain global -O0 later in cflags will win over target -Os"
            )
        elif effective_opt != "-Os":
            report["warnings"].append(
                f"effective optimization is {effective_opt!r}, not '-Os'; check BUILD.gn cflags_c ordering"
            )

        # Compile all 28 sources.
        records: list[dict[str, Any]] = []
        record_files: list[dict[str, Any]] = []
        disasm_by_file: dict[str, dict[str, list[str]]] = {}
        compile_errors: list[dict[str, Any]] = []
        missing_su: list[str] = []
        source_hashes: dict[str, str] = {}
        for rel in sources:
            source_path = source_root / rel
            source_hashes[rel] = sha256_file(source_path)
        report["source_sha256"] = source_hashes

        with tempfile.TemporaryDirectory(prefix="route_car_stack_usage_") as temp_dir:
            temp_path = Path(temp_dir)
            for rel in sources:
                source_path = source_root / rel
                obj_path = temp_path / (rel.replace("/", "__") + ".o")
                command = [
                    str(compiler),
                    *flags,
                    *include_flags,
                    "-fstack-usage",
                    "-c",
                    str(source_path),
                    "-o",
                    str(obj_path),
                ]
                completed = subprocess.run(
                    command,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                )
                if completed.returncode != 0:
                    compile_errors.append(
                        {
                            "source": rel,
                            "returncode": completed.returncode,
                            "output_tail": completed.stdout[-1200:],
                        }
                    )
                    continue
                if not obj_path.is_file():
                    compile_errors.append(
                        {"source": rel, "returncode": completed.returncode, "error": "object file missing"}
                    )
                    continue
                su_path = obj_path.with_suffix(".su")
                if not su_path.is_file():
                    missing_su.append(rel)
                else:
                    parsed = parse_su_records(su_path, source_root, rel)
                    if not parsed:
                        missing_su.append(rel)
                    records.extend(parsed)
                    record_files.append(
                        {
                            "source": rel,
                            "su_file": str(su_path),
                            "record_count": len(parsed),
                        }
                    )
                try:
                    disasm = scan_indirect_calls(obj_path, objdump)
                    disasm_by_file[rel] = disasm
                except GateError as exc:
                    compile_errors.append({"source": rel, "error": str(exc)})

        report["compiled_sources"] = {
            "count": len(sources),
            "success_count": len(sources) - len(compile_errors),
            "records_total": len(records),
            "record_files": record_files,
            "compile_errors": compile_errors,
            "missing_su_files": missing_su,
        }
        add_check("compilation_succeeded", not compile_errors, compile_errors)
        add_check(
            "stack_usage_records_present",
            not missing_su and len(records) > 0 and len(record_files) == len(sources),
            {"missing_su_files": missing_su, "records_total": len(records), "record_files": len(record_files)},
        )
        if compile_errors or missing_su:
            raise GateError(
                "compilation or .su record generation failed",
                "stack_usage_records_present" if missing_su else "compilation_succeeded",
            )

        # Evaluate reviewed chains.
        missing_chain_records: list[str] = []
        chain_results: list[dict[str, Any]] = []
        for chain in REVIEWED_CHAINS:
            result, missing = evaluate_chain(chain, records, disasm_by_file)
            missing_chain_records.extend(missing)
            chain_results.append(result)
        report["missing_chain_records"] = sorted(set(missing_chain_records))
        add_check(
            "reviewed_chains_resolved",
            not missing_chain_records,
            {"missing": sorted(set(missing_chain_records))},
        )

        # Compare against actual per-thread stack declarations.
        declarations_ok = next(
            (c["ok"] for c in report["checks"] if c["name"] == "thread_stack_declarations_consistent"),
            False,
        )
        for result in chain_results:
            thread = result["thread"]
            declared = header_stacks.get(thread, -1)
            result["declared_stack_bytes"] = declared
            result["headroom_bytes"] = declared - result["required_bytes"]
            result["pass"] = (
                declarations_ok
                and declared > 0
                and result["required_bytes"] <= declared
            )
        report["reviewed_chains"] = chain_results
        report["operations"] = {}
        for operation in FOCUS_OPERATIONS:
            candidates = [item for item in chain_results if item["operation"] == operation]
            if not candidates:
                report["operations"][operation] = {
                    "present": False,
                    "pass": False,
                    "deepest_chain": None,
                    "required_bytes": None,
                    "declared_stack_bytes": None,
                    "headroom_bytes": None,
                }
                continue
            deepest = max(candidates, key=lambda item: item["required_bytes"])
            report["operations"][operation] = {
                "present": True,
                "pass": deepest["pass"],
                "deepest_chain": deepest["id"],
                "thread": deepest["thread"],
                "required_bytes": deepest["required_bytes"],
                "frame_sum_bytes": deepest["frame_sum_bytes"],
                "reserves_bytes": deepest["required_bytes"] - deepest["frame_sum_bytes"],
                "declared_stack_bytes": deepest["declared_stack_bytes"],
                "headroom_bytes": deepest["headroom_bytes"],
                "unresolved_indirect_calls": deepest["unresolved_indirect_calls"],
            }
        max_chain = max(chain_results, key=lambda item: item["required_bytes"]) if chain_results else None
        report["max_chain"] = (
            {
                "id": max_chain["id"],
                "operation": max_chain["operation"],
                "thread": max_chain["thread"],
                "required_bytes": max_chain["required_bytes"],
                "declared_stack_bytes": max_chain["declared_stack_bytes"],
                "headroom_bytes": max_chain["headroom_bytes"],
                "pass": max_chain["pass"],
            }
            if max_chain
            else None
        )
        focus_ok = all(
            report["operations"].get(op, {}).get("present", False)
            for op in FOCUS_OPERATIONS
        )
        add_check("focus_operations_covered", focus_ok, list(FOCUS_OPERATIONS))
        stack_fit = declarations_ok and all(item["pass"] for item in chain_results)
        add_check(
            "thread_stack_sufficient",
            stack_fit,
            {
                "declared_stack_bytes": header_stacks,
                "failed_chains": [
                    {
                        "id": item["id"],
                        "operation": item["operation"],
                        "required_bytes": item["required_bytes"],
                        "declared_stack_bytes": item["declared_stack_bytes"],
                        "headroom_bytes": item["headroom_bytes"],
                    }
                    for item in chain_results
                    if not item["pass"]
                ],
            },
        )
        report["pass"] = all(check["ok"] for check in report["checks"])
        return report, 0 if report["pass"] else 1
    except GateError as exc:
        report["errors"].append(str(exc))
        if not any(check["name"] == exc.check for check in report["checks"]):
            add_check(exc.check, False, str(exc))
        else:
            for check in report["checks"]:
                if check["name"] == exc.check:
                    check["ok"] = False
                    check["detail"] = str(exc)
                    if exc.check not in report["failed_checks"]:
                        report["failed_checks"].append(exc.check)
        report["pass"] = False
        return report, 1
    except Exception as exc:  # noqa: BLE001 - report unexpected failures as JSON
        report["errors"].append(f"unexpected error: {exc}")
        add_check("unexpected_error", False, str(exc))
        report["pass"] = False
        return report, 1


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description="Verify route_car thread stack budgets with real ARM -fstack-usage records")
    parser.add_argument(
        "--root",
        default=os.environ.get("ROUTE_CAR_ROOT") or os.environ.get("ROOT") or str(Path.home() / "ohos-route-car"),
        help="prepared OpenHarmony/route_car workspace root (default: ~/ohos-route-car)",
    )
    parser.add_argument(
        "--project-root",
        default=os.environ.get("ROUTE_CAR_PROJECT_ROOT") or str(Path(__file__).resolve().parents[2]),
        help="project root containing evidence/ (default: repository project/)",
    )
    parser.add_argument(
        "--source-root",
        default=os.environ.get("ROUTE_CAR_SOURCE_ROOT", ""),
        help="optional 28-source tree override (default: prepared installed route_car source, else project/firmware/src)",
    )
    parser.add_argument(
        "--compiler",
        default=os.environ.get("ROUTE_CAR_ARM_BIN") or os.environ.get("COMPILER") or str(
            Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"
        ),
        help="arm-none-eabi-gcc binary or its bin directory",
    )
    parser.add_argument(
        "--objdump",
        default=os.environ.get("ROUTE_CAR_OBJDUMP", ""),
        help="arm-none-eabi-objdump binary (default: sibling of compiler)",
    )
    parser.add_argument(
        "--out",
        default="",
        help="output JSON (default: <project-root>/evidence/build/stack_usage.json)",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_arg_parser().parse_args(argv)
    report, code = build_report(args)
    out_path = Path(os.path.expanduser(args.out)).resolve() if args.out else (
        Path(os.path.expanduser(args.project_root)).resolve() / "evidence/build/stack_usage.json"
    )
    try:
        write_json(out_path, report)
    except OSError as exc:
        print(f"ERROR: cannot write stack usage report {out_path}: {exc}", file=sys.stderr)
        return 1
    failed = report.get("failed_checks") or []
    print(
        f"PASS={report.get('pass')} checks={len(report.get('checks', []))} "
        f"failed={len(failed)}"
    )
    for name in failed:
        entry = next((c for c in report.get("checks", []) if c["name"] == name), None)
        print(f"FAIL {name}: {entry.get('detail') if entry else ''}")
    for op in FOCUS_OPERATIONS:
        info = report.get("operations", {}).get(op)
        if info and info.get("present"):
            print(
                f"OP {op}: chain={info['deepest_chain']} required={info['required_bytes']} "
                f"declared={info['declared_stack_bytes']} headroom={info['headroom_bytes']} "
                f"pass={info['pass']}"
            )
    print(f"OUT={out_path}")
    if report.get("errors"):
        print("ERROR: " + "; ".join(report["errors"]), file=sys.stderr)
    return code


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
