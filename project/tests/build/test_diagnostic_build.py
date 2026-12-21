#!/usr/bin/env python3
"""Tests for the isolated ROUTE_CAR_TEST_HOOKS diagnostic build chain.

Run from project/:
  python3 tests/build/test_diagnostic_build.py -v
"""
from __future__ import annotations

import copy
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

PROJECT_ROOT = Path(__file__).resolve().parents[2]
SCRIPTS = PROJECT_ROOT / "firmware/scripts"
TESTS_DIR = Path(__file__).resolve().parent
for path in (SCRIPTS, TESTS_DIR):
    if str(path) not in sys.path:
        sys.path.insert(0, str(path))

import build_diagnostic  # noqa: E402
import route_car_build as build  # noqa: E402
import route_car_common as common  # noqa: E402
from test_verify_and_manifest import (  # noqa: E402
    make_staged_dist,
    write_json,
)


class DiagnosticGNInjectionTest(unittest.TestCase):
    def setUp(self) -> None:
        self.real_gn = (PROJECT_ROOT / "firmware/src/BUILD.gn").read_text(
            encoding="utf-8"
        )

    def test_inject_adds_macro_and_keeps_sources_and_optimisation(self) -> None:
        mutated = build.inject_diagnostic_cflag(self.real_gn)
        self.assertIn('"-DROUTE_CAR_TEST_HOOKS"', mutated)
        self.assertNotIn('"-DROUTE_CAR_TEST_HOOKS"', self.real_gn)
        self.assertIn('"-Os"', mutated)
        self.assertIn(
            'cflags_c = [ "-Os", "-fno-function-sections" ]', mutated
        )
        self.assertIn('"serial/route_service.c"', mutated)
        self.assertIn('"sampling/sensor_adc.c"', mutated)
        # Injecting twice must fail rather than silently leave a polluted tree.
        with self.assertRaises(build.BuildError):
            build.inject_diagnostic_cflag(mutated)

    def test_inject_handles_existing_cflags_c_block(self) -> None:
        gn = self.real_gn.replace(
            '  cflags = [', '  cflags_c = [ "-Os" ]\n  cflags = [', 1
        )
        mutated = build.inject_diagnostic_cflag(gn)
        self.assertIn('"-DROUTE_CAR_TEST_HOOKS"', mutated)
        self.assertIn('cflags_c = [ "-Os", "-fno-function-sections" ]', mutated)

    def test_missing_cflags_block_is_rejected(self) -> None:
        with self.assertRaises(build.BuildError):
            build.inject_diagnostic_cflag('static_library("route_car_app") {\n}\n')

    def test_temporary_cflags_restore_even_on_build_failure(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            gn_path = build.diagnostic_build_gn_path(root)
            gn_path.parent.mkdir(parents=True)
            original = self.real_gn.encode("utf-8")
            gn_path.write_bytes(original)
            info = None
            with self.assertRaises(RuntimeError):
                with build.temporary_diagnostic_cflags(root) as info:
                    self.assertIn(
                        b'"-DROUTE_CAR_TEST_HOOKS"', gn_path.read_bytes()
                    )
                    raise RuntimeError("simulated build failure")
            self.assertIsNotNone(info)
            self.assertTrue(info["injected"])
            self.assertTrue(info["restored"])
            self.assertEqual(info["original_sha256"], info["restored_sha256"])
            self.assertEqual(gn_path.read_bytes(), original)

    def test_temporary_cflags_restore_on_success(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            gn_path = build.diagnostic_build_gn_path(root)
            gn_path.parent.mkdir(parents=True)
            original = self.real_gn.encode("utf-8")
            gn_path.write_bytes(original)
            with build.temporary_diagnostic_cflags(root) as info:
                self.assertIn(b'"-DROUTE_CAR_TEST_HOOKS"', gn_path.read_bytes())
            self.assertTrue(info["restored"])
            self.assertEqual(gn_path.read_bytes(), original)


class DiagnosticManifestTest(unittest.TestCase):
    def _foundation(self, hooks: list[str], diagnostic: bool) -> dict:
        return {
            "schema_version": 1,
            "product": "route_car",
            "build_variant": "diagnostic" if diagnostic else "release",
            "diagnostic": diagnostic,
            "pass": True,
            "failed_checks": [],
            "checks": [{"name": "fixture", "ok": True}],
            "heap": {
                "heap_start": 0x20001C58,
                "heap_end": 0x20016000,
                "heap_size": 0x143A8,
                "heap_length_symbol": 0x143A8,
                "stack_limit": 0x20016400,
                "stack_end": 0x20018000,
                "estack": 0x20018000,
                "stack_region_bytes": 0x1C00,
                "accounted_ram_bytes": 96 * 1024,
                "map_sections": {
                    "flash": {".text": {"address": 0x08000190, "size": 0x30000}},
                    "ram": {".bss": {"address": 0x20000590, "size": 0x8AA8}},
                },
                "flash": {
                    "base": "0x08000000",
                    "limit_bytes": 258048,
                    "bin_bytes": 200000,
                    "fits": True,
                },
                "ram": {"size_bytes": 96 * 1024},
            },
            "test_hooks": {
                "diagnostic": diagnostic,
                "symbols": hooks,
                "strings": [],
                "expected_symbols": list(build.REQUIRED_DIAGNOSTIC_TEST_HOOKS),
                "missing_expected": [],
            },
            "resource_table_map_size": {
                "declared": {"static_total_bytes": 12416},
                "map": {"flash_bin_bytes": 200000, "ram_static_bytes": 0x8AA8},
                "map_size_bytes": 0x8AA8,
            },
        }

    def _build_manifest(self, tmp: Path, *, variant: str) -> dict:
        root = tmp / f"root-{variant}"
        root.mkdir(parents=True)
        write_json(
            root / "vendor/hihope/route_car/config.json",
            {
                "board": "slhsp104",
                "device_company": "hihope",
                "kernel_type": "liteos_m",
                "ohos_version": "OpenHarmony 4.1",
            },
        )
        log_path = tmp / f"build-{variant}.log"
        log_path.write_text("log\n", encoding="utf-8")
        hooks = list(build.REQUIRED_DIAGNOSTIC_TEST_HOOKS) if variant == "diagnostic" else []
        foundation = self._foundation(hooks, variant == "diagnostic")
        artifacts = {
            name: {
                "file": name,
                "size": 4,
                "sha256": "a" * 64,
            }
            for name in (
                "route_car.bin",
                "route_car.elf",
                "route_car.hex",
                "route_car.map",
            )
        }
        prepare_report = {
            "inputs": {"input_tree_sha256": "b" * 64},
            "upstream_source": {},
        }
        report_path = root / ".route_car_prepare.json"
        write_json(report_path, prepare_report)
        write_json(
            root / ".route_car_workspace.json",
            {
                "product": "route_car",
                "status": "prepared",
                "prepare_report": str(report_path),
                "prepare_report_sha256": common.sha256_file(report_path),
            },
        )
        resource_table = {
            "validation": {"details": {"static_budget_estimate": {"static_total_bytes": 12416}}},
            "threads": [],
            "queues": [],
            "mutexes": [],
            "buffers": [],
            "peripherals": [],
            "reserved_unused": [],
            "source_export": {},
        }
        diagnostic_meta = (
            {
                "path": str(build.diagnostic_build_gn_path(root)),
                "macro": build.DIAGNOSTIC_MACRO,
                "original_sha256": "c" * 64,
                "restored_sha256": "c" * 64,
                "injected": True,
                "restored": True,
            }
            if variant == "diagnostic"
            else None
        )
        return build.build_manifest(
            root=root,
            project_root=tmp,
            prepare_report=prepare_report,
            artifacts=artifacts,
            resource_table=resource_table,
            resource_table_sha="d" * 64,
            foundation_check=foundation,
            foundation_check_sha="e" * 64,
            build_command=["python", "build.py"],
            build_command_line="python build.py",
            build_log_path=log_path,
            tools={},
            previous=None,
            build_id=f"{variant}-v1",
            variant=variant,
            diagnostic_meta=diagnostic_meta,
        )

    def test_build_manifest_records_variant_limits_reserve_and_map_size(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            release = self._build_manifest(tmp, variant="release")
            self.assertEqual(release["build_variant"], "release")
            self.assertIs(release["diagnostic"], False)
            self.assertEqual(release["flash_limit_bytes"], 258048)
            self.assertEqual(release["calibration_region"]["start_address"], 0x0803F000)
            self.assertEqual(release["calibration_region"]["end_address"], 0x08040000)
            self.assertEqual(release["calibration_region"]["page_bytes"], 2048)
            self.assertEqual(release["calibration_region"]["slots"], 2)
            self.assertEqual(release["test_hooks"], [])
            self.assertEqual(release["memory"]["resource_table_map_size"]["declared"]["static_total_bytes"], 12416)

            diagnostic = self._build_manifest(tmp, variant="diagnostic")
            self.assertEqual(diagnostic["build_variant"], "diagnostic")
            self.assertIs(diagnostic["diagnostic"], True)
            self.assertEqual(
                diagnostic["test_hooks"],
                sorted(build.REQUIRED_DIAGNOSTIC_TEST_HOOKS),
            )
            self.assertEqual(
                diagnostic["build"]["diagnostic_macro"], "ROUTE_CAR_TEST_HOOKS"
            )
            self.assertTrue(diagnostic["build"]["diagnostic_gn_restore"]["restored"])
            self.assertEqual(
                diagnostic["foundation_check"]["file"],
                "evidence/build/diagnostic/foundation_check.json",
            )

    def test_manifest_validation_accepts_real_diagnostic_manifest_only(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            tmp = Path(td)
            manifest = self._build_manifest(tmp, variant="diagnostic")
            staging = tmp / "stage"
            make_staged_dist(
                staging,
                build_id="diag-v1",
                bin_content=b"DIAG-BIN",
                manifest_extra={
                    "build_variant": manifest["build_variant"],
                    "diagnostic": manifest["diagnostic"],
                    "test_hooks": copy.deepcopy(manifest["test_hooks"]),
                    "flash_limit_bytes": manifest["flash_limit_bytes"],
                    "calibration_region": copy.deepcopy(manifest["calibration_region"]),
                },
                foundation_extra={
                    "build_variant": "diagnostic",
                    "diagnostic": True,
                    "test_hooks": {"symbols": manifest["test_hooks"], "strings": []},
                },
            )
            validated = build.validate_dist(
                staging, foundation_check_path=staging / "foundation_check.json"
            )
            self.assertEqual(validated["build_variant"], "diagnostic")
            self.assertEqual(
                validated["test_hooks"], sorted(build.REQUIRED_DIAGNOSTIC_TEST_HOOKS)
            )


class DiagnosticWrapperTest(unittest.TestCase):
    def test_wrapper_always_forces_diagnostic_variant(self) -> None:
        captured: list[list[str]] = []

        def fake_main(argv: list[str]) -> int:
            captured.append(list(argv))
            return 7

        with mock.patch.object(build, "main", side_effect=fake_main):
            rc = build_diagnostic.main(["--rollback", "diag-v1"])
        self.assertEqual(rc, 7)
        self.assertIn("--diagnostic", captured[0])
        self.assertIn("--rollback", captured[0])

        with mock.patch.object(build, "main", side_effect=fake_main):
            build_diagnostic.main(["--diagnostic", "--validate-dist", "x"])
        self.assertEqual(captured[1].count("--diagnostic"), 1)


if __name__ == "__main__":
    unittest.main(verbosity=2)
