"""Tests for the real ARM stack-usage gate.

Run in WSL/Linux with the course ARM GCC 10.3 toolchain available:
    bash tests/stack/run_tests.sh
"""
from __future__ import annotations

import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SCRIPT = PROJECT_ROOT / "firmware" / "scripts" / "check_stack_usage.py"
DEFAULT_ROOT = Path(os.environ.get("ROUTE_CAR_ROOT", str(Path.home() / "ohos-route-car")))
DEFAULT_COMPILER = Path(
    os.environ.get(
        "ROUTE_CAR_ARM_BIN",
        str(Path.home() / "ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"),
    )
)


def load_gate_module():
    spec = importlib.util.spec_from_file_location("check_stack_usage_under_test", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    assert spec.loader is not None
    spec.loader.exec_module(module)
    return module


def compiler_and_objdump():
    raw = DEFAULT_COMPILER
    candidate = raw / "arm-none-eabi-gcc" if raw.is_dir() else raw
    if not candidate.is_file():
        found = shutil.which("arm-none-eabi-gcc")
        if not found:
            return None, None
        candidate = Path(found)
    objdump = candidate.parent / "arm-none-eabi-objdump"
    if not objdump.is_file():
        found_objdump = shutil.which("arm-none-eabi-objdump")
        if not found_objdump:
            return candidate, None
        objdump = Path(found_objdump)
    return candidate, objdump


def toolchain_available() -> bool:
    compiler, objdump = compiler_and_objdump()
    if compiler is None or objdump is None or not DEFAULT_ROOT.is_dir():
        return False
    required = [
        DEFAULT_ROOT / "kernel/liteos_m/kal/cmsis",
        DEFAULT_ROOT / "device/soc/artery/at32f4xx/liteos_m/include",
        DEFAULT_ROOT / "third_party/cmsis/CMSIS/Core/Include",
    ]
    return all(path.is_dir() for path in required)


def patch_stack_size(source_root: Path, stack_bytes: int) -> None:
    header = source_root / "platform/route_car_resources.h"
    text = header.read_text(encoding="utf-8")
    text2, count = re.subn(
        r"(#define\s+ROUTE_CAR_THREAD_STACK_BYTES\s+)\d+U?",
        rf"\g<1>{stack_bytes}U",
        text,
    )
    if count != 1:
        raise AssertionError("ROUTE_CAR_THREAD_STACK_BYTES macro not patched")
    header.write_text(text2, encoding="utf-8")

    json_path = source_root / "platform/route_car_resources.json"
    data = json.loads(json_path.read_text(encoding="utf-8-sig"))
    for thread in data.get("threads", []):
        if thread.get("name") in ("motion", "serial_rx_cmd", "serial_tx", "sampling"):
            thread["stack_bytes"] = stack_bytes
    json_path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")

    c_path = source_root / "platform/route_car_resources.c"
    c_text = c_path.read_text(encoding="utf-8")
    c_text2, _ = re.subn(
        r"(ROUTE_CAR_RESTYPE_THREAD,\s*)\d+U?,",
        rf"\g<1>{stack_bytes}U,",
        c_text,
    )
    if c_text2 != c_text:
        c_path.write_text(c_text2, encoding="utf-8")


class StackGateUnitTests(unittest.TestCase):
    def test_reserve_policy_has_explicit_positive_budgets(self):
        module = load_gate_module()
        policy = module.RESERVE_POLICY
        for key in (
            "libc_format_reserve_bytes",
            "rtos_context_reserve_bytes",
            "rtos_api_reserve_bytes",
            "unresolved_indirect_call_reserve_bytes",
        ):
            self.assertIsInstance(policy[key], int)
            self.assertGreater(policy[key], 0)
        self.assertGreaterEqual(policy["libc_format_reserve_bytes"], 512)
        self.assertGreaterEqual(policy["rtos_context_reserve_bytes"], 128)

    def test_cli_defaults_and_reviewed_focus_operations(self):
        module = load_gate_module()
        parser = module.build_arg_parser()
        args = parser.parse_args([])
        self.assertTrue(args.root.endswith("ohos-route-car"))
        self.assertEqual(args.project_root, str(PROJECT_ROOT))
        self.assertEqual(
            tuple(module.FOCUS_OPERATIONS),
            ("LOAD", "DEFAULTS", "SAVE", "GET", "DIAG"),
        )
        # Every reviewed chain function record must exist in the 27-source tree.
        source_root = PROJECT_ROOT / "firmware/src"
        for chain in module.REVIEWED_CHAINS:
            self.assertIn(chain["operation"], module.FOCUS_OPERATIONS)
            for rel, _ in chain["frames"]:
                self.assertTrue((source_root / rel).is_file(), rel)


@unittest.skipUnless(toolchain_available(), "course ARM GCC 10.3 / prepared root not available")
class StackGateIntegrationTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="route_car_stack_test_")
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.compiler, self.objdump = compiler_and_objdump()

    def make_source(self, stack_bytes: int) -> Path:
        dst = self.tmp / f"src_{stack_bytes}"
        shutil.copytree(PROJECT_ROOT / "firmware/src", dst)
        patch_stack_size(dst, stack_bytes)
        return dst

    def run_gate(
        self,
        *,
        source_root: Path,
        out_name: str,
        compiler: Path | None = None,
        objdump: Path | None = None,
    ) -> tuple[subprocess.CompletedProcess[str], Path]:
        out = self.tmp / out_name
        command = [
            sys.executable,
            str(SCRIPT),
            "--root",
            str(DEFAULT_ROOT),
            "--project-root",
            str(PROJECT_ROOT),
            "--source-root",
            str(source_root),
            "--compiler",
            str(compiler or self.compiler),
            "--objdump",
            str(objdump or self.objdump),
            "--out",
            str(out),
        ]
        completed = subprocess.run(
            command,
            cwd=str(PROJECT_ROOT),
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            timeout=300,
        )
        return completed, out

    def write_compiler_wrapper(self, mode: str) -> Path:
        wrapper = self.tmp / f"arm-none-eabi-gcc-wrapper-{mode}.sh"
        compiler = self.compiler
        script = f"""#!/usr/bin/env bash
set -u
REAL={compiler!s}
if [ "$#" -gt 0 ] && [ "$1" = "--version" ]; then
  exec "$REAL" "$@"
fi
"$REAL" "$@" || exit $?
out=""
prev=""
target=0
for arg in "$@"; do
  if [ "$prev" = "-o" ]; then out="$arg"; fi
  case "$arg" in
    */calibration_persist.c) target=1 ;;
  esac
  prev="$arg"
done
base="${{out%.o}}"
if [ "$target" -eq 1 ] && [ -n "$out" ]; then
  case "{mode}" in
    drop_su) rm -f "${{base}}.su" ;;
    drop_record)
      if [ -f "${{base}}.su" ]; then
        grep -v "calibration_persist_command" "${{base}}.su" > "${{base}}.su.tmp" || true
        mv "${{base}}.su.tmp" "${{base}}.su"
      fi
      ;;
  esac
fi
exit 0
"""
        wrapper.write_text(script, encoding="utf-8")
        wrapper.chmod(wrapper.stat().st_mode | stat.S_IXUSR | stat.S_IXGRP | stat.S_IXOTH)
        return wrapper

    def test_original_2048_stack_fails_all_focus_operations(self):
        source = self.make_source(2048)
        completed, out = self.run_gate(source_root=source, out_name="stack_2048.json")
        self.assertEqual(completed.returncode, 1, completed.stdout)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertFalse(report["pass"])
        self.assertIn("thread_stack_sufficient", report["failed_checks"])
        self.assertEqual(report["thread_stacks"]["route_car_resources_h"]["motion"], 2048)
        for operation in ("LOAD", "DEFAULTS", "SAVE", "GET", "DIAG"):
            info = report["operations"][operation]
            self.assertTrue(info["present"], operation)
            self.assertFalse(info["pass"], operation)
            self.assertGreater(info["required_bytes"], 2048)
            self.assertEqual(info["declared_stack_bytes"], 2048)
            self.assertLess(info["headroom_bytes"], 0)
        # GET/DEFAULTS contain an unresolved indirect call (calibration_command
        # backend function pointer), which must be explicitly listed.
        get_calls = report["operations"]["GET"]["unresolved_indirect_calls"]
        self.assertTrue(any("calibration_command" in entry["function"] for entry in get_calls))
        # Flash callbacks are explicitly resolved, not silently ignored.
        load_frames = [
            entry
            for chain in report["reviewed_chains"]
            if chain["operation"] == "LOAD"
            for entry in chain["resolved_indirect_calls"]
        ]
        self.assertTrue(any("valid_slot" in entry["function"] for entry in load_frames))
        self.assertTrue(any("resolved_by_reviewed_target" in entry["status"] for entry in load_frames))

    def test_4096_stack_passes_with_real_flags_and_27_objects(self):
        source = self.make_source(4096)
        completed, out = self.run_gate(source_root=source, out_name="stack_4096.json")
        self.assertEqual(completed.returncode, 0, completed.stdout)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertTrue(report["pass"])
        self.assertEqual(report["failed_checks"], [])
        self.assertEqual(report["compiled_sources"]["count"], 27)
        self.assertEqual(report["compiled_sources"]["success_count"], 27)
        self.assertEqual(report["compiled_sources"]["missing_su_files"], [])
        self.assertGreater(report["compiled_sources"]["records_total"], 300)
        self.assertEqual(report["effective_flags"]["effective_optimization"], "-Os")
        self.assertTrue(report["effective_flags"]["cflags_c_used"])
        self.assertEqual(len(report["source_sha256"]), 27)
        self.assertEqual(report["thread_stacks"]["route_car_resources_h"]["motion"], 4096)
        self.assertEqual(report["thread_stacks"]["route_car_resources_json"]["motion"], 4096)
        self.assertEqual(report["thread_stacks"]["route_car_resources_c"]["motion"], 4096)
        for operation in ("LOAD", "DEFAULTS", "SAVE", "GET", "DIAG"):
            info = report["operations"][operation]
            self.assertTrue(info["present"], operation)
            self.assertTrue(info["pass"], operation)
            self.assertLessEqual(info["required_bytes"], 4096)
            self.assertGreaterEqual(info["headroom_bytes"], 0)
        self.assertIsNotNone(report["max_chain"])
        self.assertLessEqual(report["max_chain"]["required_bytes"], 4096)

    def test_missing_compiler_fails_nonzero_and_writes_failure_report(self):
        source = self.make_source(4096)
        missing = self.tmp / "does-not-exist" / "arm-none-eabi-gcc"
        completed, out = self.run_gate(
            source_root=source,
            out_name="missing_tool.json",
            compiler=missing,
            objdump=self.objdump,
        )
        self.assertNotEqual(completed.returncode, 0)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertFalse(report["pass"])
        self.assertIn("tools_present", report["failed_checks"])

    def test_missing_source_fails_nonzero(self):
        source = self.make_source(4096)
        (source / "serial/route_service.c").unlink()
        completed, out = self.run_gate(source_root=source, out_name="missing_source.json")
        self.assertNotEqual(completed.returncode, 0)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertFalse(report["pass"])
        self.assertIn("required_sources_present", report["failed_checks"])

    @unittest.skipIf(os.name == "nt", "wrapper compiler test requires POSIX shell")
    def test_missing_stack_usage_record_fails_nonzero(self):
        source = self.make_source(4096)
        wrapper = self.write_compiler_wrapper("drop_su")
        completed, out = self.run_gate(
            source_root=source,
            out_name="missing_su.json",
            compiler=wrapper,
        )
        self.assertNotEqual(completed.returncode, 0)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertFalse(report["pass"])
        self.assertIn("stack_usage_records_present", report["failed_checks"])
        self.assertIn("platform/calibration_persist.c", report["compiled_sources"]["missing_su_files"])

    @unittest.skipIf(os.name == "nt", "wrapper compiler test requires POSIX shell")
    def test_missing_chain_function_record_fails_nonzero(self):
        source = self.make_source(4096)
        wrapper = self.write_compiler_wrapper("drop_record")
        completed, out = self.run_gate(
            source_root=source,
            out_name="missing_record.json",
            compiler=wrapper,
        )
        self.assertNotEqual(completed.returncode, 0)
        report = json.loads(out.read_text(encoding="utf-8"))
        self.assertFalse(report["pass"])
        self.assertIn("reviewed_chains_resolved", report["failed_checks"])
        self.assertTrue(
            any("calibration_persist.c:calibration_persist_command" in item
                for item in report.get("missing_chain_records", []))
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
