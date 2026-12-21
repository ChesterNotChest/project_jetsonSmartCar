#!/usr/bin/env python3
"""Build and run all change 02 motion host tests and static checks."""
from __future__ import annotations

import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROJECT_ROOT = HERE.parents[1]
MOTION_DIR = PROJECT_ROOT / "firmware" / "src" / "motion"
PLATFORM_DIR = PROJECT_ROOT / "firmware" / "src" / "platform"
STUBS_DIR = HERE / "stubs"
BUILD_DIR = HERE / "build"

MOTION_SOURCES = [
    MOTION_DIR / "motor_driver.c",
    MOTION_DIR / "encoder.c",
    MOTION_DIR / "wheel_map.c",
    MOTION_DIR / "calibration.c",
    MOTION_DIR / "calibration_diag.c",
    MOTION_DIR / "motion_control.c",
    MOTION_DIR / "route_car_motion_hooks.c",
    STUBS_DIR / "stubs.c",
]

C_TESTS = [
    "test_motor_driver.c",
    "test_encoder.c",
    "test_wheel_map.c",
    "test_calibration.c",
    "test_motion_dt.c",
    "test_speed_loop.c",
    "test_odometry.c",
    "test_no_count.c",
    "test_calib_motion.c",
    "test_motion_hooks.c",
]


def fail(message: str) -> None:
    print(f"FAIL: {message}", file=sys.stderr)
    raise SystemExit(1)


def static_checks() -> None:
    motor_c = (MOTION_DIR / "motor_driver.c").read_text(encoding="utf-8")
    motor_h = (MOTION_DIR / "motor_driver.h").read_text(encoding="utf-8")
    encoder_c = (MOTION_DIR / "encoder.c").read_text(encoding="utf-8")
    hooks_c = (MOTION_DIR / "route_car_motion_hooks.c").read_text(
        encoding="utf-8"
    )
    runtime_files = [
        MOTION_DIR / "motor_driver.c",
        MOTION_DIR / "encoder.c",
        MOTION_DIR / "wheel_map.c",
        MOTION_DIR / "calibration.c",
        MOTION_DIR / "calibration_diag.c",
        MOTION_DIR / "motion_control.c",
        MOTION_DIR / "route_car_motion_hooks.c",
    ]
    for text, name in ((motor_c, "motor_driver.c"), (motor_h, "motor_driver.h")):
        if "tmr_output_enable" in text:
            fail(f"{name} must not call tmr_output_enable")
        if "brk_bit" in text or ".oen" in text:
            fail(f"{name} must not read BRK.OEN")
    for token in (
        "EXINT2_IRQHandler",
        "EXINT0_IRQHandler",
        "EXINT15_10_IRQHandler",
        "EXINT9_5_IRQHandler",
    ):
        if token not in encoder_c:
            fail(f"encoder.c missing strong vector {token}")
    if "LOS_HwiCreate" in encoder_c:
        fail("encoder.c must use Flash strong vectors, not LOS_HwiCreate")
    for path in runtime_files:
        text = path.read_text(encoding="utf-8")
        for token in ("malloc(", "calloc(", "free(", "osThreadNew",
                      "osMessageQueueNew", "osMutexNew"):
            if token in text:
                fail(f"{path.name} contains runtime allocation token {token}")
    if "__attribute__((weak)) void mission_step" not in hooks_c:
        fail("route_car_motion_hooks.c missing weak mission_step hook")
    if "route_car_motion_init" not in hooks_c or "route_car_motion_step" not in hooks_c:
        fail("route_car_motion_hooks.c missing strong hooks")
    diag_c = (MOTION_DIR / "calibration_diag.c").read_text(encoding="utf-8")
    for token in (
        "route_port_calibration_dispatch",
        "mission_hal_persist_execute",
        "calibration_persist_command",
        "calibration_diag_set_dispatcher",
    ):
        if token not in diag_c:
            fail(f"calibration_diag.c missing production/local dispatch token {token}")
    if "flash_store" in diag_c:
        fail("calibration_diag.c must not duplicate Flash store logic")
    if "cctrl" not in motor_c:
        fail("motor_driver.c missing CCTRL validation")
    for mask in ("0x1111", "0x1100", "0x0011"):
        if mask not in motor_h and mask not in motor_c:
            fail(f"motor_driver missing CCTRL mask {mask}")
    # Strong vector symbol names must be unique/used for whole-archive retention.
    for token in ("__attribute__((used)) void EXINT",):
        if token not in encoder_c:
            fail("encoder.c vectors lack used attribute")
    print("static checks PASS")


