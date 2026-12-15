#!/usr/bin/env python3
"""Static resource table schema, source export and uniqueness checks."""
from __future__ import annotations

import copy
import hashlib
import json
import re
from pathlib import Path
from typing import Any

SOURCE_JSON_CANDIDATES = (
    "platform/route_car_resources.json",
    "route_car_resources.json",
    "platform/resources.json",
    "resources.json",
)
SOURCE_HEADER_CANDIDATES = (
    "platform/route_car_resources.h",
    "route_car_resources.h",
)


def baseline_resource_table() -> dict[str, Any]:
    return {
        "schema_version": 1,
        "product": "route_car",
        "threads": [
            {
                "name": "motion",
                "owner": "02/04",
                "stack_bytes": 2048,
                "priority": "above_normal",
                "period_ms": 10,
                "static_storage": True,
                "create_order": 1,
            },
            {
                "name": "serial_rx_cmd",
                "owner": "03",
                "stack_bytes": 2048,
                "priority": "normal",
                "static_storage": True,
                "create_order": 2,
            },
            {
                "name": "serial_tx",
                "owner": "03",
                "stack_bytes": 2048,
                "priority": "normal",
                "static_storage": True,
                "create_order": 3,
            },
            {
                "name": "sampling",
                "owner": "05",
                "stack_bytes": 2048,
                "priority": "normal",
                "static_storage": True,
                "create_order": 4,
            },
        ],
        "queues": [
            {
                "name": "tx_control_q",
                "owner": "03",
                "count": 8,
                "msg_size": 256,
                "static_storage": True,
                "create_order": 5,
            },
            {
                "name": "tx_telemetry_slot",
                "owner": "03",
                "count": 1,
                "msg_size": 256,
                "static_storage": True,
                "create_order": 6,
            },
            {
                "name": "serial_cmd_q",
                "owner": "03/04",
                "count": 16,
                "msg_size": 32,
                "static_storage": True,
                "create_order": 7,
            },
            {
                "name": "sample_job_q",
                "owner": "04/05",
                "count": 4,
                "msg_size": 48,
                "static_storage": True,
                "create_order": 8,
            },
            {
                "name": "sample_result_q",
                "owner": "04/05",
                "count": 4,
                "msg_size": 48,
                "static_storage": True,
                "create_order": 9,
            },
        ],
        "mutexes": [
            {
                "name": "state_mutex",
                "owner": "02/04",
                "static_storage": True,
                "create_order": 10,
            },
            {
                "name": "result_mutex",
                "owner": "04/05",
                "static_storage": True,
                "create_order": 11,
            },
            {
                "name": "calibration_mutex",
                "owner": "02",
                "static_storage": True,
                "create_order": 12,
            },
            {
                "name": "adc_mutex",
                "owner": "05",
                "static_storage": True,
                "create_order": 13,
            },
        ],
        "buffers": [
            {
                "name": "rx_ring",
                "owner": "01/03",
                "bytes": 1024,
                "kind": "static byte ring",
                "create_order": 14,
            }
        ],
        "peripherals": [
            {
                "resource": "TMR2 CH1/CH2",
                "pins": ["PA0", "PA1"],
                "owner": "02",
                "purpose": "M1 PWM (PWM mode B, active low)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR2 CH3/CH4",
                "pins": ["PB10", "PB11"],
                "owner": "02",
                "purpose": "M2 PWM (shared TMR2, CCTRL 0x1111)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR4 CH3/CH4",
                "pins": ["PD14", "PD15"],
                "owner": "02",
                "purpose": "M3 PWM (CCTRL 0x1100)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "TMR9 CH1/CH2",
                "pins": ["PE5", "PE6"],
                "owner": "02",
                "purpose": "M4 PWM (CCTRL 0x0011)",
                "irq": None,
                "vector": None,
                "init_owner": "motor",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT2 encoder M1",
                "pins": ["PA2", "PA3"],
                "owner": "02",
                "purpose": "M1 encoder EXINT2 strong vector",
                "irq": "EXINT2",
                "vector": "EXINT2_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT0 encoder M2",
                "pins": ["PB0", "PB1"],
                "owner": "02",
                "purpose": "M2 encoder EXINT0 strong vector",
                "irq": "EXINT0",
                "vector": "EXINT0_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT15_10 encoder M3",
                "pins": ["PB13", "PB12"],
                "owner": "02",
                "purpose": "M3 encoder EXINT15_10 strong vector",
                "irq": "EXINT15_10",
                "vector": "EXINT15_10_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "EXINT9_5 encoder M4",
                "pins": ["PB9", "PB8"],
                "owner": "02",
                "purpose": "M4 encoder EXINT9_5 strong vector",
                "irq": "EXINT9_5",
                "vector": "EXINT9_5_IRQHandler",
                "init_owner": "encoder",
                "status": "reserved_for_02",
            },
            {
                "resource": "USART1",
                "pins": ["PA9", "PA10"],
                "owner": "01/03",
                "purpose": "CH340 bidirectional command/result 115200 8N1",
                "irq": "USART1",
                "vector": "USART1_IRQHandler",
                "init_owner": "uart1_port",
                "status": "implemented_01",
            },
            {
                "resource": "ADC2_IN4 MQ-2",
                "pins": ["PA4"],
                "owner": "05",
                "purpose": "MQ-2 gas ADC2 channel 4",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "ADC2_IN6 PM2.5",
                "pins": ["PA6"],
                "owner": "05",
                "purpose": "PM2.5 ADC2 channel 6",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "PC8 PM2.5 LED",
                "pins": ["PC8"],
                "owner": "05",
                "purpose": "PM2.5 LED pulse drive",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "PC1",
                "pins": ["PC1"],
                "owner": "01",
                "purpose": "status LED",
                "irq": None,
                "vector": None,
                "init_owner": "board_init",
                "status": "implemented_01",
            },
            {
                "resource": "TMR3",
                "pins": [],
                "owner": "05",
                "purpose": "PM2.5 pulse timing, internal 1 MHz, no pin mux",
                "irq": None,
                "vector": None,
                "init_owner": "sensor_adc",
                "status": "reserved_for_05",
            },
            {
                "resource": "SysTick / LiteOS tick",
                "pins": [],
                "owner": "kernel",
                "purpose": "1000 Hz LiteOS tick and monotonic time",
                "irq": "SysTick",
                "vector": "OsTickHandler",
                "init_owner": "kernel",
                "status": "kernel",
            },
        ],
        "reserved_unused": [
            "TMR1",
            "TMR5",
            "TMR6",
            "TMR7",
            "TMR8",
            "TMR10",
            "TMR11",
            "DMA",
            "USART2",
            "I2C3",
            "SPI2",
            "PC2 buzzer",
        ],
    }


