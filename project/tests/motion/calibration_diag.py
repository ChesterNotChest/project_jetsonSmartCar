#!/usr/bin/env python3
"""Host-side local diagnostic runner for the change 02 CALIBRATE core.

It compiles firmware/src/motion/calibration.c together with the standalone
calibration_diag.c main and feeds action lines to the same action core used by
the serial service.  Each response is formatted as:
  OK|CALIBRATE|<action>|<fields...>
  ERR|CALIBRATE|<error_code>
"""
from __future__ import annotations

import argparse
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
FIRMWARE_SRC = PROJECT_ROOT / "firmware" / "src"
MOTION_DIR = FIRMWARE_SRC / "motion"
PLATFORM_DIR = FIRMWARE_SRC / "platform"
STUBS_DIR = HERE / "stubs"
BUILD_DIR = HERE / "build"


def default_binary() -> Path:
    suffix = ".exe" if os.name == "nt" else ""
    return BUILD_DIR / f"calibration_diag{suffix}"


def build_diag(output: Path | None = None, cc: str | None = None) -> Path:
    output = output or default_binary()
    cc = cc or os.environ.get("CC", "gcc")
    output.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        cc,
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-O1",
        "-DCALIBRATION_DIAG_STANDALONE",
        "-I",
        str(STUBS_DIR),
        "-I",
        str(MOTION_DIR),
        "-I",
        str(PLATFORM_DIR),
        "-I",
        str(FIRMWARE_SRC),
        str(MOTION_DIR / "calibration.c"),
        str(MOTION_DIR / "calibration_diag.c"),
        str(PLATFORM_DIR / "calibration_persist.c"),
        str(PLATFORM_DIR / "flash_store.c"),
        str(STUBS_DIR / "stubs.c"),
        str(STUBS_DIR / "diag_persist_host.c"),
        "-o",
        str(output),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        raise RuntimeError(
            f"compiling calibration_diag failed ({proc.returncode}):\n"
            f"{proc.stdout}{proc.stderr}"
        )
    return output


def run_diag(exe: Path, commands: list[str], timeout: float = 10.0) -> list[str]:
    input_text = "\n".join(commands) + "\nQUIT\n"
    proc = subprocess.run(
        [str(exe)],
        input=input_text,
        capture_output=True,
        text=True,
        timeout=timeout,
    )
    if proc.returncode != 0:
        raise RuntimeError(
            f"calibration_diag exited {proc.returncode}:\n{proc.stderr}"
        )
    lines = proc.stdout.splitlines()
    if len(lines) != len(commands):
        raise RuntimeError(
            f"expected {len(commands)} response lines, got {len(lines)}: "
            f"{lines!r}"
        )
    return lines


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, help="use an existing diagnostic binary")
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--cc", help="C compiler (default: gcc or $CC)")
    parser.add_argument(
        "commands",
        nargs="*",
        help="action lines such as 'GET STATUS' (omit to read stdin interactively)",
    )
    args = parser.parse_args(argv)

    exe = args.exe or default_binary()
    if args.exe is None or args.build_only:
        exe = build_diag(exe, args.cc)
    if args.build_only:
        print(f"built {exe}")
        return 0
    if args.commands:
        try:
            responses = run_diag(exe, args.commands)
        except Exception as exc:  # noqa: BLE001
            print(f"error: {exc}", file=sys.stderr)
            return 1
        for response in responses:
            print(response)
        return 0
    # Interactive passthrough.
    proc = subprocess.run([str(exe)])
    return proc.returncode


if __name__ == "__main__":
    raise SystemExit(main())
