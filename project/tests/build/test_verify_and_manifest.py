#!/usr/bin/env python3
"""Tests for resource table extraction, ELF/MAP verification helpers and
manifest/versioned distribution validation.

Run:
  python3 tests/build/test_verify_and_manifest.py -v
"""
from __future__ import annotations

import copy
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = PROJECT_ROOT.parent
SCRIPTS = PROJECT_ROOT / "firmware/scripts"
sys.path.insert(0, str(SCRIPTS))

import route_car_build as build  # noqa: E402
import route_car_common as common  # noqa: E402
import route_car_resources as resources  # noqa: E402
import verify_foundation as verify  # noqa: E402


def write_json(path: Path, data: object) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def make_staged_dist(
    staging: Path,
    *,
    build_id: str,
    bin_content: bytes,
    manifest_extra: dict | None = None,
    foundation_pass: bool = True,
    previous: dict | None = None,
) -> dict:
    staging.mkdir(parents=True, exist_ok=True)
    artifacts = {
        "route_car.bin": ("route_car.bin", bin_content),
        "route_car.elf": ("route_car.elf", b"ELF-" + bin_content),
        "route_car.hex": ("route_car.hex", b":00000001FF\n-" + bin_content),
        "route_car.map": ("route_car.map", b"MAP\n" + bin_content),
    }
    artifacts_meta = {}
    for name, (filename, content) in artifacts.items():
        (staging / filename).write_bytes(content)
        artifacts_meta[name] = {
            "file": filename,
            "size": len(content),
            "sha256": common.sha256_bytes(content),
        }
    table = resources.baseline_resource_table()
    table["source_export"] = {
        "format": "json",
        "path": "fixture/platform/route_car_resources.json",
        "sha256": "0" * 64,
        "export_complete": True,
    }
    table["validation"] = resources.validate_resource_table(table)
    write_json(staging / "resource_table.json", table)
    resource_sha = common.sha256_file(staging / "resource_table.json")
    foundation = {
        "schema_version": 1,
        "product": "route_car",
        "pass": foundation_pass,
        "failed_checks": [] if foundation_pass else ["fixture_failure"],
        "checks": [{"name": "fixture_check", "ok": foundation_pass}],
        "resource_table": {"sha256": resource_sha},
    }
    write_json(staging / "foundation_check.json", foundation)
    foundation_sha = common.sha256_file(staging / "foundation_check.json")
    manifest = {
        "schema_version": 1,
        "product": "route_car",
        "product_name": "route_car",
        "build_id": build_id,
        "generated_at": common.now_iso(),
        "source_version": {"input_tree_sha256": "f" * 64},
        "input": {"input_tree_sha256": "f" * 64},
        "patches": [],
        "tools": {},
        "build": {
            "exit_code": 0,
            "command": ["python", "build.py", "--product-name", "route_car"],
            "command_line": "python build.py --product-name route_car",
        },
        "artifacts": artifacts_meta,
        "memory": {},
        "resource_table": {"file": "resource_table.json", "sha256": resource_sha},
        "foundation_check": {
            "file": "evidence/build/foundation_check.json",
            "sha256": foundation_sha,
            "pass": foundation_pass,
            "checks_total": 1,
            "failed_checks": [] if foundation_pass else ["fixture_failure"],
        },
        "test_hooks": [],
        "previous_version": previous,
    }
    if manifest_extra:
        manifest.update(manifest_extra)
    write_json(staging / "manifest.json", manifest)
    (staging / "SHA256SUMS").write_text(
        build.sha256sums_text(staging, build.SHA256SUMS_ENTRIES), encoding="utf-8"
    )
    return manifest