REQUIRED_THREADS = ("motion", "serial_rx_cmd", "serial_tx", "sampling")
REQUIRED_QUEUES = (
    "tx_control_q",
    "tx_telemetry_slot",
    "serial_cmd_q",
    "sample_job_q",
    "sample_result_q",
)
REQUIRED_MUTEX_KEYWORDS = ("state", "result", "calibration", "adc")
REQUIRED_BUFFERS = ("rx_ring",)
REQUIRED_PINS = (
    "PA0",
    "PA1",
    "PB10",
    "PB11",
    "PD14",
    "PD15",
    "PE5",
    "PE6",
    "PA2",
    "PA3",
    "PB0",
    "PB1",
    "PB13",
    "PB12",
    "PB9",
    "PB8",
    "PA9",
    "PA10",
    "PA4",
    "PA6",
    "PC8",
    "PC1",
)
REQUIRED_VECTORS = (
    "EXINT0_IRQHandler",
    "EXINT2_IRQHandler",
    "EXINT9_5_IRQHandler",
    "EXINT15_10_IRQHandler",
    "USART1_IRQHandler",
    "OsTickHandler",
)

REQUIRED_PERIPHERAL_MATCHERS: tuple[tuple[str, callable], ...] = (
    ("TMR2 CH1/CH2", lambda s, pins: "tmr2" in s and "ch1" in s),
    ("TMR2 CH3/CH4", lambda s, pins: "tmr2" in s and "ch3" in s),
    ("TMR4 CH3/CH4", lambda s, pins: "tmr4" in s and "ch3" in s),
    ("TMR9 CH1/CH2", lambda s, pins: "tmr9" in s and "ch1" in s),
    ("EXINT0", lambda s, pins: "exint0" in s),
    ("EXINT2", lambda s, pins: "exint2" in s),
    ("EXINT9_5", lambda s, pins: "exint9_5" in s or "exint9" in s),
    ("EXINT15_10", lambda s, pins: "exint15" in s),
    ("USART1", lambda s, pins: "usart1" in s),
    (
        "ADC2_IN4",
        lambda s, pins: "adc2_in4" in s or ("adc2" in s and ("pa4" in pins or "ch4" in s)),
    ),
    (
        "ADC2_IN6",
        lambda s, pins: "adc2_in6" in s or ("adc2" in s and ("pa6" in pins or "ch6" in s)),
    ),
    ("PC8", lambda s, pins: "pc8" in pins or "pc8" in s),
    ("PC1", lambda s, pins: "pc1" in pins or "pc1" in s),
    ("TMR3", lambda s, pins: "tmr3" in s),
    ("SysTick", lambda s, pins: "systick" in s or "ostick" in s or "tick" in s),
)


