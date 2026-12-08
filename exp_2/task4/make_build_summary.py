#!/usr/bin/env python3
"""Assemble a machine-readable summary for the course task4 delivery.

Run on Windows or WSL from any directory; all paths are relative to this file.
"""
import datetime
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SOURCE_FILES = [
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.h",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor.c",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/motor_demo.c",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/motor/BUILD.gn",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo.c",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/encoder_demo_config.h",
    "src-course/vendor/hihope/HIHOPE-HH-SLHSP104/demo/encoder/BUILD.gn",
    "src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.h",
    "src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/bsp_encoder.c",
    "src-course/device/soc/artery/at32f4xx/bsp/bsp_encoder/BUILD.gn",
    "src-course/vendor/task4/course_motor/BUILD.gn",
    "src-course/vendor/task4/course_motor/config.json",
    "src-course/vendor/task4/course_motor/ohos.build",
    "src-course/vendor/task4/course_motor/kernel_configs/debug.config",
    "src-course/vendor/task4/course_encoder/BUILD.gn",
    "src-course/vendor/task4/course_encoder/config.json",
    "src-course/vendor/task4/course_encoder/ohos.build",
    "src-course/vendor/task4/course_encoder/kernel_configs/debug.config",
    "verify_course_firmware.py",
    "src-course/prepare_workspace.sh",
]


