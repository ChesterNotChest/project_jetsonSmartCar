#!/usr/bin/env python3
"""Generate the standalone USART1 serial retarget patch.

The patch is relative to an OpenHarmony tree root and applies with:
    patch -p1 < exp_2/task3/course_build/patches/0002-uart1-pa9-pa10-serial.patch

It is generated against the original course files, not against the heapfix
tree, so patch 0001 (heap) and patch 0002 (serial) are independent.
"""
from __future__ import annotations

import subprocess
import sys
import tempfile
from pathlib import Path

ORIG = Path("/mnt/e/project_jetsonSmartCar/exp_2/task2/附件")
MOD = Path("/home/chest/ohos-task3-serial")
OUT = Path(
    "/mnt/e/project_jetsonSmartCar/exp_2/task3/course_build/patches/"
    "0002-uart1-pa9-pa10-serial.patch"
)

FILES = [
    "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h",
    "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
    "vendor/hihope/HIHOPE-HH-SLHSP104/demo/led_demo/main.c",
]


def main() -> int:
    chunks: list[bytes] = []
    for rel in FILES:
        original = ORIG / rel
        modified = MOD / rel
        if not original.is_file() or not modified.is_file():
            raise SystemExit(f"missing file: {rel}")
        completed = subprocess.run(
            [
                "diff",
                "-u",
                "--label",
                f"a/{rel}",
                "--label",
                f"b/{rel}",
                str(original),
                str(modified),
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            check=False,
        )
        if completed.returncode != 1:
            raise SystemExit(
                f"diff failed for {rel}: rc={completed.returncode} "
                f"{completed.stderr.decode('utf-8', 'replace')}"
            )
        chunks.append(completed.stdout)

    OUT.parent.mkdir(parents=True, exist_ok=True)
    if OUT.exists():
        raise SystemExit(f"refusing to overwrite existing patch: {OUT}")
    OUT.write_bytes(b"".join(chunks))

    # Dry-run against a fresh copy of the original files to prove -p1 applies.
    with tempfile.TemporaryDirectory(prefix="serial-patch-check-") as tmp:
        root = Path(tmp)
        for rel in FILES:
            target = root / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes((ORIG / rel).read_bytes())
        tested = subprocess.run(
            ["patch", "-p1", "--dry-run", "-i", str(OUT)],
            cwd=root,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            check=False,
        )
        print(tested.stdout, end="")
        if tested.returncode != 0:
            raise SystemExit("generated patch failed a dry-run against the originals")

    print(f"PATCH_OK={OUT}")
    print(f"PATCH_BYTES={OUT.stat().st_size}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
