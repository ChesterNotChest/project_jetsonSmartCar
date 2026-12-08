#!/usr/bin/env python3
"""Copy the serial build outputs to new, non-overwritten task-3 names.

New names:
  firmware/course_led_serial.bin / .hex / .elf
  logs/course_led_serial.build.log
  logs/course_led_serial.build-summary.txt
  SHA256SUMS.serial

Existing course_led.bin, course_led_heapfix.bin, SHA256SUMS and all existing
logs are left untouched.
"""
from __future__ import annotations

import hashlib
import os
import re
import shutil
import sys
from pathlib import Path

ROOT = Path("/home/chest/ohos-task3-serial")
OUT = ROOT / "out/slhsp104/HIHOPE-HH-SLHSP104"
SRC_BIN = OUT / "bin/HIHOPE-HH-SLHSP104.bin"
SRC_HEX = OUT / "bin/HIHOPE-HH-SLHSP104.hex"
SRC_ELF = OUT / "unstripped/bin/HIHOPE-HH-SLHSP104"
DELIV = Path("/mnt/e/project_jetsonSmartCar/exp_2/task3")
FIRMWARE = DELIV / "firmware"
LOGS = DELIV / "logs"

DEST_BIN = FIRMWARE / "course_led_serial.bin"
DEST_HEX = FIRMWARE / "course_led_serial.hex"
DEST_ELF = FIRMWARE / "course_led_serial.elf"
DEST_LOG = LOGS / "course_led_serial.build.log"
DEST_SUMMARY = LOGS / "course_led_serial.build-summary.txt"
DEST_SUMS = DELIV / "SHA256SUMS.serial"


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def find_build_log() -> Path:
    override = os.environ.get("COURSE_LED_SERIAL_BUILD_LOG")
    if override:
        return Path(override)
    candidates = sorted(
        (Path.home() / "task3-led-artifacts/logs").glob("*_course_led_serial.build.log"),
        key=lambda path: path.stat().st_mtime,
    )
    if not candidates:
        raise SystemExit("cannot find *_course_led_serial.build.log")
    return candidates[-1]


def main() -> int:
    for source in (SRC_BIN, SRC_HEX, SRC_ELF):
        if not source.is_file():
            raise SystemExit(f"missing build output: {source}")
    for destination in (DEST_BIN, DEST_HEX, DEST_ELF, DEST_LOG, DEST_SUMMARY, DEST_SUMS):
        if destination.exists():
            raise SystemExit(f"refusing to overwrite existing file: {destination}")

    FIRMWARE.mkdir(parents=True, exist_ok=True)
    LOGS.mkdir(parents=True, exist_ok=True)

    shutil.copy2(SRC_BIN, DEST_BIN)
    shutil.copy2(SRC_HEX, DEST_HEX)
    shutil.copy2(SRC_ELF, DEST_ELF)

    raw_log = find_build_log().read_text(encoding="utf-8", errors="replace")
    clean_log = re.sub(r"\x1b\[[0-9;]*[mK]", "", raw_log)
    if "BUILD_EXIT_CODE=0" not in clean_log or "build success" not in clean_log:
        raise SystemExit("build log does not record a successful build")
    DEST_LOG.write_text(clean_log, encoding="utf-8")

    bin_sha = sha256(DEST_BIN)
    elf_sha = sha256(DEST_ELF)
    hex_sha = sha256(DEST_HEX)
    summary = "\n".join(
        [
            "# course_led_serial build summary",
            "",
            "build: success (BUILD_EXIT_CODE=0)",
            f"raw_build_log: {find_build_log()}",
            "serial: USART1 PA9/PA10, 115200 8N1, polling TX, no remap, no DMA",
            "led: PC1 high=on, 500 ms on / 500 ms off",
            f"bin: {DEST_BIN.name} {DEST_BIN.stat().st_size} bytes sha256={bin_sha}",
            f"hex: {DEST_HEX.name} {DEST_HEX.stat().st_size} bytes sha256={hex_sha}",
            f"elf: {DEST_ELF.name} {DEST_ELF.stat().st_size} bytes sha256={elf_sha}",
            "hardware: no serial port opened, no flash, no reset, not board-verified",
            "",
        ]
    )
    DEST_SUMMARY.write_text(summary, encoding="utf-8")

    entries = []
    for path in (DEST_BIN, DEST_HEX, DEST_ELF, DEST_LOG, DEST_SUMMARY):
        relative = path.relative_to(DELIV).as_posix()
        entries.append(f"{sha256(path)}  {relative}")
    DEST_SUMS.write_text("\n".join(entries) + "\n", encoding="utf-8")

    print(f"COPIED={DEST_BIN}")
    print(f"BIN_SHA256={bin_sha}")
    print(f"ELF_SHA256={elf_sha}")
    print(f"HEX_SHA256={hex_sha}")
    print(f"BUILD_LOG={DEST_LOG}")
    print(f"SUMS={DEST_SUMS}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