def digest(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def file_record(path, base=ROOT):
    try:
        name = str(path.relative_to(base))
    except ValueError:
        name = str(path)
    return {"path": name, "bytes": path.stat().st_size,
            "sha256": digest(path)}


def load(name):
    with (ROOT / name).open(encoding="utf-8") as f:
        return json.load(f)


def main():
    motor_verify = load("verify_motor.json")
    encoder_verify = load("verify_encoder.json")
    summary = {
        "task": "OpenHarmony course task 16 (motor) + 17 (encoder)",
        "generated_at": datetime.datetime.now().astimezone().isoformat(),
        "workspace": "/home/chest/ohos-task4-course",
        "source_tree": {
            "original": "/home/chest/ohos (copied, never written by this task)",
            "course_package": "exp_2/task2/附件 (798 files)",
            "copy_script": "src-course/prepare_workspace.sh",
        },
        "products": {
            "course_motor": {
                "product_path": "vendor/task4/course_motor",
                "build_command": (
                    "python build.py --python-dir $HOME/miniconda3/envs/jetson/bin "
                    "--product-name course_motor --ccache --no-prebuilt-sdk"
                ),
                "exit_code": 0,
                "log": "logs/course_motor.build.log",
                "firmware": file_record(ROOT / "firmware/course_motor.bin"),
                "elf": file_record(ROOT / "artifacts/course_motor/course_motor.elf"),
                "hex": file_record(ROOT / "artifacts/course_motor/course_motor.hex"),
                "map": file_record(ROOT / "artifacts/course_motor/course_motor.map"),
                "verify_report": "verify_motor.json",
                "checks": motor_verify["checks"],
                "initial_stack": motor_verify["image"]["initial_stack"],
                "reset_vector": motor_verify["image"]["reset_vector"],
            },
            "course_encoder": {
                "product_path": "vendor/task4/course_encoder",
                "build_command": (
                    "python build.py --python-dir $HOME/miniconda3/envs/jetson/bin "
                    "--product-name course_encoder --ccache --no-prebuilt-sdk"
                ),
                "exit_code": 0,
                "log": "logs/course_encoder.build.log",
                "firmware": file_record(ROOT / "firmware/course_encoder.bin"),
                "elf": file_record(ROOT / "artifacts/course_encoder/course_encoder.elf"),
                "hex": file_record(ROOT / "artifacts/course_encoder/course_encoder.hex"),
                "map": file_record(ROOT / "artifacts/course_encoder/course_encoder.map"),
                "verify_report": "verify_encoder.json",
                "checks": encoder_verify["checks"],
                "initial_stack": encoder_verify["image"]["initial_stack"],
                "reset_vector": encoder_verify["image"]["reset_vector"],
            },
        },
        "toolchain": {
            "arm_gcc": motor_verify["toolchain"],
            "gn": "2021 (1cdd270b), prebuilts/build-tools/linux-x86/bin/gn",
            "ninja": "1.11.0, prebuilts/build-tools/linux-x86/bin/ninja",
            "host_python_for_build": "3.10.20 (conda env jetson)",
            "wsl": "Ubuntu 24.04 WSL2, Linux 6.6.87.2-microsoft-standard-WSL2",
        },
        "old_firmware_kept": {
            "exp_2/task4/firmware/car_motor.bin": file_record(
                ROOT / "firmware/car_motor.bin", ROOT.parent.parent),
            "exp_2/task4/firmware/car_encoder.bin": file_record(
                ROOT / "firmware/car_encoder.bin", ROOT.parent.parent),
            "exp_2/task2/firmware/HIHOPE-HH-SLHSP104.bin": file_record(
                ROOT.parent / "task2/firmware/HIHOPE-HH-SLHSP104.bin",
                ROOT.parent.parent),
            "exp_2/task3/firmware/car_led.bin": file_record(
                ROOT.parent / "task3/firmware/car_led.bin",
                ROOT.parent.parent),
        },
        "source_files": {name: file_record(ROOT / name) for name in SOURCE_FILES},
        "hardware_operations": "none",
        "flash_approved": False,
        "hardware_tested": False,
        "heap_stack_risk": {
            "confirmed": True,
            "heap_size_config_bytes": 204800,
            "ram_layout_bytes": 98304,
            "stack_top": "0x20018000",
            "course_motor_heap_start": "0x20001cf8",
            "course_motor_heap_end": "0x20016000",
            "course_motor_heap_length_bytes": 82696,
            "course_motor_heap_start_plus_200k": "0x20033cf8",
            "course_encoder_heap_start": "0x20001d08",
            "course_encoder_heap_end": "0x20016000",
            "course_encoder_heap_length_bytes": 82680,
            "course_encoder_heap_start_plus_200k": "0x20033d08",
            "source": [
                "device/soc/artery/at32f4xx/liteos_m/include/target_config.h:97-99",
                "device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld:25,35,209-214",
                "ELF symbols: __heap_start, __heap_end, __heap_lenth, __stack_limit, _estack",
            ],
            "risk": (
                "200 KiB configured heap exceeds the 96 KiB RAM layout and the "
                "linker's ~80.8 KiB heap region; using it would pass _estack "
                "and overlap the stack. Both delivered images inherit this "
                "course-package defect unchanged. Do not flash or run before "
                "fixing LOSCFG_SYS_HEAP_SIZE or the linker layout and rebuilding."
            ),
        },
        "known_limits": [
            "CONFIRMED: 200 KiB LOSCFG_SYS_HEAP_SIZE exceeds the 96 KiB RAM / ~80.8 KiB linker heap region and risks overlapping the stack; both images must not be flashed or run before this is fixed.",
            "Pin maps are schematic-derived, not continuity-tested.",
            "PWM frequency is 15 kHz only if TMRxCLK=APB1; 30 kHz if 2xAPB1.",
            "Encoder direction signs and 1232 counts/rev are unverified.",
            "USART2 PD5/PD6 may not be the CH340/PA9 signal path.",
            "The delivered encoder firmware leaves the motors in coast by default.",
            "The build's hard-coded HIHOPE-HH-SLHSP104.map is kept as the build's map; ELF symbols are authoritative.",
        ],
    }
    out = ROOT / "build_summary.json"
    out.write_text(json.dumps(summary, ensure_ascii=False, indent=2) + "\n",
                   encoding="utf-8")
    print("wrote", out)


if __name__ == "__main__":
    main()
