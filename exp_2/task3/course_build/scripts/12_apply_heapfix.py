#!/usr/bin/env python3
"""Apply the single-line LiteOS heap-size fix in the isolated tree only.

The original course attachment and ~/ohos are not touched. The isolated
target_config.h must still have its original SHA-256 before the edit.
"""
from __future__ import annotations

import hashlib
from pathlib import Path

TARGET = Path(
    "/home/chest/ohos-task3-course/device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
)
EXPECTED = "a4e5e193bf2cad8b10ba3a8194c268c9b6300253db43d7b1e1709b467408ad0c"
OLD = "#define LOSCFG_SYS_HEAP_SIZE                                200*1024"
NEW = (
    "#define LOSCFG_SYS_HEAP_SIZE                                "
    "((UINTPTR)(&__heap_end) - (UINTPTR)(&__heap_start))"
)

raw = TARGET.read_bytes()
actual = hashlib.sha256(raw).hexdigest()
if actual != EXPECTED:
    raise SystemExit(f"refusing: unexpected target_config hash {actual}")

text = raw.decode("utf-8")
if text.count(OLD) != 1:
    raise SystemExit("refusing: expected exactly one original heap-size line")
TARGET.write_text(text.replace(OLD, NEW), encoding="utf-8")

new = hashlib.sha256(TARGET.read_bytes()).hexdigest()
print("patched:", TARGET)
print("old sha256:", actual)
print("new sha256:", new)
print("new line:", NEW)
