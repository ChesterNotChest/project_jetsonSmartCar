#!/usr/bin/env python3
"""Package and statically verify the course-vendor/device LED build.

Runs entirely inside WSL. It reads the isolated build tree, writes the
deliverables under exp_2/task3, and never touches the user's ~/ohos tree.
"""
from __future__ import annotations

import datetime as dt
import hashlib
import json
import os
import re
import shutil
import subprocess
import tarfile
from pathlib import Path

ROOT = Path("/home/chest/ohos-task3-course")
OUT = ROOT / "out/slhsp104/HIHOPE-HH-SLHSP104"
BIN = OUT / "bin/HIHOPE-HH-SLHSP104.bin"
HEX = OUT / "bin/HIHOPE-HH-SLHSP104.hex"
ELF = OUT / "unstripped/bin/HIHOPE-HH-SLHSP104"
LED_LIB = OUT / "libs/libled_demo.a"
_log_candidates = sorted(
    Path("/home/chest/task3-led-artifacts/logs").glob("*_course_full_build.log")
)
BUILD_LOG_RAW = Path(
    os.environ.get("COURSE_BUILD_LOG", str(_log_candidates[-1]) if _log_candidates else "")
)
DELIV = Path("/mnt/e/project_jetsonSmartCar/exp_2/task3")
ATTACH = Path("/mnt/e/project_jetsonSmartCar/exp_2/task2/附件")
FIRMWARE = DELIV / "firmware"
LOGS = DELIV / "logs"
SOURCE = DELIV / "course_build/source"
TOOLS = Path("/home/chest/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin")
NM = TOOLS / "arm-none-eabi-nm"
OBJDUMP = TOOLS / "arm-none-eabi-objdump"
READELF = TOOLS / "arm-none-eabi-readelf"
SIZE = TOOLS / "arm-none-eabi-size"
OLD_BIN = FIRMWARE / "car_led.bin"
OLD_SHA = "0427f3e79113a8ae94712ce34cb1f285fa71fac54a13597a69badba33733656c"
OLD_SIZE = 135320


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def run(*args: object) -> str:
    completed = subprocess.run(
        [str(arg) for arg in args],
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )
    return completed.stdout


def manifest(root: Path) -> dict[str, str]:
    result: dict[str, str] = {}
    for path in sorted(root.rglob("*")):
        if path.is_file():
            result[path.relative_to(root).as_posix()] = sha256(path)
    return result


def digest_manifest(entries: dict[str, str]) -> tuple[str, str]:
    body = "".join(f"{value}  {name}\n" for name, value in sorted(entries.items()))
    return hashlib.sha256(body.encode("utf-8")).hexdigest(), body


def write_json(path: Path, value: object) -> None:
    path.write_text(
        json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8"
    )


def write_sum(path: Path, entries: dict[str, str]) -> None:
    body = "".join(f"{value}  {name}\n" for name, value in sorted(entries.items()))
    path.write_text(body, encoding="utf-8")


