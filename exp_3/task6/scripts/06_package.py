#!/usr/bin/env python3
"""Create manifest.json and SHA256SUMS for the task-6 delivery."""
import hashlib
import json
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path("/mnt/e/project_jetsonSmartCar/exp_3/task6")
DOCX_DIR = Path("/mnt/e/project_jetsonSmartCar/实验3/任务6--智能小车数据采集能力实现--光照、可燃气体、气压、PM2.5数据采集")
PRODUCTS = ["course_light", "course_gas", "course_bme280", "course_pm25"]

INCLUDE_DIRS = ["firmware", "artifacts", "logs", "src-course", "patches", "scripts", "tools", "docs"]
INCLUDE_ROOT_FILES = ["README.md", "REPORT.md", "HARDWARE_REQUIREMENTS.md", "manifest.json"]


def sha256(path):
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def delivered_files():
    files = []
    for d in INCLUDE_DIRS:
        base = ROOT / d
        if not base.exists():
            continue
        for path in base.rglob("*"):
            if not path.is_file():
                continue
            if "__pycache__" in path.parts or path.suffix == ".pyc":
                continue
            if path.name == "SHA256SUMS":
                continue
            files.append(path)
    for name in INCLUDE_ROOT_FILES:
        path = ROOT / name
        if path.is_file() and path.name != "SHA256SUMS":
            files.append(path)
    return sorted(set(files), key=lambda p: p.relative_to(ROOT).as_posix())


def main():
    products = {}
    for product in PRODUCTS:
        bin_path = ROOT / "firmware" / f"{product}.bin"
        elf_path = ROOT / "firmware" / f"{product}.elf"
        hex_path = ROOT / "firmware" / f"{product}.hex"
        verify_path = ROOT / "logs" / f"{product}.verify.json"
        build_log = ROOT / "logs" / f"{product}.build.log"
        verify = json.loads(verify_path.read_text(encoding="utf-8")) if verify_path.exists() else {}
        checks = verify.get("checks", [])
        products[product] = {
            "bin": {
                "path": f"firmware/{product}.bin",
                "size": bin_path.stat().st_size if bin_path.exists() else None,
                "sha256": sha256(bin_path) if bin_path.exists() else None,
            },
            "elf": {
                "path": f"firmware/{product}.elf",
                "size": elf_path.stat().st_size if elf_path.exists() else None,
                "sha256": sha256(elf_path) if elf_path.exists() else None,
            },
            "hex": {
                "path": f"firmware/{product}.hex",
                "size": hex_path.stat().st_size if hex_path.exists() else None,
                "sha256": sha256(hex_path) if hex_path.exists() else None,
            },
            "build_log": f"logs/{product}.build.log",
            "build_log_sha256": sha256(build_log) if build_log.exists() else None,
            "verify_log": f"logs/{product}.verify.json",
            "verify_passed": bool(verify.get("passed")),
            "checks_passed": sum(1 for c in checks if c.get("ok")),
            "checks_total": len(checks),
        }

    docx = []
    for path in sorted(DOCX_DIR.glob("*.docx")):
        docx.append({"name": path.name, "size": path.stat().st_size, "sha256": sha256(path)})

    files = delivered_files()
    source_hashes = {
        p.relative_to(ROOT).as_posix(): sha256(p)
        for p in files
        if p.relative_to(ROOT).parts[0] in {"src-course", "patches", "scripts", "tools", "docs"}
    }

    manifest = {
        "task": "实验3 任务6 光照、可燃气体、气压、PM2.5 数据采集",
        "generated_at_utc": datetime.now(timezone.utc).isoformat(),
        "board": "HIHOPE-HH-SLHSP104 / AT32F403A (LiteOS-M)",
        "isolated_workspace": "/home/chest/ohos-task6-course",
        "course_package": "/mnt/e/project_jetsonSmartCar/exp_2/task2/附件",
        "hardware_operation": "none (no flash, reset, UART or sensor access)",
        "products": products,
        "source_docx": docx,
        "source_hashes": source_hashes,
        "sha256sums_file": "SHA256SUMS",
    }
    (ROOT / "manifest.json").write_text(
        json.dumps(manifest, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )

    # Re-collect after manifest.json was written so it is included.
    files = delivered_files()
    lines = []
    for path in files:
        if path.name == "SHA256SUMS":
            continue
        lines.append(f"{sha256(path)}  {path.relative_to(ROOT).as_posix()}")
    (ROOT / "SHA256SUMS").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")

    print(f"manifest.json: {len(products)} products")
    print(f"SHA256SUMS: {len(lines)} files")
    print(f"all_verify_passed={all(p['verify_passed'] for p in products.values())}")


if __name__ == "__main__":
    main()
