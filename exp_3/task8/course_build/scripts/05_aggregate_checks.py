#!/usr/bin/env python3
"""Aggregate the six Task 8 static reports and build logs."""
from __future__ import annotations

import datetime as dt
import json
import re
from pathlib import Path

DELIV = Path("/mnt/e/project_jetsonSmartCar/exp_3/task8")
LOGS = DELIV / "logs"
VARIANTS = [
    "task8_delay",
    "task8_thread",
    "task8_mutex",
    "task8_msgq",
    "task8_semaphore",
    "task8_chassis",
]


def read(path: Path) -> str:
    return path.read_text(encoding="utf-8", errors="replace").replace("\r\n", "\n")


def main() -> int:
    entries: dict[str, dict] = {}
    total_checks = 0
    total_failed = 0
    all_pass = True

    for variant in VARIANTS:
        report_path = LOGS / f"{variant}.check.json"
        if not report_path.is_file():
            raise SystemExit(f"missing verification report: {report_path}")
        report = json.loads(read(report_path))
        build_text = read(LOGS / f"{variant}.build.log")

        rc_match = re.search(r"BUILD_EXIT_CODE=(\d+)", build_text)
        build_rc = int(rc_match.group(1)) if rc_match else None
        cost_match = re.search(r"Cost time:\s+(\S+)", build_text)
        compiler_warnings = len(
            re.findall(r"\.(?:c|h|cc|cpp):\d+(?::\d+)?: warning:", build_text)
        )
        compiler_errors = len(
            re.findall(r"\.(?:c|h|cc|cpp):\d+(?::\d+)?: error:", build_text)
        )
        build_ok = build_rc == 0 and "HIHOPE-HH-SLHSP104 build success" in build_text
        checks = report["checks"]
        failed = report["failed_checks"]
        total_checks += len(checks)
        total_failed += len(failed)
        all_pass = all_pass and report["pass"] and build_ok \
            and compiler_errors == 0 and compiler_warnings == 0

        entries[variant] = {
            "bin": report["bin"],
            "hex": report["hex"],
            "elf": report["elf"],
            "size": report["size"].splitlines()[0],
            "build": {
                "exit_code": build_rc,
                "success_marker": "HIHOPE-HH-SLHSP104 build success" in build_text,
                "compiler_warnings": compiler_warnings,
                "compiler_errors": compiler_errors,
                "cost_time": cost_match.group(1) if cost_match else None,
            },
            "heap": report["heap"],
            "serial_config": report["serial_config"],
            "checks_total": len(checks),
            "checks_failed": failed,
            "pass": report["pass"] and build_ok,
        }

    shas = [entry["bin"]["sha256"] for entry in entries.values()]
    duplicate_shas = len(shas) != len(set(shas))

    aggregate = {
        "generated_at": dt.datetime.now().astimezone().isoformat(timespec="seconds"),
        "scope": (
            "Task 8 host-side build and static verification only; no hardware, "
            "no flashing, no serial port opened"
        ),
        "tree": "/home/chest/ohos-task8-course",
        "variants": entries,
        "total_checks": total_checks,
        "total_failed_checks": total_failed,
        "duplicate_bin_sha256": duplicate_shas,
        "all_pass": all_pass and not duplicate_shas,
    }
    (LOGS / "task8.check.json").write_text(
        json.dumps(aggregate, ensure_ascii=False, indent=2) + "\n",
        encoding="utf-8",
    )

    lines = [
        "=== Task 8 build/static verification summary ===",
        aggregate["generated_at"],
        f"all_pass={aggregate['all_pass']}",
        f"total_checks={total_checks} total_failed={total_failed}",
        f"duplicate_bin_sha256={duplicate_shas}",
        "",
        (
            f"{'variant':<16} {'bin':>7} {'sha256[:16]':<16} "
            f"{'checks':>6} {'fail':>4} {'heap_used':>10} {'build_rc':>8} "
            f"{'cc_warn':>7} {'cc_err':>6} {'cost':>8}"
        ),
        "-" * 110,
    ]
    for variant, entry in entries.items():
        heap_used = entry["heap"]["heap_end_minus_start"]
        lines.append(
            f"{variant:<16} {entry['bin']['size']:>7} "
            f"{entry['bin']['sha256'][:16]:<16} "
            f"{entry['checks_total']:>6} {len(entry['checks_failed']):>4} "
            f"{heap_used:>10} {str(entry['build']['exit_code']):>8} "
            f"{entry['build']['compiler_warnings']:>7} "
            f"{entry['build']['compiler_errors']:>6} "
            f"{str(entry['build']['cost_time']):>8}"
        )
    lines += ["", "=== failures ==="]
    failures = []
    for variant, entry in entries.items():
        if entry["checks_failed"]:
            failures.append(f"{variant}: {', '.join(entry['checks_failed'])}")
        if entry["build"]["compiler_warnings"] or entry["build"]["compiler_errors"]:
            failures.append(
                f"{variant}: compiler warnings={entry['build']['compiler_warnings']} "
                f"errors={entry['build']['compiler_errors']}"
            )
    lines += failures or ["none"]
    (LOGS / "TASK8_CHECK_SUMMARY.txt").write_text(
        "\n".join(lines) + "\n", encoding="utf-8"
    )

    print(f"ALL_PASS={aggregate['all_pass']} checks={total_checks} "
          f"failed={total_failed} duplicate_shas={duplicate_shas}")
    print(LOGS / "TASK8_CHECK_SUMMARY.txt")
    return 0 if aggregate["all_pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