def compile_and_run(cc: str, test_name: str) -> None:
    source = HERE / test_name
    suffix = ".exe" if os.name == "nt" else ""
    output = BUILD_DIR / (Path(test_name).stem + suffix)
    cmd = [
        cc,
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-O1",
        "-g",
        "-I",
        str(STUBS_DIR),
        "-I",
        str(MOTION_DIR),
        "-I",
        str(PLATFORM_DIR),
        "-I",
        str(MOTION_DIR.parent),
        str(source),
        *[str(src) for src in MOTION_SOURCES],
        "-lm",
        "-o",
        str(output),
    ]
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        fail(
            f"compile {test_name} failed ({proc.returncode}):\n"
            f"{proc.stdout}{proc.stderr}"
        )
    run = subprocess.run([str(output)], capture_output=True, text=True)
    if run.returncode != 0:
        fail(
            f"run {test_name} failed ({run.returncode}):\n"
            f"{run.stdout}{run.stderr}"
        )
    print(run.stdout.strip())


def compile_and_run_storage_persist(cc: str) -> None:
    source = PROJECT_ROOT / "tests" / "storage" / "test_calibration_diag_persist.c"
    suffix = ".exe" if os.name == "nt" else ""
    output = BUILD_DIR / ("test_calibration_diag_persist" + suffix)
    firmware_src = MOTION_DIR.parent
    sources = [
        source,
        MOTION_DIR / "calibration.c",
        MOTION_DIR / "calibration_diag.c",
        firmware_src / "platform" / "calibration_persist.c",
        firmware_src / "platform" / "flash_store.c",
        firmware_src / "serial" / "protocol_port.c",
        firmware_src / "mission" / "mission_hal.c",
    ]
    includes = [
        STUBS_DIR,
        firmware_src,
        firmware_src / "platform",
        firmware_src / "serial",
        MOTION_DIR,
        firmware_src / "mission",
        firmware_src / "sampling",
    ]
    cmd = [
        cc,
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-O1",
        "-g",
    ]
    for include in includes:
        cmd.extend(["-I", str(include)])
    cmd.extend(str(src) for src in sources)
    cmd.extend(["-o", str(output)])
    proc = subprocess.run(cmd, capture_output=True, text=True)
    if proc.returncode != 0:
        fail(
            f"compile storage diag persist test failed ({proc.returncode}):\n"
            f"{proc.stdout}{proc.stderr}"
        )
    run = subprocess.run([str(output)], capture_output=True, text=True)
    if run.returncode != 0:
        fail(
            f"run storage diag persist test failed ({run.returncode}):\n"
            f"{run.stdout}{run.stderr}"
        )
    print(run.stdout.strip())


def run_python_tests() -> None:
    proc = subprocess.run(
        [sys.executable, str(HERE / "test_calibration_diag.py")],
        cwd=str(HERE),
        capture_output=True,
        text=True,
    )
    if proc.returncode != 0:
        fail(
            "test_calibration_diag.py failed:\n"
            f"{proc.stdout}{proc.stderr}"
        )
    print("test_calibration_diag PASS")


def main() -> int:
    cc = os.environ.get("CC", "gcc")
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    static_checks()
    for test in C_TESTS:
        compile_and_run(cc, test)
    compile_and_run_storage_persist(cc)
    run_python_tests()
    print("ALL MOTION HOST TESTS PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