def _normalize_table(data: Any) -> dict[str, Any]:
    if not isinstance(data, dict):
        raise ValueError("resource table JSON must be an object")
    if "resource_table" in data and isinstance(data["resource_table"], dict):
        data = data["resource_table"]
    required = ["threads", "queues", "mutexes", "buffers", "peripherals"]
    missing = [key for key in required if not isinstance(data.get(key), list)]
    if missing:
        raise ValueError(f"resource table JSON missing list fields: {missing}")
    table = copy.deepcopy(data)
    table.setdefault("schema_version", 1)
    table.setdefault("product", "route_car")
    table.setdefault("reserved_unused", [])
    # Accept name as alias for peripheral resource.
    for item in table["peripherals"]:
        if "resource" not in item and "name" in item:
            item["resource"] = item["name"]
        item.setdefault("pins", [])
        item.setdefault("owner", "")
        item.setdefault("purpose", "")
        item.setdefault("irq", None)
        item.setdefault("vector", None)
        item.setdefault("status", "")
    return table


def _parse_header_macros(header: Path) -> dict[str, int]:
    macros: dict[str, int] = {}
    text = header.read_text(encoding="utf-8", errors="replace")
    for match in re.finditer(
        r"^\s*#\s*define\s+([A-Za-z_][A-Za-z0-9_]*)\s+(0x[0-9A-Fa-f]+|\d+)[uUlL]*\b",
        text,
        re.M,
    ):
        try:
            macros[match.group(1)] = int(match.group(2), 0)
        except ValueError:
            continue
    return macros


def _merge_header_macros(table: dict[str, Any], macros: dict[str, int]) -> list[str]:
    applied: list[str] = []
    upper_to_value = {key.upper(): (key, value) for key, value in macros.items()}

    def find_macro(*tokens: str, exclude: tuple[str, ...] = ()) -> tuple[str, int] | None:
        for upper, (original, value) in upper_to_value.items():
            if all(token in upper for token in tokens) and not any(
                bad in upper for bad in exclude
            ):
                return original, value
        return None

    for thread in table.get("threads", []):
        name = str(thread.get("name", "")).upper()
        if not name:
            continue
        found = find_macro(name, "STACK")
        if found:
            thread["stack_bytes"] = found[1]
            applied.append(f"{found[0]}->threads[{thread.get('name')}].stack_bytes")

    for queue in table.get("queues", []):
        name = str(queue.get("name", "")).upper()
        if not name:
            continue
        # Drop common Q suffix for macro matching (TX_CONTROL_Q -> TX_CONTROL).
        stem = name[:-2] if name.endswith("_Q") else name
        found_size = find_macro(stem, "MSG", "SIZE")
        if found_size:
            queue["msg_size"] = found_size[1]
            applied.append(f"{found_size[0]}->queues[{queue.get('name')}].msg_size")
        for token in ("COUNT", "DEPTH", "CAPACITY", "LEN"):
            found_count = find_macro(stem, token, exclude=("MSG",))
            if found_count:
                queue["count"] = found_count[1]
                applied.append(f"{found_count[0]}->queues[{queue.get('name')}].count")
                break

    for buffer in table.get("buffers", []):
        name = str(buffer.get("name", "")).upper()
        if "RX_RING" in name or name == "RX_RING":
            found = find_macro("RX_RING", "BYTES")
            if not found:
                found = find_macro("RX_RING", "SIZE")
            if found:
                buffer["bytes"] = found[1]
                applied.append(f"{found[0]}->buffers[{buffer.get('name')}].bytes")

    return applied


