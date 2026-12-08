#!/usr/bin/env python3
"""Create the minimal one-line patch against the course attachment."""
from __future__ import annotations

import difflib
from pathlib import Path

ORIGINAL = Path(
    "/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/device/soc/artery/at32f4xx/"
    "liteos_m/include/target_config.h"
)
MODIFIED = Path(
    "/home/chest/ohos-task3-course/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
)
PATCH = Path(
    "/mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/patches/"
    "0001-liteos-heap-size-from-linker.patch"
)

if PATCH.exists():
    raise SystemExit(f"refusing to overwrite existing patch: {PATCH}")

old = ORIGINAL.read_text(encoding="utf-8").splitlines()
new = MODIFIED.read_text(encoding="utf-8").splitlines()
diff = list(
    difflib.unified_diff(
        old,
        new,
        fromfile="a/device/soc/artery/at32f4xx/liteos_m/include/target_config.h",
        tofile="b/device/soc/artery/at32f4xx/liteos_m/include/target_config.h",
        lineterm="",
        n=3,
    )
)
plus = [line for line in diff if line.startswith("+") and not line.startswith("+++")]
minus = [line for line in diff if line.startswith("-") and not line.startswith("---")]
if len(plus) != 1 or len(minus) != 1:
    raise SystemExit(f"unexpected diff: +{len(plus)} -{len(minus)}")
body = (
    "# Minimal task3 fix: derive the LiteOS heap size from linker boundaries.\n"
    "# Apply from the OpenHarmony source root with: patch -p1 < this-file\n"
    + "\n".join(diff)
    + "\n"
)
PATCH.parent.mkdir(parents=True, exist_ok=True)
PATCH.write_text(body, encoding="utf-8")
print("wrote", PATCH)
print("changed lines: -1/+1")
print("minus:", minus[0])
print("plus :", plus[0])
