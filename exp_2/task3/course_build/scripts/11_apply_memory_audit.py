#!/usr/bin/env python3
"""Apply the independent heap/RAM audit to the build check report.

This does not touch the course attachments or the firmware. It only updates
the machine-readable check report and prints the resulting status.
"""
from __future__ import annotations

import json
from pathlib import Path

CHECK = Path(
    "/mnt/e/project_jetsonSmartCar/exp_2/task3/logs/course_led.check.json"
)

audit = {
    "blocking": True,
    "flash_approved": False,
    "firmware_unchanged": True,
    "report": "logs/course_led.memory-audit.log",
    "json": "logs/course_led.memory-audit.json",
    "summary": "logs/course_led.memory-audit-summary.txt",
    "target_config": "device/soc/artery/at32f4xx/liteos_m/include/target_config.h:99",
    "heap_start": "0x20001cf0",
    "configured_heap_size": "0x32000 (200*1024 = 204800 bytes)",
    "declared_heap_end": "0x20033cf0",
    "linker_heap_end": "0x20016000",
    "stack_limit": "0x20016400",
    "ram_end": "0x20018000",
    "allowed_heap_bytes": 82704,
    "configured_minus_allowed_bytes": 122096,
    "beyond_ram_bytes": 113904,
    "beyond_stack_limit_bytes": 121072,
    "stack_region_bytes": 7168,
    "os_mem_system_init": "kernel/liteos_m/kernel/src/mm/los_memory.c:2237 calls LOS_MemInit(m_aucSysMem0, LOSCFG_SYS_HEAP_SIZE)",
    "disassembly": {
        "function": "OsMemSystemInit",
        "address": "0x08007b8c",
        "configured_size_immediate": "0x32000",
        "heap_start_literal": "0x20001cf0",
        "end_node_writes": ["0x20033ce8", "0x20033cec"],
    },
    "prior_checks_missed_memory": True,
}

report = json.loads(CHECK.read_text(encoding="utf-8"))
report["build_checks_passed"] = bool(report.get("passed", True))
report["build_checks_total"] = len(report.get("checks", {}))
report["overall_status"] = "BUILD_PASS_FLASH_BLOCKED"
report["passed"] = False
report["flash_approved"] = False
report["hardware_tested"] = False
report["memory_audit"] = audit
report["blocking_findings"] = [
    "Course target_config.h:99 configures a 200 KiB system heap from 0x20001cf0, "
    "but the linker only permits 82,704 bytes up to __heap_end=0x20016000 in a "
    "96 KiB RAM ending at 0x20018000.",
    "OsMemSystemInit calls LOS_MemInit with LOSCFG_SYS_HEAP_SIZE (0x32000); "
    "the linked code writes the pool end node at 0x20033ce8/0x20033cec, "
    "113,904 bytes beyond the RAM end.",
    "The declared heap covers the linker stack region [0x20016400, 0x20018000); "
    "do not flash course_led.bin before fixing the heap configuration/linker "
    "layout and re-auditing a rebuild.",
]
caveat = (
    "Memory audit (2026-12-08): the build and the 18 link-level checks pass, "
    "but the course heap configuration is out of bounds; the firmware is not "
    "flash-approved. See logs/course_led.memory-audit.log."
)
if caveat not in report.get("caveats", []):
    report.setdefault("caveats", []).insert(0, caveat)
CHECK.write_text(
    json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
)
print("updated", CHECK)
print("overall_status:", report["overall_status"])
print("passed:", report["passed"], "build_checks_passed:", report["build_checks_passed"])
