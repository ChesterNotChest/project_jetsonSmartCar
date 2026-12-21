#!/usr/bin/env python3
"""Product layout, provenance and patch contract checks for route_car."""
from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = PROJECT_ROOT.parent
PRODUCT_DIR = PROJECT_ROOT / "firmware/product/route_car"
PATCH_DIR = PROJECT_ROOT / "firmware/patches"
SCRIPTS_DIR = PROJECT_ROOT / "firmware/scripts"
COURSE_PRODUCT = REPO_ROOT / "exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104"


def strip_gn_comments(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


class ProductSourcesTest(unittest.TestCase):
    def test_required_product_layout_files(self) -> None:
        required = [
            "BUILD.gn",
            "config.json",
            "ohos.build",
            "kernel_configs/debug.config",
            "hals/utils/sys_param/BUILD.gn",
            "hals/utils/sys_param/hal_sys_param.c",
            "hals/utils/sys_param/vendor.para",
            "hals/utils/token/BUILD.gn",
            "hals/utils/token/hal_token.c",
            "provenance.json",
        ]
        for relative in required:
            self.assertTrue(
                (PRODUCT_DIR / relative).is_file(),
                f"missing product file: {relative}",
            )
        self.assertFalse(
            (PRODUCT_DIR / "demo").exists(),
            "product source must not carry course demo directory",
        )

    def test_config_and_ohos_build(self) -> None:
        config = json.loads((PRODUCT_DIR / "config.json").read_text(encoding="utf-8"))
        self.assertEqual(config["product_name"], "route_car")
        self.assertEqual(config["board"], "slhsp104")
        self.assertEqual(config["kernel_type"], "liteos_m")
        self.assertEqual(config["device_company"], "hihope")
        self.assertEqual(config["type"], "mini")
        self.assertEqual(
            config["product_adapter_dir"], "//vendor/hihope/route_car/hals"
        )
        self.assertEqual(config["ohos_version"], "OpenHarmony 4.1")
        ohos_build = json.loads((PRODUCT_DIR / "ohos.build").read_text(encoding="utf-8"))
        self.assertEqual(ohos_build["subsystem"], "product_route_car")
        modules = []
        for part in ohos_build["parts"].values():
            modules.extend(part["module_list"])
        self.assertEqual(modules, ["//vendor/hihope/route_car:route_car"])

    def test_course_subsystem_list_preserved(self) -> None:
        if not (COURSE_PRODUCT / "config.json").is_file():
            self.skipTest("course attachment config.json not present")
        current = json.loads((PRODUCT_DIR / "config.json").read_text(encoding="utf-8"))
        upstream = json.loads(
            (COURSE_PRODUCT / "config.json").read_text(encoding="utf-8")
        )
        self.assertEqual(current["subsystems"], upstream["subsystems"])
        self.assertEqual(current["vendor_adapter_dir"], upstream["vendor_adapter_dir"])
        self.assertEqual(current["third_party_dir"], upstream["third_party_dir"])

    def test_kernel_config_and_hals_copied_byte_for_byte(self) -> None:
        if not COURSE_PRODUCT.is_dir():
            self.skipTest("course attachment product directory not present")
        copied = [
            "kernel_configs/debug.config",
            "hals/utils/sys_param/BUILD.gn",
            "hals/utils/sys_param/hal_sys_param.c",
            "hals/utils/sys_param/vendor.para",
            "hals/utils/token/BUILD.gn",
            "hals/utils/token/hal_token.c",
        ]
        for relative in copied:
            self.assertEqual(
                (PRODUCT_DIR / relative).read_bytes(),
                (COURSE_PRODUCT / relative).read_bytes(),
                f"copied course file differs: {relative}",
            )

    def test_build_gn_whole_archive_route_car_app_no_course_demo(self) -> None:
        raw = (PRODUCT_DIR / "BUILD.gn").read_text(encoding="utf-8")
        active = strip_gn_comments(raw)
        self.assertIn('import("//device/soc/artery/at32f4xx/util/util.gni")', active)
        self.assertIn('at32f4xxx_firmware("route_car")', active)
        for lib in ("bootstrap", "broadcast", "route_car_app"):
            self.assertIn(f'"{lib}"', active)
        self.assertIn(
            "//vendor/hihope/route_car/demo/route_car:route_car_app", active
        )
        self.assertNotIn("demo_group", active)
        self.assertNotIn("led_demo", active)
        self.assertNotIn("task8_", active)

    def test_provenance_records_source_versions_truthfully(self) -> None:
        provenance = json.loads(
            (PRODUCT_DIR / "provenance.json").read_text(encoding="utf-8")
        )
        self.assertEqual(provenance["product_name"], "route_car")
        self.assertEqual(provenance["upstream_product_name"], "HIHOPE-HH-SLHSP104")
        self.assertIn(
            "exp_2/task2/附件/vendor/hihope/HIHOPE-HH-SLHSP104",
            provenance["upstream_source"],
        )
        self.assertEqual(
            provenance["upstream_config"]["ohos_version"], "OpenHarmony 3.2"
        )
        self.assertEqual(
            provenance["upstream_vendor_para_software_version"],
            "OpenHarmony 4.1 Release",
        )
        self.assertIn("4.1", provenance["actual_build_tree"]["release"])
        self.assertEqual(provenance["actual_build_tree"]["sdk_version"], "4.1.7.5")
        copied = provenance["copied_source_files_sha256"]
        for relative, expected in copied.items():
            self.assertNotEqual(expected, "PLACEHOLDER")
            actual_path = PRODUCT_DIR / relative
            self.assertTrue(actual_path.is_file(), relative)
            import hashlib

            actual = hashlib.sha256(actual_path.read_bytes()).hexdigest()
            self.assertEqual(actual, expected, f"provenance hash mismatch: {relative}")

    def test_patches_exist_and_wrapper_contract(self) -> None:
        patches = sorted(p.name for p in PATCH_DIR.glob("*.patch"))
        self.assertEqual(
            patches,
            ["0001-heap-from-linker.patch", "0002-usart1-bidirectional.patch", "0003-calibration-flash-reservation.patch"],
        )
        heap = (PATCH_DIR / "0001-heap-from-linker.patch").read_text(
            encoding="utf-8", errors="replace"
        )
        self.assertIn(
            "#define LOSCFG_SYS_HEAP_SIZE", heap
        )
        self.assertIn("__heap_end", heap)
        self.assertIn("__heap_start", heap)
        self.assertNotIn("+***", heap)
        self.assertNotIn("+ 200*1024", heap)

        serial = (PATCH_DIR / "0002-usart1-bidirectional.patch").read_text(
            encoding="utf-8", errors="replace"
        )
        self.assertIn("route_uart_board_init", serial)
        self.assertIn("route_uart_putchar", serial)
        self.assertIn("device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h", serial)
        self.assertIn("device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c", serial)
        self.assertIn("device/soc/artery/at32f4xx/liteos_m/src/main/main.c", serial)
        # Removed lines for legacy USART2/DMA/ISR code.
        removed_lines = [
            line[1:]
            for line in serial.splitlines()
            if line.startswith("-") and not line.startswith("---")
        ]
        removed = "\n".join(removed_lines)
        for token in (
            "void USART2_IRQHandler",
            "void Usart2_send_byte",
            "usart_dma_transmitter_enable",
            "dma_channel_enable(DMA_CH_RX",
            "#define PRINT_UART USART2",
        ):
            self.assertIn(token, removed)
        added_lines = [
            line[1:]
            for line in serial.splitlines()
            if line.startswith("+") and not line.startswith("+++")
        ]
        added = "\n".join(added_lines)
        self.assertIn("route_uart_board_init(baudrate);", added)
        self.assertIn("route_uart_putchar((int)ch);", added)
        main_section = serial.split("src/main/main.c", 1)[1]
        main_lines = []
        for line in main_section.splitlines():
            if line.startswith("+++"):
                continue
            if line.startswith(("+", " ", "-")):
                if line.startswith("-"):
                    continue
                main_lines.append(line[1:])
        main_text = "\n".join(main_lines)
        self.assertIn("uart_print_init(115200);", main_text)
        self.assertLess(
            main_text.index("uart_print_init(115200);"),
            main_text.index("LOS_KernelInit()"),
        )
        self.assertIn("[route_car] boot", main_text)
        self.assertNotIn("PRINT_UART USART2", added)

    def test_scripts_present_and_build_contract(self) -> None:
        required = [
            "prepare_workspace.sh",
            "build_route_car.sh",
            "verify_foundation.py",
            "route_car_common.py",
            "route_car_prepare.py",
            "route_car_build.py",
            "route_car_resources.py",
            "README.md",
        ]
        for name in required:
            self.assertTrue((SCRIPTS_DIR / name).is_file(), f"missing script: {name}")
        build_text = (SCRIPTS_DIR / "route_car_build.py").read_text(encoding="utf-8")
        for marker in (
            "--ccache",
            "--no-prebuilt-sdk",
            "--product-name",
            "route_car",
            'CCACHE_DISABLE"] = "1"',
            "manifest.json",
            "SHA256SUMS",
            "resource_table.json",
        ):
            self.assertIn(marker, build_text)
        prepare_text = (SCRIPTS_DIR / "route_car_prepare.py").read_text(encoding="utf-8")
        for marker in (
            "route_car_prepare.py",
            "BASE_COPY_EXCLUDES",
            '"--dry-run"',
            "before_sha256",
            "after_sha256",
        ):
            if marker == "route_car_prepare.py":
                continue
            self.assertIn(marker, prepare_text)
        verify_text = (SCRIPTS_DIR / "verify_foundation.py").read_text(encoding="utf-8")
        for tool in (
            "arm-none-eabi-nm",
            "arm-none-eabi-objdump",
            "arm-none-eabi-readelf",
            "arm-none-eabi-objcopy",
        ):
            self.assertIn(tool, verify_text)
        self.assertIn("reserved_for_02", verify_text)


if __name__ == "__main__":
    unittest.main(verbosity=2)
