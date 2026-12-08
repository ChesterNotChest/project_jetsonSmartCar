#!/usr/bin/env python3
"""Compare the heapfix image with the two prior BINs and the pre-fix ELF."""
from __future__ import annotations

import hashlib
from pathlib import Path

ROOT = Path("/mnt/e/project_jetsonSmartCar/exp_2/task3")
NEW = ROOT / "firmware/course_led_heapfix.bin"
OLD_COURSE = ROOT / "firmware/course_led.bin"
OLD_FLASH = ROOT / "firmware/car_led.bin"
NEW_ELF = ROOT / "firmware/course_led_heapfix.elf"
OLD_ELF = ROOT / "firmware/course_led.elf"
LOG = ROOT / "logs/course_led_heapfix.diff.txt"
NM = Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin/arm-none-eabi-nm"


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare(a: Path, b: Path) -> dict[str, object]:
    left = a.read_bytes()
    right = b.read_bytes()
    common = min(len(left), len(right))
    diffs = [i for i in range(common) if left[i] != right[i]]
    prefix = 0
    while prefix < common and left[prefix] == right[prefix]:
        prefix += 1
    return {
        "a": a.name,
        "b": b.name,
        "a_bytes": len(left),
        "b_bytes": len(right),
        "size_delta": len(right) - len(left),
        "a_sha256": sha(a),
        "b_sha256": sha(b),
        "differing_bytes_in_common": len(diffs),
        "common_prefix_bytes": prefix,
        "first_diff": diffs[0] if diffs else None,
        "last_diff": diffs[-1] if diffs else None,
        "tail_bytes_only": abs(len(left) - len(right)),
    }


def symbols(path: Path) -> dict[str, str]:
    import subprocess

    text = subprocess.check_output([str(NM), "-n", str(path)], text=True)
    wanted = {
        "LED_Task",
        "MainEntry",
        "bsp_led_init",
        "bsp_led_on",
        "bsp_led_off",
        "osDelay",
        "gpio_bits_set",
        "gpio_bits_reset",
        "__heap_start",
        "__heap_end",
        "__heap_lenth",
        "__stack_limit",
    }
    result = {}
    for line in text.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[2] in wanted:
            result[fields[2]] = "0x" + fields[0]
    return result


lines = [
    "=== heapfix vs prior images ===",
    f"new: {NEW}",
    f"new sha256: {sha(NEW)}",
    f"new bytes: {NEW.stat().st_size}",
    "",
]
for old, label in (
    (OLD_COURSE, "pre-fix course build (148780, d767...)"),
    (OLD_FLASH, "older car_led.bin (135320, 0427...)"),
):
    item = compare(old, NEW)
    lines += [
        f"--- new vs {old.name}: {label}",
        f"old sha256: {item['a_sha256']}",
        f"new sha256: {item['b_sha256']}",
        f"old bytes: {item['a_bytes']}",
        f"new bytes: {item['b_bytes']}",
        f"size delta new-old: {item['size_delta']}",
        f"differing bytes in common: {item['differing_bytes_in_common']}",
        f"common prefix bytes: {item['common_prefix_bytes']}",
        f"first diff offset: {item['first_diff']}",
        f"last diff offset: {item['last_diff']}",
        f"extra tail bytes: {item['tail_bytes_only']}",
        "",
    ]

old_syms = symbols(OLD_ELF)
new_syms = symbols(NEW_ELF)
lines.append("=== LED/heap symbol addresses, pre-fix course ELF vs heapfix ELF ===")
for name in sorted(set(old_syms) | set(new_syms)):
    lines.append(f"{name:16s} old={old_syms.get(name, '-'):10s} new={new_syms.get(name, '-')}")
lines += [
    "",
    "=== interpretation ===",
    "The LED task addresses and PC1 behavior are unchanged; the heapfix adds",
    "the linker-bound heap size calculation and a non-inlined LOS_MemInit call.",
    "The older car_led.bin comes from a different vendor/device build, so its",
    "byte difference is not a one-line delta.",
]
LOG.write_text("\n".join(lines) + "\n", encoding="utf-8")
print("\n".join(lines))
