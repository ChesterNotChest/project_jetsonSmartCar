#!/usr/bin/env python3
"""Package Task 8 firmware, source snapshots, logs and SHA-256 manifests."""
from __future__ import annotations

import hashlib
import json
import shutil
from pathlib import Path

DELIV = Path("/mnt/e/project_jetsonSmartCar/exp_3/task8")
TREE = Path("/home/chest/ohos-task8-course")
ARTIFACTS = Path("/home/chest/task8-artifacts")
FIRMWARE = DELIV / "firmware"
SRC = DELIV / "src"

VARIANTS = [
    "task8_delay",
    "task8_thread",
    "task8_mutex",
    "task8_msgq",
    "task8_semaphore",
    "task8_chassis",
]
DEVICE_FILES = [
    "device/soc/artery/at32f4xx/liteos_m/include/target_config.h",
    "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h",
    "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    FIRMWARE.mkdir(parents=True, exist_ok=True)
    (DELIV / "logs").mkdir(parents=True, exist_ok=True)

    metadata = {}
    for variant in VARIANTS:
        source_dir = ARTIFACTS / variant
        for suffix in (".bin", ".elf", ".hex"):
            source = source_dir / f"{variant}{suffix}"
            if not source.is_file():
                raise SystemExit(f"missing artifact: {source}")
            target = FIRMWARE / f"{variant}{suffix}"
            shutil.copy2(source, target)
            if suffix == ".bin":
                bin_sha = sha256(target)
                expected = json.loads(
                    (DELIV / "logs" / f"{variant}.check.json").read_text(
                        encoding="utf-8"
                    )
                )["bin"]["sha256"]
                if bin_sha != expected:
                    raise SystemExit(
                        f"digest mismatch for {target}: {bin_sha} != {expected}"
                    )
                (FIRMWARE / f"{variant}.sha256").write_text(
                    f"{bin_sha}  {target.name}\n", encoding="ascii"
                )

        report = json.loads(
            (DELIV / "logs" / f"{variant}.check.json").read_text(encoding="utf-8")
        )
        metadata[variant] = {
            "bin": report["bin"],
            "hex": report["hex"],
            "elf": report["elf"],
            "delivered": {
                "bin": f"firmware/{variant}.bin",
                "hex": f"firmware/{variant}.hex",
                "elf": f"firmware/{variant}.elf",
            },
            "bin_bytes": report["bin"]["size"],
            "size": report["size"],
            "heap": report["heap"],
            "checks_total": len(report["checks"]),
            "checks_failed": report["failed_checks"],
            "pass": report["pass"],
        }

    # Device source snapshot: patched files exactly as used by the build.
    for relative in DEVICE_FILES:
        target = SRC / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(TREE / relative, target)

    # Re-snapshot the installed demo tree so src/ is byte-identical to the build.
    demo_root = TREE / "vendor/hihope/HIHOPE-HH-SLHSP104"
    for relative in [
        "BUILD.gn",
        "demo/BUILD.gn",
        "demo/task8_common/task8_common.h",
        "demo/task8_delay/task8_delay.c",
        "demo/task8_delay/BUILD.gn",
        "demo/task8_thread/task8_thread.c",
        "demo/task8_thread/BUILD.gn",
        "demo/task8_mutex/task8_mutex.c",
        "demo/task8_mutex/BUILD.gn",
        "demo/task8_msgq/task8_msgq.c",
        "demo/task8_msgq/BUILD.gn",
        "demo/task8_semaphore/task8_semaphore.c",
        "demo/task8_semaphore/BUILD.gn",
        "demo/task8_chassis/task8_chassis.c",
        "demo/task8_chassis/BUILD.gn",
    ]:
        source = demo_root / relative
        target = SRC / "vendor/hihope/HIHOPE-HH-SLHSP104" / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)

    lines = [
        "# Task 8 firmware images",
        "",
        "All images are host-side builds for `HIHOPE-HH-SLHSP104` "
        "(`hihope/slhsp104`, `artery/at32f4xx`, LiteOS-M).",
        "They were **not** flashed and no hardware or serial port was used.",
        "",
        "| Variant | Demo | BIN bytes | BIN SHA-256 |",
        "| --- | --- | ---: | --- |",
    ]
    for variant in VARIANTS:
        entry = metadata[variant]
        lines.append(
            f"| `{variant}` | {variant.removeprefix('task8_')} | "
            f"{entry['bin']['size']} | `{entry['bin']['sha256']}` |"
        )
    lines += [
        "",
        "Each `.sha256` file repeats the BIN digest. `../SHA256SUMS` covers "
        "every delivered file. `.elf` files are unstripped for static review; "
        "`.hex` is the same image in Intel HEX form.",
        "",
        "Serial console: USART1, PA9 TX / PA10 (left as input, receiver "
        "disabled), 115200 8N1, no flow control. See `../SERIAL_EXPECTED.md`.",
        "",
    ]
    (FIRMWARE / "README.md").write_text("\n".join(lines), encoding="utf-8")

    (DELIV / "logs" / "MANIFEST.json").write_text(
        json.dumps(
            {
                "scope": "Task 8 build artifacts, host-side only",
                "tree": str(TREE),
                "variants": metadata,
            },
            ensure_ascii=False,
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )

    # SHA256SUMS over every delivered file except itself and temporary work/.
    files = []
    for path in DELIV.rglob("*"):
        if not path.is_file():
            continue
        relative = path.relative_to(DELIV).as_posix()
        if relative == "SHA256SUMS":
            continue
        if relative.startswith("work/"):
            continue
        if "__pycache__" in relative:
            continue
        files.append((relative, path))
    files.sort(key=lambda item: item[0])

    sums = [f"{sha256(path)}  {relative}" for relative, path in files]
    (DELIV / "SHA256SUMS").write_text("\n".join(sums) + "\n", encoding="utf-8")

    print(f"FIRMWARE_FILES={sum(1 for _ in FIRMWARE.iterdir())}")
    print(f"SHA256SUMS_ENTRIES={len(sums)}")
    print(f"SHA256SUMS={DELIV / 'SHA256SUMS'}")
    for variant in VARIANTS:
        entry = metadata[variant]
        print(
            f"{variant} size={entry['bin']['size']} "
            f"sha256={entry['bin']['sha256']}"
        )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
