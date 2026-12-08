#!/usr/bin/env python3
"""Generate the four task-6 product config.json files from the course product.

The only change is product_name; every subsystem, adapter path and feature is
kept identical to the real HIHOPE-HH-SLHSP104 course product.
"""
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = Path("/mnt/e/project_jetsonSmartCar/exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104/config.json")
if not SRC.exists():
    # Windows-side fallback for local generation.
    SRC = Path(r"E:\project_jetsonSmartCar\exp_2\task2\附件\vendor\hihope\HIHOPE-HH-SLHSP104\config.json")

PRODUCTS = ["course_light", "course_gas", "course_bme280", "course_pm25"]

base = json.loads(SRC.read_text(encoding="utf-8"))
for product in PRODUCTS:
    data = dict(base)
    data["product_name"] = product
    out_dir = ROOT / "src-course" / "vendor" / "task6" / product
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / "config.json").write_text(
        json.dumps(data, indent=2, ensure_ascii=False) + "\n", encoding="utf-8"
    )
    print(out_dir / "config.json")