def load_source_export(src_root: Path) -> tuple[dict[str, Any], dict[str, Any]]:
    """Load route_car resource table exported by firmware/src.

    Preferred: platform/route_car_resources.json.
    Fallback: platform/route_car_resources.h numeric macros merged onto the
    documented 01 baseline; the report marks export_complete=false so the
    parent can align the src export interface.
    """
    json_path = next(
        (src_root / rel for rel in SOURCE_JSON_CANDIDATES if (src_root / rel).is_file()),
        None,
    )
    if json_path is not None:
        data = json.loads(json_path.read_text(encoding="utf-8"))
        table = _normalize_table(data)
        source_export = {
            "format": "json",
            "path": str(json_path),
            "relative_path": json_path.relative_to(src_root).as_posix(),
            "sha256": hashlib.sha256(json_path.read_bytes()).hexdigest(),
            "export_complete": True,
        }
        table["source_export"] = source_export
        return table, source_export

    header_path = next(
        (src_root / rel for rel in SOURCE_HEADER_CANDIDATES if (src_root / rel).is_file()),
        None,
    )
    if header_path is not None:
        macros = _parse_header_macros(header_path)
        table = baseline_resource_table()
        applied = _merge_header_macros(table, macros)
        source_export = {
            "format": "header_macros",
            "path": str(header_path),
            "relative_path": header_path.relative_to(src_root).as_posix(),
            "sha256": hashlib.sha256(header_path.read_bytes()).hexdigest(),
            "export_complete": False,
            "macro_count": len(macros),
            "applied_macros": applied,
            "note": (
                "Header fallback uses the documented 01 resource baseline with "
                "numeric macro overrides; add platform/route_car_resources.json "
                "for the complete source-exported table."
            ),
        }
        table["source_export"] = source_export
        return table, source_export

    raise FileNotFoundError(
        "resource table export missing from firmware/src; expected one of "
        f"{list(SOURCE_JSON_CANDIDATES + SOURCE_HEADER_CANDIDATES)} under {src_root}"
    )


