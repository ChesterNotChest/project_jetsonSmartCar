#!/usr/bin/env python3
"""Generate unified patches for the two platform fixes from actual files."""
import difflib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PKG = Path("/mnt/e/project_jetsonSmartCar/exp_2/task2/附件")
WS = Path("/home/chest/ohos-task6-course")
OUT = ROOT / "patches"

FILES = [
    "device/soc/artery/at32f4xx/liteos_m/include/target_config.h",
    "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h",
    "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
]


def make_patch(rel_paths, out_path):
    chunks = []
    for rel in rel_paths:
        original = (PKG / rel).read_text(encoding="utf-8")
        fixed = (WS / rel).read_text(encoding="utf-8")
        diff = difflib.unified_diff(
            original.splitlines(keepends=True),
            fixed.splitlines(keepends=True),
            fromfile="a/" + rel,
            tofile="b/" + rel,
            n=3,
        )
        chunks.append("".join(diff))
    out_path.parent.mkdir(parents=True, exist_ok=True)
    # The course files use CRLF.  Emit the patch with the same line endings so
    # that GNU patch can apply it without a line-ending conversion step.
    text = "".join(chunks).replace("\n", "\r\n")
    out_path.write_text(text, encoding="utf-8", newline="")
    print(out_path)


make_patch(FILES[:1], OUT / "0001-liteos-heap-size-from-linker.patch")
make_patch(FILES[1:], OUT / "0002-uart1-pa9-pa10-log.patch")