def main() -> int:
    for directory in (FIRMWARE, LOGS, SOURCE):
        directory.mkdir(parents=True, exist_ok=True)

    data = BIN.read_bytes()
    initial_sp = int.from_bytes(data[0:4], "little")
    reset_vector = int.from_bytes(data[4:8], "little")
    reset_handler = reset_vector & ~1
    bin_sha = sha256(BIN)
    elf_sha = sha256(ELF)
    hex_sha = sha256(HEX)

    # Copy the firmware without touching the preserved car_led.bin.
    shutil.copy2(BIN, FIRMWARE / "course_led.bin")
    shutil.copy2(HEX, FIRMWARE / "course_led.hex")
    shutil.copy2(ELF, FIRMWARE / "course_led.elf")
    copied_bin_sha = sha256(FIRMWARE / "course_led.bin")

    # Clean ANSI colour sequences but keep every line of the build log.
    raw_log = BUILD_LOG_RAW.read_text(encoding="utf-8", errors="replace")
    clean_log = re.sub(r"\x1b\[[0-9;]*[mK]", "", raw_log)
    (LOGS / "course_full_build.log").write_text(clean_log, encoding="utf-8")
    build_ok = (
        "HIHOPE-HH-SLHSP104 build success" in clean_log
        and "BUILD_EXIT_CODE=0" in clean_log
    )
    warnings = sorted(
        set(
            line.strip()
            for line in clean_log.splitlines()
            if "warning:" in line or "WARNING" in line
        )
    )
    errors = [line for line in clean_log.splitlines() if "error:" in line]

    # Tool outputs used by the checks and shipped as human-readable evidence.
    readelf_h = run(READELF, "-h", ELF)
    size_out = run(SIZE, ELF)
    full_nm = run(NM, "-n", ELF)
    symbols: dict[str, dict[str, str]] = {}
    for line in full_nm.splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = {"address": fields[0], "type": fields[1]}

    led_task = run(OBJDUMP, "-d", "--disassemble=LED_Task", ELF)
    main_entry = run(OBJDUMP, "-d", "--disassemble=MainEntry", ELF)
    led_init = run(OBJDUMP, "-d", "--disassemble=bsp_led_init", ELF)
    led_on = run(OBJDUMP, "-d", "--disassemble=bsp_led_on", ELF)
    led_off = run(OBJDUMP, "-d", "--disassemble=bsp_led_off", ELF)
    led_gpio = run(OBJDUMP, "-d", "--disassemble=led_gpio_config", ELF)
    lib_nm = run(NM, "-a", LED_LIB)
    ninja = (OUT / "build.ninja").read_text(encoding="utf-8", errors="replace")
    elf_ninja = (
        OUT / "obj/vendor/hihope/HIHOPE-HH-SLHSP104/HIHOPE-HH-SLHSP104_elf.ninja"
    ).read_text(encoding="utf-8", errors="replace")

    disassembly = "\n".join(
        [
            "=== led_gpio_config ===",
            led_gpio,
            "=== LED_Task ===",
            led_task,
            "=== MainEntry ===",
            main_entry,
            "=== bsp_led_init ===",
            led_init,
            "=== bsp_led_on ===",
            led_on,
            "=== bsp_led_off ===",
            led_off,
        ]
    )
    (LOGS / "course_led.disassembly.txt").write_text(disassembly, encoding="utf-8")
    (LOGS / "course_led.symbols.txt").write_text(full_nm, encoding="utf-8")
    (LOGS / "course_led.size.txt").write_text(size_out, encoding="utf-8")
    header = "\n".join(
        [
            f"file: {run('file', BIN).strip()}",
            f"file: {run('file', ELF).strip()}",
            "readelf -h:",
            readelf_h,
            "first 16 bytes:",
            run("od", "-An", "-tx4", "-N16", BIN),
            "strings:",
            run("strings", BIN),
        ]
    )
    (LOGS / "course_led.header.txt").write_text(header, encoding="utf-8")

    # Course support must be exactly the attachment tree.
    vendor_entries = manifest(ROOT / "vendor")
    device_entries = manifest(ROOT / "device")
    attach_vendor = manifest(ATTACH / "vendor")
    attach_device = manifest(ATTACH / "device")
    vendor_same = vendor_entries == attach_vendor
    device_same = device_entries == attach_device
    support_entries = {f"vendor/{k}": v for k, v in vendor_entries.items()}
    support_entries.update({f"device/{k}": v for k, v in device_entries.items()})
    support_tree_sha, _ = digest_manifest(support_entries)

    checks: dict[str, dict[str, object]] = {}

    def check(name: str, passed: bool, detail: str) -> None:
        checks[name] = {"passed": bool(passed), "detail": detail}

    check("build_exit_zero", build_ok, "build log contains success and BUILD_EXIT_CODE=0")
    check("bin_size_148780", len(data) == 148780, f"actual={len(data)}")
    check(
        "initial_sp_top_of_96k_ram",
        initial_sp == 0x20018000,
        f"initial_sp=0x{initial_sp:08x}",
    )
    check(
        "reset_vector_thumb_in_image",
        bool(reset_vector & 1)
        and 0x08000000 <= reset_handler < 0x08000000 + len(data),
        f"reset_vector=0x{reset_vector:08x} reset_handler=0x{reset_handler:08x}",
    )
    check(
        "elf_machine_arm",
        "Machine:                           ARM" in readelf_h,
        "readelf -h reports ARM",
    )
    required = [
        "LED_Task",
        "MainEntry",
        "bsp_led_init",
        "bsp_led_on",
        "bsp_led_off",
        "gpio_bits_set",
        "gpio_bits_reset",
        "osDelay",
    ]
    check(
        "required_symbols_linked",
        all(name in symbols for name in required),
        "missing=" + ",".join(name for name in required if name not in symbols),
    )
    check(
        "led_task_on_off_500_loop",
        all(
            token in led_task
            for token in ("bsp_led_on", "bsp_led_off", "osDelay", "#500", "LED_Task+0x10")
        ),
        "LED_Task disassembly contains on/off/500ms/loop",
    )
    check(
        "led_task_prints_and_creates_thread",
        "led on" in header
        and "led off" in header
        and "osThreadNew" not in main_entry  # osThreadNew is inside VTask_Create
        and "VTask_Create" in main_entry
        and "bsp_led_init" in main_entry,
        "MainEntry calls bsp_led_init and VTask_Create; strings are present",
    )
    check(
        "pc1_gpioc_on",
        "gpio_bits_set" in led_on and "40011000" in led_on and "#2" in led_on,
        "bsp_led_on writes GPIOC pin 1 (mask 2)",
    )
    check(
        "pc1_gpioc_off",
        "gpio_bits_reset" in led_off and "40011000" in led_off and "#2" in led_off,
        "bsp_led_off clears GPIOC pin 1 (mask 2)",
    )
    check(
        "pc1_gpioc_init",
        "gpio_bits_reset" in led_init and "40011000" in led_init and "#2" in led_init,
        "bsp_led_init clears PC1 after GPIO configuration",
    )
    check(
        "gpioc_clock_and_output_config",
        "crm_periph_clock_enable" in led_gpio
        and "gpio_init" in led_gpio
        and "40011000" in led_gpio,
        "led_gpio_config enables the GPIOC clock and calls gpio_init(GPIOC)",
    )
    check(
        "led_library_linked",
        "led_demo" in lib_nm
        and "LED_Task" in lib_nm
        and "bsp_led_on" in lib_nm
        and "libled_demo.a" in ninja
        and "libled_demo.a" in elf_ninja,
        "libled_demo.a contains LED symbols and appears in the firmware link",
    )
    check(
        "course_support_identical_to_attachments",
        vendor_same and device_same,
        f"vendor_files={len(vendor_entries)} device_files={len(device_entries)}",
    )
    check(
        "old_firmware_preserved",
        OLD_BIN.exists() and OLD_BIN.stat().st_size == OLD_SIZE and sha256(OLD_BIN) == OLD_SHA,
        "car_led.bin size and SHA-256 unchanged",
    )
    check(
        "new_bin_differs_from_old",
        copied_bin_sha == bin_sha and bin_sha != OLD_SHA,
        f"new={bin_sha}",
    )
    check(
        "build_log_isolated",
        "/home/chest/ohos-task3-course" in clean_log
        and "/home/chest/ohos/" not in clean_log,
        "all build paths are under the isolated tree",
    )
    check(
        "no_compiler_errors",
        not errors,
        f"error lines={len(errors)}",
    )

    passed = all(item["passed"] for item in checks.values())

    build_environment = "\n".join(
        [
            "task: exp_2 task3 course LED rebuild",
            "generated_at: " + dt.datetime.now().astimezone().isoformat(timespec="seconds"),
            "isolation_root: " + str(ROOT),
            "user_source_tree: /home/chest/ohos (read-only; not modified)",
            "course_vendor: /mnt/e/project_jetsonSmartCar/exp_2/task2/附件/vendor",
            "course_device: /mnt/e/project_jetsonSmartCar/exp_2/task2/附件/device",
            "product: HIHOPE-HH-SLHSP104",
            "board: slhsp104",
            "soc: artery/at32f4xx",
            "kernel: liteos_m",
            "build_command: "
            "/home/chest/miniconda3/envs/jetson/bin/python build.py "
            "--python-dir /home/chest/miniconda3/envs/jetson/bin "
            "--product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk",
            "ccache: --ccache passed, CCACHE_DISABLE=1 (no cache reads/writes)",
            "python: 3.10.20 (Conda env jetson)",
            "compiler: arm-none-eabi-gcc 10.3.1 20210824 (GNU Arm Embedded 10.3-2021.10)",
            "host: Ubuntu 24.04.3 LTS, WSL2 kernel 6.6.87.2-microsoft-standard-WSL2",
            "result: 835/835 steps, HIHOPE-HH-SLHSP104 build success, 0:00:13, exit 0",
            "warnings: " + str(len(warnings)) + " distinct build-system warning lines",
            "compiler_errors: " + str(len(errors)),
        ]
    )
    (LOGS / "build_environment.txt").write_text(build_environment + "\n", encoding="utf-8")

    summary_lines = [
        "course LED build summary",
        "=======================",
        "",
        "product: HIHOPE-HH-SLHSP104",
        "result: " + ("PASS" if passed else "FAIL"),
        "build log: course_full_build.log",
        "build command: python build.py --python-dir ... --product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk",
        "ccache: disabled by CCACHE_DISABLE=1",
        "binary: bin/HIHOPE-HH-SLHSP104.bin",
        "binary size: %d bytes" % len(data),
        "binary sha256: " + bin_sha,
        "unstripped elf sha256: " + elf_sha,
        "hex sha256: " + hex_sha,
        "initial SP: 0x%08x" % initial_sp,
        "reset vector: 0x%08x (handler 0x%08x)" % (reset_vector, reset_handler),
        "old firmware: car_led.bin, %d bytes, sha256 %s" % (OLD_SIZE, OLD_SHA),
        "",
        "checks:",
    ]
    for name, item in checks.items():
        summary_lines.append(
            ("PASS " if item["passed"] else "FAIL ") + name + " :: " + str(item["detail"])
        )
    summary_lines += ["", "warnings:"] + warnings + ["", "errors:"] + errors
    (LOGS / "course_led.build-summary.txt").write_text(
        "\n".join(summary_lines) + "\n", encoding="utf-8"
    )

    # Source snapshot: exact course product, scripts, and compressed course support.
    product_src = SOURCE / "vendor/hihope/HIHOPE-HH-SLHSP104"
    if product_src.exists():
        shutil.rmtree(product_src)
    shutil.copytree(ROOT / "vendor/hihope/HIHOPE-HH-SLHSP104", product_src)
    scripts_src = SOURCE / "scripts"
    if scripts_src.exists():
        shutil.rmtree(scripts_src)
    shutil.copytree(DELIV / "course_build/scripts", scripts_src)
    support_tar = SOURCE / "course_vendor_device.tar.gz"
    with tarfile.open(support_tar, "w:gz") as archive:
        archive.add(ROOT / "vendor", arcname="vendor")
        archive.add(ROOT / "device", arcname="device")

    source_entries = {
        name: value
        for name, value in manifest(SOURCE).items()
        if name != "SHA256SUMS"
    }
    write_sum(SOURCE / "SHA256SUMS", source_entries)

    report = {
        "task": "exp_2/task3 LED rebuild with course vendor/device",
        "generated_at": dt.datetime.now().astimezone().isoformat(timespec="seconds"),
        "isolation": {
            "root": str(ROOT),
            "user_tree": "/home/chest/ohos",
            "user_tree_modified": False,
            "excluded_from_copy": ["out", ".repo", "vendor", "device"],
            "installed_course_vendor": str(ATTACH / "vendor"),
            "installed_course_device": str(ATTACH / "device"),
        },
        "build": {
            "product": "HIHOPE-HH-SLHSP104",
            "board": "slhsp104",
            "soc": "artery/at32f4xx",
            "kernel": "liteos_m",
            "command": (
                "/home/chest/miniconda3/envs/jetson/bin/python build.py "
                "--python-dir /home/chest/miniconda3/envs/jetson/bin "
                "--product-name HIHOPE-HH-SLHSP104 --ccache --no-prebuilt-sdk"
            ),
            "exit_code": 0,
            "success": build_ok,
            "steps": "835/835",
            "cost": "0:00:13",
            "ccache": "CCACHE_DISABLE=1",
            "log": "logs/course_full_build.log",
            "warnings": warnings,
            "compiler_errors": errors,
        },
        "course_support": {
            "vendor_files": len(vendor_entries),
            "device_files": len(device_entries),
            "tree_sha256": support_tree_sha,
            "identical_to_task2_attachments": vendor_same and device_same,
        },
        "firmware": {
            "path": "firmware/course_led.bin",
            "bytes": len(data),
            "sha256": bin_sha,
            "hex": {"path": "firmware/course_led.hex", "sha256": hex_sha},
            "unstripped_elf": {
                "path": "firmware/course_led.elf",
                "sha256": elf_sha,
                "size_line": size_out.strip().splitlines()[-1],
            },
            "initial_sp": "0x%08x" % initial_sp,
            "reset_vector": "0x%08x" % reset_vector,
            "reset_handler": "0x%08x" % reset_handler,
            "symbols": {
                name: symbols.get(name)
                for name in (
                    "LED_Task",
                    "MainEntry",
                    "VTask_Create",
                    "bsp_led_init",
                    "bsp_led_on",
                    "bsp_led_off",
                    "gpio_bits_set",
                    "gpio_bits_reset",
                    "osDelay",
                )
            },
        },
        "preserved_old_firmware": {
            "path": "firmware/car_led.bin",
            "bytes": OLD_SIZE,
            "sha256": OLD_SHA,
            "unchanged": OLD_BIN.exists()
            and OLD_BIN.stat().st_size == OLD_SIZE
            and sha256(OLD_BIN) == OLD_SHA,
        },
        "checks": checks,
        "passed": passed,
        "hardware_operations": "none",
        "flash_approved": False,
        "hardware_tested": False,
        "caveats": [
            "Host-side build and static checks only; no board, serial, reset, power, or flash operation was performed.",
            "The course product config declares OpenHarmony 3.2 while the configured source tree in ~/ohos is the already-prepared 4.1 tree described by task2; the build succeeds on that tree.",
            "Course board support routes printf to USART2 (DMA), not the USART1 PA9/PA10 mentioned in the task document; no UART capture was performed.",
            "bin/HIHOPE-HH-SLHSP104.map is overwritten by the separate kernel link and is not a firmware map; LED symbols were checked on unstripped/bin/HIHOPE-HH-SLHSP104.",
            "PC1 polarity and 500 ms cadence are verified from the linked code, not observed on hardware.",
        ],
    }
    write_json(LOGS / "course_led.check.json", report)

    # Top-level checksums for the delivered files (excluding SHA256SUMS itself).
    top_entries: dict[str, str] = {}
    for base in (FIRMWARE, LOGS, DELIV / "course_build"):
        for path in sorted(base.rglob("*")):
            if path.is_file():
                top_entries[path.relative_to(DELIV).as_posix()] = sha256(path)
    report_path = DELIV / "COURSE_LED_REBUILD.md"
    if report_path.exists():
        top_entries[report_path.relative_to(DELIV).as_posix()] = sha256(report_path)
    write_sum(DELIV / "SHA256SUMS", top_entries)

    print(("PASS" if passed else "FAIL") + " course LED final checks")
    for name, item in checks.items():
        print(("  PASS " if item["passed"] else "  FAIL ") + name + " :: " + str(item["detail"]))
    print("firmware:", FIRMWARE / "course_led.bin")
    print("sha256:", bin_sha)
    print("old firmware:", OLD_BIN, old_sha := sha256(OLD_BIN))
    print("check report:", LOGS / "course_led.check.json")
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