class PrepareReportTest(unittest.TestCase):
    def test_custom_report_path_and_hash(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            report = root / "evidence/prepare.json"
            write_json(report, {"product": "route_car", "status": "prepared"})
            write_json(root / common.MANAGED_MARKER, {
                "product": "route_car", "status": "prepared",
                "prepare_report": str(report),
                "prepare_report_sha256": common.sha256_file(report),
            })
            self.assertEqual(build.load_prepare_report(root)["status"], "prepared")
            report.write_text("{}")
            with self.assertRaises(build.BuildError):
                build.load_prepare_report(root)


class MemoryBoundaryTest(unittest.TestCase):
    def _good_kwargs(self) -> dict:
        return dict(
            heap_start=0x20001C58,
            heap_end=0x20016000,
            heap_length_symbol=0x143A8,
            stack_limit=0x20016400,
            stack_end=0x20018000,
            estack=0x20018000,
            data_size=0x518,
            bss_size=0x133C,
            reserve_text="((_estack - _Min_Heap_Size) - _Min_Stack_Size) - 0x1400",
            os_mem_disasm=(
                "8008878: ldr r0, [pc, #48]\n"
                "800887c: ldr r2, [pc, #48]\n"
                "8008882: subs r2, r2, r0\n"
                ".word 0x20001c58\n.word 0x20016000\nbl 8007fc0 <LOS_MemInit>"
            ),
        )

    def test_valid_96k_layout_passes(self) -> None:
        result = verify.check_memory_boundaries(**self._good_kwargs())
        self.assertTrue(result["pass"], [k for k, v in result["checks"].items() if not v])
        self.assertEqual(result["heap_size"], 0x143A8)
        self.assertEqual(result["accounted_ram_bytes"], 96 * 1024)
        self.assertEqual(result["static_ram_bytes"], 0x518 + 0x133C)

    def test_heap_over_stack_limit_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["heap_end"] = 0x20017000
        kwargs["heap_length_symbol"] = 0x20017000 - 0x20001C58
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["pass"])
        self.assertFalse(result["checks"]["heap_end_le_stack_limit"])

    def test_zero_or_reversed_heap_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["heap_end"] = kwargs["heap_start"]
        kwargs["heap_length_symbol"] = 0
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["heap_positive"])
        self.assertFalse(result["pass"])

    def test_stack_top_beyond_ram_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["stack_end"] = 0x20019000
        kwargs["estack"] = 0x20019000
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["stack_top_at_or_below_ram_top"])
        self.assertFalse(result["pass"])

    def test_fixed_200k_heap_constant_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["os_mem_disasm"] = "movs r0, #0x32000\nbl LOS_MemInit"
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["no_old_fixed_200k_heap_constant"])
        kwargs["os_mem_disasm"] = "movw r0, #204800"
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["no_old_fixed_200k_heap_constant"])

    def test_heap_length_symbol_mismatch_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["heap_length_symbol"] = 0x32000
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["heap_length_symbol_matches"])

    def test_static_ram_overflow_fails(self) -> None:
        kwargs = self._good_kwargs()
        kwargs["bss_size"] = 96 * 1024
        result = verify.check_memory_boundaries(**kwargs)
        self.assertFalse(result["checks"]["ram_budget_fits_96k"])

    def test_parse_map_extracts_sections_and_boundaries(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            map_path = Path(td) / "route_car.map"
            map_path.write_text(
                "                0x0000000020018000                _estack = 0x20018000\n"
                ".isr_vector     0x0000000008000000      0x184\n"
                ".text           0x0000000008000190    0x1b27c\n"
                ".data           0x0000000020000000      0x518 load address 0x0000000008022c7c\n"
                ".bss            0x0000000020000518     0x133c load address 0x0000000008023194\n"
                "                0x0000000020016400                __stack_limit = (((_estack - _Min_Heap_Size) - _Min_Stack_Size) - 0x1400)\n"
                "                0x0000000020016000                __heap_end = (__stack_limit - _Min_Heap_Size)\n"
                "                0x0000000020001c58                __heap_start = (_end + _Min_Heap_Size)\n"
                "                0x00000000000143a8                __heap_lenth = (__heap_end - __heap_start)\n"
                "                0x0000000008023000                _flash_end = .\n",
                encoding="utf-8",
            )
            parsed = verify.parse_map(map_path)
            self.assertEqual(parsed["sections"][".data"]["size"], 0x518)
            self.assertEqual(parsed["sections"][".bss"]["size"], 0x133C)
            self.assertEqual(parsed["sections"][".isr_vector"]["address"], 0x08000000)
            self.assertEqual(parsed["symbols"]["__heap_start"]["address"], 0x20001C58)
            self.assertEqual(parsed["symbols"]["__heap_end"]["address"], 0x20016000)
            self.assertEqual(parsed["symbols"]["__stack_limit"]["address"], 0x20016400)
            self.assertEqual(parsed["symbols"]["__heap_lenth"]["address"], 0x143A8)


class ResourceTableTest(unittest.TestCase):
    def test_baseline_resource_table_covers_all_required_resources(self) -> None:
        table = resources.baseline_resource_table()
        validation = resources.validate_resource_table(table)
        self.assertTrue(validation["pass"], validation["checks"])
        self.assertEqual(
            sorted(item["name"] for item in table["threads"]),
            ["motion", "sampling", "serial_rx_cmd", "serial_tx"],
        )
        self.assertEqual(
            sorted(item["name"] for item in table["queues"]),
            [
                "sample_job_q",
                "sample_result_q",
                "serial_cmd_q",
                "tx_control_q",
                "tx_telemetry_slot",
            ],
        )
        self.assertEqual(validation["details"]["static_budget_estimate"]["thread_stacks_bytes"], 8192)
        self.assertEqual(validation["details"]["static_budget_estimate"]["queue_storage_bytes"], 8 * 256 + 256 + 16 * 32 + 4 * 48 + 4 * 48)
        self.assertEqual(validation["details"]["static_budget_estimate"]["buffer_bytes"], 1024)

    def test_duplicate_pin_and_vector_detected(self) -> None:
        table = resources.baseline_resource_table()
        table["peripherals"][1]["pins"].append("PA0")
        table["peripherals"][2]["vector"] = "USART1_IRQHandler"
        validation = resources.validate_resource_table(table)
        self.assertFalse(validation["pass"])
        self.assertFalse(validation["checks"]["pins_unique"])
        self.assertFalse(validation["checks"]["vectors_unique"])
        self.assertIn("PA0", validation["details"]["duplicate_pins"])

    def test_missing_resource_detected(self) -> None:
        table = resources.baseline_resource_table()
        table["peripherals"] = [
            p for p in table["peripherals"] if p["resource"] != "TMR3"
        ]
        validation = resources.validate_resource_table(table)
        self.assertFalse(validation["pass"])
        self.assertIn("TMR3", validation["details"]["missing_peripherals"])

    def test_source_json_export_roundtrip(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            src = Path(td)
            table = resources.baseline_resource_table()
            write_json(src / "platform/route_car_resources.json", table)
            loaded, export = resources.load_source_export(src)
            self.assertEqual(export["format"], "json")
            self.assertTrue(export["export_complete"])
            self.assertEqual(export["relative_path"], "platform/route_car_resources.json")
            self.assertTrue(resources.validate_resource_table(loaded)["pass"])
            staging = Path(td) / "stage"
            staging.mkdir()
            out_table, validation, path = build.make_resource_table_json(src, staging)
            self.assertTrue(validation["pass"])
            self.assertTrue(path.is_file())
            self.assertEqual(out_table["source_export"]["format"], "json")

    def test_source_header_fallback_overrides_macros(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            src = Path(td)
            (src / "platform").mkdir()
            (src / "platform/route_car_resources.h").write_text(
                "#define ROUTE_CAR_THREAD_MOTION_STACK_BYTES 4096\n"
                "#define ROUTE_CAR_THREAD_SAMPLING_STACK 3072\n"
                "#define ROUTE_CAR_QUEUE_TX_CONTROL_Q_COUNT 16\n"
                "#define ROUTE_CAR_QUEUE_TX_CONTROL_Q_MSG_SIZE 128\n"
                "#define ROUTE_CAR_RX_RING_BYTES 2048\n",
                encoding="utf-8",
            )
            loaded, export = resources.load_source_export(src)
            self.assertEqual(export["format"], "header_macros")
            self.assertFalse(export["export_complete"])
            threads = {t["name"]: t for t in loaded["threads"]}
            queues = {q["name"]: q for q in loaded["queues"]}
            self.assertEqual(threads["motion"]["stack_bytes"], 4096)
            self.assertEqual(threads["sampling"]["stack_bytes"], 3072)
            self.assertEqual(queues["tx_control_q"]["count"], 16)
            self.assertEqual(queues["tx_control_q"]["msg_size"], 128)
            self.assertEqual(loaded["buffers"][0]["bytes"], 2048)
            self.assertTrue(resources.validate_resource_table(loaded)["pass"])

    def test_missing_source_export_raises(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            with self.assertRaises(FileNotFoundError):
                resources.load_source_export(Path(td))


class ManifestAndRollbackTest(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="route-car-build-test-")
        self.tmp = Path(self._tmp.name)
        self.dist = self.tmp / "project/dist/firmware"
        self.evidence = self.tmp / "project/evidence/build"

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_valid_staging_distribution_passes(self) -> None:
        staging = self.tmp / "stage-valid"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        manifest = build.validate_dist(
            staging, foundation_check_path=staging / "foundation_check.json"
        )
        self.assertEqual(manifest["build_id"], "v1")
        self.assertTrue((staging / "SHA256SUMS").is_file())

    def test_corrupted_manifest_artifacts_checksums_are_detected(self) -> None:
        # Tampered artifact bytes.
        staging = self.tmp / "stage-bin-tamper"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        data = (staging / "route_car.bin").read_bytes()
        (staging / "route_car.bin").write_bytes(data + b"X")
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("artifact SHA-256 mismatch", str(ctx.exception))

        # Tampered manifest hash field.
        staging = self.tmp / "stage-manifest-tamper"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        manifest = json.loads((staging / "manifest.json").read_text(encoding="utf-8"))
        manifest["artifacts"]["route_car.bin"]["sha256"] = "0" * 64
        write_json(staging / "manifest.json", manifest)
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("artifact SHA-256 mismatch", str(ctx.exception))

        # Corrupted SHA256SUMS.
        staging = self.tmp / "stage-sums-tamper"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        sums = (staging / "SHA256SUMS").read_text(encoding="utf-8").replace(
            "  route_car.bin", "  missing.bin", 1
        )
        (staging / "SHA256SUMS").write_text(sums, encoding="utf-8")
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("SHA256SUMS", str(ctx.exception))

        # Malformed manifest JSON.
        staging = self.tmp / "stage-json-tamper"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        (staging / "manifest.json").write_text("{broken json", encoding="utf-8")
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("manifest.json unreadable/corrupt", str(ctx.exception))

        # Foundation check failed or mismatched hash.
        staging = self.tmp / "stage-fc-fail"
        make_staged_dist(
            staging, build_id="v1", bin_content=b"V1-BIN", foundation_pass=False
        )
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("foundation_check", str(ctx.exception))

        # Resource table tampered after manifest.
        staging = self.tmp / "stage-rt-tamper"
        make_staged_dist(staging, build_id="v1", bin_content=b"V1-BIN")
        (staging / "resource_table.json").write_text("{\"threads\":[]}\n", encoding="utf-8")
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("resource_table.json", str(ctx.exception))

        # Build exit code must be zero and hooks must be empty for release manifest.
        staging = self.tmp / "stage-exit"
        make_staged_dist(
            staging,
            build_id="v1",
            bin_content=b"V1-BIN",
            manifest_extra={"build": {"exit_code": 1, "command": ["x"], "command_line": "x"}, "test_hooks": ["route_car_test_hook"]},
        )
        with self.assertRaises(build.BuildError) as ctx:
            build.validate_dist(staging, foundation_check_path=staging / "foundation_check.json")
        self.assertIn("exit_code", str(ctx.exception))
        self.assertIn("test_hooks", str(ctx.exception))

    def test_versioned_commit_archives_previous_and_rolls_back(self) -> None:
        log_path = self.evidence / "build_route_car.log"
        log_path.parent.mkdir(parents=True, exist_ok=True)
        log_path.write_text("=== build v1 ===\n", encoding="utf-8")
        staging1 = self.tmp / "stage-v1"
        make_staged_dist(staging1, build_id="v1", bin_content=b"V1-BIN")
        build.commit_versioned(
            staging1, self.dist, self.evidence, staging1 / "foundation_check.json", log_path
        )
        self.assertEqual((self.dist / "route_car.bin").read_bytes(), b"V1-BIN")
        self.assertEqual(
            json.loads((self.dist / "manifest.json").read_text(encoding="utf-8"))["build_id"],
            "v1",
        )
        self.assertTrue((self.evidence / "foundation_check.json").is_file())
        self.assertTrue((self.evidence / "resource_table.json").is_file())
        self.assertTrue((self.evidence / "manifest.json").is_file())

        previous = build.inspect_previous(self.dist)
        self.assertIsNotNone(previous)
        self.assertEqual(previous["version"], "v1")
        self.assertEqual(previous["bin_sha256"], common.sha256_bytes(b"V1-BIN"))
        staging2 = self.tmp / "stage-v2"
        make_staged_dist(
            staging2, build_id="v2", bin_content=b"V2-BIN", previous=previous
        )
        build.commit_versioned(
            staging2, self.dist, self.evidence, staging2 / "foundation_check.json", log_path
        )
        self.assertEqual((self.dist / "route_car.bin").read_bytes(), b"V2-BIN")
        archive = self.dist / previous["archive_dir"]
        self.assertTrue((archive / "route_car.bin").is_file())
        self.assertEqual((archive / "route_car.bin").read_bytes(), b"V1-BIN")
        self.assertTrue((archive / "foundation_check.json").is_file())
        self.assertEqual(
            json.loads((self.dist / "manifest.json").read_text(encoding="utf-8"))["build_id"],
            "v2",
        )
        self.assertEqual(
            json.loads((self.dist / "manifest.json").read_text(encoding="utf-8"))["previous_version"]["version"],
            "v1",
        )

        # Roll back to v1 and validate restored current + evidence.
        result = build.rollback_dist(self.dist, self.evidence, "v1")
        self.assertEqual(result["restored_version"], "v1")
        self.assertEqual((self.dist / "route_car.bin").read_bytes(), b"V1-BIN")
        self.assertEqual(
            json.loads((self.dist / "manifest.json").read_text(encoding="utf-8"))["build_id"],
            "v1",
        )
        build.validate_dist(
            self.dist, foundation_check_path=self.evidence / "foundation_check.json"
        )

        # A failing staging set must not replace or archive the current dist.
        before_hashes = {
            name: common.sha256_file(self.dist / name)
            for name in build.DIST_CURRENT_FILES
            if (self.dist / name).is_file()
        }
        bad_staging = self.tmp / "stage-bad"
        make_staged_dist(bad_staging, build_id="v3", bin_content=b"V3-BIN")
        (bad_staging / "route_car.bin").write_bytes(b"TAMPERED")
        with self.assertRaises(build.BuildError):
            build.commit_versioned(
                bad_staging,
                self.dist,
                self.evidence,
                bad_staging / "foundation_check.json",
                log_path,
            )
        after_hashes = {
            name: common.sha256_file(self.dist / name)
            for name in build.DIST_CURRENT_FILES
            if (self.dist / name).is_file()
        }
        self.assertEqual(before_hashes, after_hashes)
        self.assertFalse((self.dist / "versions/v3").exists())


class ElfParserTest(unittest.TestCase):
    def test_readelf_symbol_parser_distinguishes_strong_and_weak(self) -> None:
        text = (
            "  3096: 0800d1ad     2 FUNC    WEAK   DEFAULT    2 EXINT0_IRQHandler\n"
            "  3205: 0800d1ac     2 NOTYPE  GLOBAL DEFAULT    2 Default_Handler\n"
            "  3283: 08007a05   104 FUNC    GLOBAL DEFAULT    2 OsTickHandler\n"
            "  3549: 0800d1ad     2 FUNC    WEAK   DEFAULT    2 USART1_IRQHandler\n"
            "  3600: 08001235    12 FUNC    GLOBAL DEFAULT    2 USART1_IRQHandler\n"
        )
        symbols = verify.parse_elf_symbols(text)
        usart = verify.strong_bindings(symbols, "USART1_IRQHandler")
        self.assertEqual(len(usart["strong"]), 1)
        self.assertEqual(usart["strong"][0]["value"], 0x08001235)
        self.assertEqual(len(usart["weak"]), 1)
        exint = verify.strong_bindings(symbols, "EXINT0_IRQHandler")
        self.assertEqual(len(exint["strong"]), 0)
        self.assertEqual(len(exint["weak"]), 1)
        systick = verify.strong_bindings(symbols, "OsTickHandler")
        self.assertEqual(len(systick["strong"]), 1)

    def test_vector_indices_match_at32_cortex_m4_layout(self) -> None:
        self.assertEqual(verify.VECTOR_INDICES["sys_tick"], 15)
        self.assertEqual(verify.VECTOR_INDICES["EXINT0_IRQHandler"], 16 + 6)
        self.assertEqual(verify.VECTOR_INDICES["EXINT2_IRQHandler"], 16 + 8)
        self.assertEqual(verify.VECTOR_INDICES["EXINT9_5_IRQHandler"], 16 + 23)
        self.assertEqual(verify.VECTOR_INDICES["USART1_IRQHandler"], 16 + 37)
        self.assertEqual(verify.VECTOR_INDICES["EXINT15_10_IRQHandler"], 16 + 40)
        text = (
            "08000000 R g_pfnVectors\n"
            "0800d164 W Reset_Handler\n"
            "0800d1ac T Default_Handler\n"
            "08007a04 T OsTickHandler\n"
        )
        parsed = verify.parse_nm(text)
        self.assertEqual(parsed["Reset_Handler"]["address"], 0x0800D164)
        self.assertEqual(parsed["OsTickHandler"]["type"], "T")
        self.assertEqual(
            verify.call_sequence(
                "800888c: f7ff fb98 bl 8007fc0 <LOS_MemInit>\n"
                "8008890: f000 f826 bl 80088e4 <OsLogLevelCheck>\n"
            ),
            ["LOS_MemInit", "OsLogLevelCheck"],
        )

    def test_real_task8_elf_parsing_if_toolchain_and_fixture_available(self) -> None:
        elf = REPO_ROOT / "exp_3/task8/firmware/task8_chassis.elf"
        if not elf.is_file():
            self.skipTest("task8 ELF fixture not present")
        try:
            nm = verify.find_tool("arm-none-eabi-nm")
            objdump = verify.find_tool("arm-none-eabi-objdump")
            readelf = verify.find_tool("arm-none-eabi-readelf")
            objcopy = verify.find_tool("arm-none-eabi-objcopy")
        except FileNotFoundError:
            self.skipTest("ARM toolchain not available")
        nm_symbols = verify.parse_nm(verify.run_tool(nm, ["-n", str(elf)]))
        self.assertEqual(nm_symbols["_estack"]["address"], 0x20018000)
        self.assertEqual(nm_symbols["__heap_end"]["address"], 0x20016000)
        self.assertEqual(nm_symbols["__stack_limit"]["address"], 0x20016400)
        self.assertIn("OsMemSystemInit", nm_symbols)
        symbols = verify.parse_elf_symbols(verify.run_tool(readelf, ["-sW", str(elf)]))
        self.assertEqual(
            len(verify.strong_bindings(symbols, "OsTickHandler")["strong"]), 1
        )
        self.assertEqual(
            len(verify.strong_bindings(symbols, "USART1_IRQHandler")["strong"]), 0
        )
        sections = verify.parse_readelf_sections(
            verify.run_tool(readelf, ["-SW", str(elf)])
        )
        self.assertIn(".isr_vector", sections)
        self.assertEqual(sections[".isr_vector"]["address"], 0x08000000)
        with tempfile.TemporaryDirectory() as td:
            vector_data = verify.dump_section_bytes(
                objcopy, elf, ".isr_vector", Path(td)
            )
            import struct

            words = [
                struct.unpack_from("<I", vector_data, offset)[0]
                for offset in range(0, 16 * 4, 4)
            ]
            self.assertEqual(words[0], 0x20018000)
            self.assertEqual(
                words[1] & ~1, nm_symbols["Reset_Handler"]["address"] & ~1
            )
            main_disasm = verify.run_tool(
                objdump, ["-d", "--disassemble=main", str(elf)]
            )
            calls = verify.call_sequence(main_disasm)
            self.assertIn("uart_print_init", calls)
            self.assertIn("LOS_KernelInit", calls)
            self.assertLess(
                calls.index("uart_print_init"), calls.index("LOS_KernelInit")
            )


if __name__ == "__main__":
    unittest.main(verbosity=2)
