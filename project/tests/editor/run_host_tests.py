"""Run the editor host test suite and optionally archive evidence.

Usage (from project/):
    python -m unittest discover -s tests/editor -p "test_*.py" -v
    python tests/editor/run_host_tests.py --evidence-dir evidence/host/editor
"""

from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--evidence-dir",
        default=None,
        help="Optional evidence output directory (e.g. evidence/host/editor)",
    )
    parser.add_argument(
        "--pattern", default="test_*.py", help="unittest discover pattern"
    )
    args = parser.parse_args(argv)
    project_root = Path(__file__).resolve().parents[2]
    command = [
        sys.executable,
        "-m",
        "unittest",
        "discover",
        "-s",
        "tests/editor",
        "-p",
        args.pattern,
        "-v",
    ]
    proc = subprocess.run(
        command,
        cwd=str(project_root),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
    )
    output = proc.stdout + proc.stderr
    sys.stdout.write(output)
    match = re.search(r"Ran (\d+) tests?", output)
    tests_run = int(match.group(1)) if match else None
    result = "OK" if proc.returncode == 0 else "FAILED"
    if args.evidence_dir:
        out_dir = Path(args.evidence_dir)
        if not out_dir.is_absolute():
            out_dir = project_root / out_dir
        out_dir.mkdir(parents=True, exist_ok=True)
        (out_dir / "command.txt").write_text(
            " ".join(command) + "\n", encoding="utf-8"
        )
        (out_dir / "unittest.log").write_text(output, encoding="utf-8")
        summary = {
            "timestamp_utc": datetime.now(timezone.utc).strftime(
                "%Y-%m-%dT%H:%M:%SZ"
            ),
            "command": command,
            "python": sys.version.split()[0],
            "platform": platform.platform(),
            "exit_code": proc.returncode,
            "tests_run": tests_run,
            "result": result,
        }
        (out_dir / "result.json").write_text(
            json.dumps(summary, ensure_ascii=False, indent=2) + "\n",
            encoding="utf-8",
        )
        print(f"\nEvidence saved to {out_dir}")
    return proc.returncode


if __name__ == "__main__":
    raise SystemExit(main())
