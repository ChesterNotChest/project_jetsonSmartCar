"""Run software gates and write source-linked evidence; run under WSL/Linux."""
from __future__ import annotations
import hashlib
import json
import re
from pathlib import Path
import subprocess
import sys
from datetime import datetime, timezone

ROOT = Path(__file__).resolve().parents[1]


def main():
    if sys.platform == "win32":
        raise SystemExit("Run in WSL: python3 project/tests/run_all.py")
    out = ROOT / "evidence/host/integrated"
    out.mkdir(parents=True, exist_ok=True)
    gates = [
        ("foundation", ["bash", "tests/foundation/run_tests.sh"]),
        ("motion", [sys.executable, "tests/motion/run_tests.py"]),
        ("storage", ["bash", "tests/storage/run_tests.sh"]),
        ("flash_backend", ["bash", "tests/storage/run_backend_tests.sh"]),
        ("sampling", ["bash", "tests/sampling/run_tests.sh"]),
        ("protocol", ["bash", "tests/protocol/run_tests.sh"]),
        ("missions", ["bash", "tests/missions/run_tests.sh"]),
        ("routes", ["bash", "tests/routes/run_tests.sh"]),
        ("interop", ["bash", "tests/integration/run_tests.sh", "--all"]),
        ("editor_c", [sys.executable, "-m", "unittest", "discover", "-s", "tests/editor", "-p", "test_real_c_controller.py", "-v"]),
        ("build_tools", ["bash", "tests/build/run_tests.sh"]),
        ("stack", ["bash", "tests/stack/run_tests.sh"]),
    ]
    results = []
    for name, command in gates:
        print(f"RUN {name}", flush=True)
        try:
            process = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, timeout=240)
            code, output = process.returncode, process.stdout
        except subprocess.TimeoutExpired as error:
            code, output = 124, (error.stdout or b"") + b"\nGATE TIMEOUT\n"
        log = out / f"{name}.log"
        log.write_bytes(output)
        decoded = output.decode('utf-8', 'replace')
        counts = {'python_test_suites': [int(n) for n in re.findall(r'Ran (\d+) tests?', decoded)],
                  'c_pass_markers': len(re.findall(r'(?m)^(?:PASS\b|test_\S+ PASS\b)', decoded))}
        classified = ROOT / "evidence/host" / name
        classified.mkdir(parents=True, exist_ok=True)
        (classified / "result.json").write_text(json.dumps(
            {"command": command, "exit_code": code,
             "log": str(log.relative_to(ROOT)),
             "log_sha256": hashlib.sha256(output).hexdigest(), **counts}, indent=2) + "\n", encoding="utf-8")
        results.append({"name": name, "command": command, "exit_code": code,
                        "log": str(log.relative_to(ROOT)),
                        "log_sha256": hashlib.sha256(output).hexdigest(), **counts})
        print(f"{'PASS' if code == 0 else 'FAIL'} {name}", flush=True)
        if code:
            print(output.decode("utf-8", "replace")[-2200:], flush=True)
    sources = {}
    for directory in ("firmware/src", "firmware/scripts", "firmware/patches", "tools/route_editor"):
        for path in sorted((ROOT / directory).rglob("*")):
            if path.suffix in (".c", ".h", ".gn", ".py", ".sh", ".patch") and "__pycache__" not in path.parts:
                sources[str(path.relative_to(ROOT))] = hashlib.sha256(path.read_bytes()).hexdigest()
    summary = {"timestamp_utc": datetime.now(timezone.utc).isoformat(),
               "gates": results, "source_sha256": sources,
               "passed": all(item["exit_code"] == 0 for item in results),
               "windows_ui_gate": "Run tests/editor/run_host_tests.py with Windows Python/Tk"}
    (out / "result.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")
    return 0 if summary["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