def validate_resource_table(table: dict[str, Any]) -> dict[str, Any]:
    checks: dict[str, Any] = {}
    details: dict[str, Any] = {}

    threads = table.get("threads", [])
    queues = table.get("queues", [])
    mutexes = table.get("mutexes", [])
    buffers = table.get("buffers", [])
    peripherals = table.get("peripherals", [])

    thread_names = [str(item.get("name", "")) for item in threads]
    queue_names = [str(item.get("name", "")) for item in queues]
    mutex_names = [str(item.get("name", "")) for item in mutexes]
    buffer_names = [str(item.get("name", "")) for item in buffers]

    checks["threads_present_unique"] = (
        len(thread_names) == len(set(thread_names))
        and all(name in thread_names for name in REQUIRED_THREADS)
    )
    checks["queues_present_unique"] = (
        len(queue_names) == len(set(queue_names))
        and all(name in queue_names for name in REQUIRED_QUEUES)
    )
    checks["mutexes_present_unique"] = (
        len(mutex_names) == len(set(mutex_names))
        and all(
            any(keyword in name.lower() for name in mutex_names)
            for keyword in REQUIRED_MUTEX_KEYWORDS
        )
    )
    checks["buffers_present_unique"] = (
        len(buffer_names) == len(set(buffer_names))
        and all(name in buffer_names for name in REQUIRED_BUFFERS)
    )

    invalid_sizes = []
    for thread in threads:
        if not isinstance(thread.get("stack_bytes"), int) or thread["stack_bytes"] <= 0:
            invalid_sizes.append(f"thread:{thread.get('name')}:stack_bytes")
    for queue in queues:
        if (
            not isinstance(queue.get("count"), int)
            or queue["count"] <= 0
            or not isinstance(queue.get("msg_size"), int)
            or queue["msg_size"] <= 0
        ):
            invalid_sizes.append(f"queue:{queue.get('name')}:count/msg_size")
    for buffer in buffers:
        if not isinstance(buffer.get("bytes"), int) or buffer["bytes"] <= 0:
            invalid_sizes.append(f"buffer:{buffer.get('name')}:bytes")
    checks["positive_capacities"] = not invalid_sizes
    details["invalid_sizes"] = invalid_sizes

    # Peripheral coverage and uniqueness of pins / irq / vector / resource id.
    pin_owners: dict[str, list[str]] = {}
    irq_owners: dict[str, list[str]] = {}
    vector_owners: dict[str, list[str]] = {}
    resource_names: list[str] = []
    for item in peripherals:
        resource = str(item.get("resource", "")).strip()
        resource_names.append(resource)
        for pin in item.get("pins", []) or []:
            pin_owners.setdefault(str(pin).upper(), []).append(resource)
        irq = item.get("irq")
        if irq:
            irq_owners.setdefault(str(irq), []).append(resource)
        vector = item.get("vector")
        if vector:
            vector_owners.setdefault(str(vector), []).append(resource)

    duplicate_resources = sorted({name for name in resource_names if resource_names.count(name) > 1})
    duplicate_pins = {pin: owners for pin, owners in pin_owners.items() if len(owners) > 1}
    duplicate_irqs = {irq: owners for irq, owners in irq_owners.items() if len(owners) > 1}
    duplicate_vectors = {
        vector: owners for vector, owners in vector_owners.items() if len(owners) > 1
    }
    checks["peripheral_resource_unique"] = not duplicate_resources and all(resource_names)
    checks["pins_unique"] = not duplicate_pins
    checks["irq_unique"] = not duplicate_irqs
    checks["vectors_unique"] = not duplicate_vectors
    details["duplicate_resources"] = duplicate_resources
    details["duplicate_pins"] = duplicate_pins
    details["duplicate_irqs"] = duplicate_irqs
    details["duplicate_vectors"] = duplicate_vectors

    missing_pins = [pin for pin in REQUIRED_PINS if pin.upper() not in pin_owners]
    missing_vectors = [vector for vector in REQUIRED_VECTORS if vector not in vector_owners]
    entries = []
    for item in peripherals:
        pins = " ".join(str(pin).upper() for pin in item.get("pins", []) or [])
        text = " ".join(
            str(item.get(key, "") or "")
            for key in ("resource", "purpose", "irq", "vector", "status")
        ).lower()
        entries.append((text, pins))
    missing_peripherals = []
    for label, matcher in REQUIRED_PERIPHERAL_MATCHERS:
        if not any(matcher(text, pins) for text, pins in entries):
            missing_peripherals.append(label)
    checks["required_pins_covered"] = not missing_pins
    checks["required_vectors_covered"] = not missing_vectors
    checks["required_peripherals_covered"] = not missing_peripherals
    details["missing_pins"] = missing_pins
    details["missing_vectors"] = missing_vectors
    details["missing_peripherals"] = missing_peripherals

    owner_map = {str(item.get("resource", "")): str(item.get("owner", "")) for item in peripherals}
    checks["all_peripherals_have_owner"] = all(owner_map.values())
    details["owners"] = owner_map

    details["coverage"] = {
        "threads": thread_names,
        "queues": queue_names,
        "mutexes": mutex_names,
        "buffers": buffer_names,
        "peripheral_count": len(peripherals),
        "pin_count": len(pin_owners),
        "vector_count": len(vector_owners),
    }

    budget = {
        "thread_stacks_bytes": sum(
            int(t.get("stack_bytes", 0)) for t in threads if isinstance(t.get("stack_bytes"), int)
        ),
        "queue_storage_bytes": sum(
            int(q.get("count", 0)) * int(q.get("msg_size", 0))
            for q in queues
            if isinstance(q.get("count"), int) and isinstance(q.get("msg_size"), int)
        ),
        "buffer_bytes": sum(
            int(b.get("bytes", 0)) for b in buffers if isinstance(b.get("bytes"), int)
        ),
        "mutex_count": len(mutexes),
    }
    budget["static_total_bytes"] = (
        budget["thread_stacks_bytes"]
        + budget["queue_storage_bytes"]
        + budget["buffer_bytes"]
    )
    details["static_budget_estimate"] = budget

    return {
        "checks": checks,
        "details": details,
        "pass": all(bool(value) for value in checks.values()),
    }
