#!/usr/bin/env python3
"""Integration tests for prepare_workspace.sh using a small temporary fixture.

Run in WSL Ubuntu (requires bash/rsync/patch/python3 and the course attachment):
  cd /mnt/e/project_jetsonSmartCar/project
  python3 tests/build/test_prepare_workspace.py -v
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PROJECT_ROOT = Path(__file__).resolve().parents[2]
REPO_ROOT = PROJECT_ROOT.parent
PACKAGE = REPO_ROOT / "exp_2/task2/附件"
COURSE_PRODUCT = PACKAGE / "vendor/hihope/HIHOPE-HH-SLHSP104"
COURSE_LITEOS = PACKAGE / "device/soc/artery/at32f4xx/liteos_m"
PREPARE = PROJECT_ROOT / "firmware/scripts/prepare_workspace.sh"
PRODUCT_DIR = PROJECT_ROOT / "firmware/product/route_car"
PATCH_DIR = PROJECT_ROOT / "firmware/patches"
SCRIPTS_DIR = PROJECT_ROOT / "firmware/scripts"
if str(SCRIPTS_DIR) not in sys.path:
    sys.path.insert(0, str(SCRIPTS_DIR))

PRISTINE_HASHES = {
    "device/soc/artery/at32f4xx/liteos_m/include/target_config.h": "a4e5e193bf2cad8b10ba3a8194c268c9b6300253db43d7b1e1709b467408ad0c",
    "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h": "554e660c67870700c5ea9a9a482627c1f3b1f5329610ee65dacdafae9f2ac5d5",
    "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c": "c7af40edeb6fab73817799040a5e8749f6a9d784401c708d0965d5a888e0b948",
    "device/soc/artery/at32f4xx/liteos_m/src/main/main.c": "f51395d6ad8a9acb9d5ba268a00256981db3bf7d792d88232631c3d2c2253394",
}


def sha256_file(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def tree_content_hash(root: Path, exclude_top: set[str] | None = None) -> str:
    digest = hashlib.sha256()
    exclude_top = exclude_top or set()
    for path in sorted(
        (p for p in root.rglob("*") if p.is_file()),
        key=lambda p: p.relative_to(root).as_posix(),
    ):
        rel = path.relative_to(root)
        if rel.parts and rel.parts[0] in exclude_top:
            continue
        digest.update(rel.as_posix().encode())
        digest.update(b"\0")
        digest.update(path.read_bytes())
        digest.update(b"\0")
    return digest.hexdigest()


def make_package_fixture(dest: Path) -> Path:
    """Copy the real course product plus the BSP files touched by patches."""
    vendor_product = dest / "vendor/hihope/HIHOPE-HH-SLHSP104"
    shutil.copytree(COURSE_PRODUCT, vendor_product)
    liteos_dest = dest / "device/soc/artery/at32f4xx/liteos_m"
    files = [
        "BUILD.gn",
        "system/dprintf.c",
        "include/target_config.h",
        "include/at32f403a_407_board.h",
        "src/at32f403a_407_board.c",
        "src/main/main.c",
        "startup/AT32F403AxC_FLASH.ld",
    ]
    for relative in files:
        source = COURSE_LITEOS / relative
        target = liteos_dest / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    return dest


def make_source_fixture(source: Path) -> None:
    (source / "build/config").mkdir(parents=True)
    (source / "build/lite").mkdir(parents=True)
    (source / "base").mkdir(parents=True)
    (source / "build.py").write_text("# fixture build.py\n", encoding="utf-8")
    (source / "build/config/BUILDCONFIG.gn").write_text(
        "# fixture build config\n", encoding="utf-8"
    )
    (source / "build/version.gni").write_text(
        'declare_args() {\n'
        '  sdk_version = "4.1.7.5"\n'
        '  api_version = "11"\n'
        '  release_type = "Release"\n'
        '  platform_version = "4.0.0"\n'
        '}\n',
        encoding="utf-8",
    )
    (source / "base/keep.txt").write_text("base source file\n", encoding="utf-8")
    # Directories that must be excluded from a fresh base copy.
    for rel, content in (
        ("out/old.bin", "out-old\n"),
        (".repo/manifest.xml", "<manifest/>\n"),
        (".git/config", "[core]\n"),
        ("vendor/old/README.md", "old vendor\n"),
        ("device/old/README.md", "old device\n"),
    ):
        path = source / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8")


def make_overlay_fixture(overlay: Path) -> None:
    (overlay / "platform").mkdir(parents=True)
    (overlay / "serial").mkdir(parents=True)
    (overlay / "app").mkdir(parents=True)
    (overlay / "BUILD.gn").write_text(
        'static_library("route_car_app") {\n'
        '  sources = [ "app/route_car_main.c", "serial/uart1_port.c" ]\n'
        '}\n',
        encoding="utf-8",
    )
    (overlay / "route_car_resources.h").write_text(
        "#ifndef ROUTE_CAR_RESOURCES_H\n"
        "#define ROUTE_CAR_RESOURCES_H\n"
        "#define ROUTE_CAR_RX_RING_BYTES 1024\n"
        "#endif\n",
        encoding="utf-8",
    )
    (overlay / "app/route_car_main.c").write_text(
        "/* fixture route car entry */\n", encoding="utf-8"
    )
    (overlay / "serial/uart1_port.c").write_text(
        "/* fixture USART1 PA9/PA10 115200 USART1_IRQHandler */\n",
        encoding="utf-8",
    )
    (overlay / "serial/uart1_port.h").write_text(
        "void route_uart_board_init(unsigned baudrate);\n"
        "void route_uart_putchar(int ch);\n",
        encoding="utf-8",
    )


def copy_patches(dest: Path) -> Path:
    dest.mkdir(parents=True, exist_ok=True)
    for patch in sorted(PATCH_DIR.glob("*.patch")):
        shutil.copy2(patch, dest / patch.name)
    return dest


def make_patch_for_file(target_rel: str, insert_line: str, tmp: Path) -> bytes:
    tmp.mkdir(parents=True, exist_ok=True)
    source = COURSE_LITEOS / target_rel.removeprefix(
        "device/soc/artery/at32f4xx/liteos_m/"
    )
    old = source.read_bytes()
    newline = b"\r\n" if b"\r\n" in old else b"\n"
    lines = old.splitlines(keepends=True)
    new = lines[0] + insert_line.encode() + newline + b"".join(lines[1:])
    old_path = tmp / "old.bin"
    new_path = tmp / "new.bin"
    old_path.write_bytes(old)
    new_path.write_bytes(new)
    completed = subprocess.run(
        [
            "diff",
            "-u",
            "--label",
            "a/" + target_rel,
            "--label",
            "b/" + target_rel,
            str(old_path),
            str(new_path),
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        check=False,
    )
    if completed.returncode != 1:
        raise RuntimeError(completed.stderr.decode("utf-8", "replace"))
    return completed.stdout


def run_prepare(
    *,
    root: Path,
    source: Path,
    package: Path,
    overlay: Path,
    patches: Path,
    product: Path = PRODUCT_DIR,
    extra_env: dict[str, str] | None = None,
) -> subprocess.CompletedProcess:
    env = os.environ.copy()
    env.update(
        {
            "ROOT": str(root),
            "OHOS_SRC": str(source),
            "PKG": str(package),
            "PRODUCT_DIR": str(product),
            "SRC_OVERLAY": str(overlay),
            "PATCH_DIR": str(patches),
            "PYTHON": sys.executable,
        }
    )
    if extra_env:
        env.update(extra_env)
    return subprocess.run(
        ["bash", str(PREPARE)],
        cwd=str(PROJECT_ROOT),
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        check=False,
    )


@unittest.skipUnless(
    sys.platform.startswith("linux")
    and shutil.which("bash")
    and shutil.which("rsync")
    and shutil.which("patch"),
    "prepare_workspace integration tests run in WSL/Ubuntu with bash, rsync and patch",
)
class PrepareWorkspaceTest(unittest.TestCase):
    maxDiff = None

    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="route-car-prepare-test-")
        self.tmp = Path(self._tmp.name)
        if not COURSE_LITEOS.is_dir() or not COURSE_PRODUCT.is_dir():
            self.skipTest("course attachment not found")
        self.package = make_package_fixture(self.tmp / "pkg")
        self.source = self.tmp / "ohos"
        make_source_fixture(self.source)
        self.overlay = self.tmp / "overlay"
        make_overlay_fixture(self.overlay)
        self.patches = copy_patches(self.tmp / "patches")

    def tearDown(self) -> None:
        self._tmp.cleanup()

    def test_rejects_path_intersections_protected_dirs_and_unmarked_root(self) -> None:
        source = self.tmp / "src-case"
        make_source_fixture(source)
        cases = {
            "root_equals_source": source,
            "root_inside_source": source / "workspace",
            "source_inside_root": self.tmp,
        }
        for name, root in cases.items():
            result = run_prepare(
                root=root,
                source=source,
                package=self.package,
                overlay=self.overlay,
                patches=self.patches,
            )
            self.assertNotEqual(result.returncode, 0, f"{name} should fail")
            self.assertIn("ERROR", result.stdout, name)
            # Nothing may be written inside the source tree.
            self.assertFalse((source / "workspace").exists(), name)

        for label, root in (
            ("repo", REPO_ROOT),
            ("project", PROJECT_ROOT),
            ("inside_project", PROJECT_ROOT / "firmware/product/route_car"),
            ("package", self.package),
        ):
            result = run_prepare(
                root=root,
                source=self.source,
                package=self.package,
                overlay=self.overlay,
                patches=self.patches,
            )
            self.assertNotEqual(result.returncode, 0, f"{label} root should fail")
            self.assertIn("ERROR", result.stdout, label)

        # ROOT that is an ancestor of the course package or source is rejected.
        ancestor_pkg = self.tmp / "ancestor-pkg"
        make_package_fixture(ancestor_pkg / "pkg")
        result = run_prepare(
            root=ancestor_pkg,
            source=source,
            package=ancestor_pkg / "pkg",
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("ERROR", result.stdout)

        # Unmarked non-empty root must be refused and left untouched.
        root = self.tmp / "unmarked"
        root.mkdir()
        sentinel = root / "user-notes.txt"
        sentinel.write_text("do not delete\n", encoding="utf-8")
        result = run_prepare(
            root=root,
            source=source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("unmarked non-empty ROOT", result.stdout)
        self.assertEqual(sentinel.read_text(encoding="utf-8"), "do not delete\n")
        self.assertFalse((root / ".route_car_workspace.json").exists())

    def test_fresh_prepare_install_layout_patches_and_source_preservation(self) -> None:
        root = self.tmp / "root-fresh"
        source_before = tree_content_hash(self.source)
        package_before = tree_content_hash(self.package)
        result = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        self.assertIn("PREPARE_OK=", result.stdout)
        # Base copy retains source files and excludes the five top-level dirs.
        self.assertTrue((root / "build.py").is_file())
        self.assertTrue((root / "base/keep.txt").is_file())
        for excluded in ("out", ".repo", ".git"):
            self.assertFalse((root / excluded).exists(), excluded)
        self.assertFalse((root / "vendor/old").exists())
        self.assertFalse((root / "device/old").exists())
        # Original course product stays intact; route_car product layout present.
        self.assertTrue((root / "vendor/hihope/HIHOPE-HH-SLHSP104/config.json").is_file())
        self.assertEqual(
            tree_content_hash(root / "vendor/hihope/HIHOPE-HH-SLHSP104"),
            tree_content_hash(self.package / "vendor/hihope/HIHOPE-HH-SLHSP104"),
        )
        for rel in (
            "BUILD.gn",
            "config.json",
            "ohos.build",
            "kernel_configs/debug.config",
            "hals/utils/sys_param/BUILD.gn",
            "hals/utils/sys_param/hal_sys_param.c",
            "hals/utils/sys_param/vendor.para",
            "hals/utils/token/BUILD.gn",
            "hals/utils/token/hal_token.c",
            "demo/route_car/BUILD.gn",
            "demo/route_car/serial/uart1_port.c",
        ):
            self.assertTrue((root / "vendor/hihope/route_car" / rel).is_file(), rel)
        self.assertFalse((root / "vendor/hihope/route_car/demo/led_demo").exists())
        self.assertFalse((root / "vendor/hihope/route_car/demo/BUILD.gn").exists())

        config = json.loads(
            (root / "vendor/hihope/route_car/config.json").read_text(encoding="utf-8")
        )
        self.assertEqual(config["product_name"], "route_car")
        self.assertEqual(config["board"], "slhsp104")
        self.assertEqual(config["kernel_type"], "liteos_m")
        self.assertEqual(
            config["product_adapter_dir"], "//vendor/hihope/route_car/hals"
        )
        ohos_build = json.loads(
            (root / "vendor/hihope/route_car/ohos.build").read_text(encoding="utf-8")
        )
        self.assertEqual(ohos_build["subsystem"], "product_route_car")

        # Patched files: heap linker macro, wrapper delegates, main ordering.
        target_config = (
            root
            / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
        ).read_bytes()
        self.assertIn(b"__heap_end", target_config)
        self.assertIn(b"__heap_start", target_config)
        self.assertNotIn(b"200*1024", target_config)
        board_c_raw = (
            root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
        ).read_text(encoding="utf-8", errors="replace")
        import re as _re

        board_c = _re.sub(r"/\*.*?\*/", " ", board_c_raw, flags=_re.S)
        self.assertIn("route_uart_board_init", board_c)
        self.assertIn("route_uart_putchar", board_c)
        self.assertNotIn("USART2_IRQHandler", board_c)
        self.assertNotIn("DMA_CH_RX", board_c)
        main_c = (
            root / "device/soc/artery/at32f4xx/liteos_m/src/main/main.c"
        ).read_text(encoding="utf-8", errors="replace")
        self.assertLess(
            main_c.index("uart_print_init(115200);"),
            main_c.index("LOS_KernelInit()"),
        )
        self.assertIn("[route_car] boot", main_c)

        marker = json.loads(
            (root / ".route_car_workspace.json").read_text(encoding="utf-8")
        )
        self.assertEqual(marker["product"], "route_car")
        self.assertEqual(marker["status"], "prepared")
        report = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        self.assertEqual(report["status"], "prepared")
        self.assertEqual(report["copy"]["mode"], "fresh")
        self.assertFalse(report["copy"]["delete_user_files"])
        self.assertEqual([p["order"] for p in report["patches"]], [1, 2, 3])
        self.assertEqual(
            [p["file"] for p in report["patches"]],
            ["0001-heap-from-linker.patch", "0002-usart1-bidirectional.patch", "0003-calibration-flash-reservation.patch"],
        )
        for patch in report["patches"]:
            for target in patch["targets"]:
                self.assertNotEqual(target["before_sha256"], target["after_sha256"])
                if target["path"] in PRISTINE_HASHES:
                    self.assertEqual(
                        target["before_sha256"], PRISTINE_HASHES[target["path"]]
                    )
        self.assertEqual(
            sorted(report["layout"]["product_files"]),
            [
                "BUILD.gn",
                "config.json",
                "hals/utils/sys_param/BUILD.gn",
                "hals/utils/sys_param/hal_sys_param.c",
                "hals/utils/sys_param/vendor.para",
                "hals/utils/token/BUILD.gn",
                "hals/utils/token/hal_token.c",
                "kernel_configs/debug.config",
                "ohos.build",
                "provenance.json",
            ],
        )
        self.assertIn("BUILD.gn", report["layout"]["overlay_files"])
        self.assertIn(
            "vendor/hihope/route_car/demo/route_car/BUILD.gn",
            [f["path"] for f in report["layout"]["installed_files"]],
        )
        self.assertEqual(len(report["inputs"]["input_tree_sha256"]), 64)
        self.assertEqual(report["inputs"]["base_source_manifest"]["file_count"], 4)
        for patch in report["patches"]:
            raw_patch = (self.patches / patch["file"]).read_bytes()
            lf_patch = raw_patch.replace(b"\r\n", b"\n")
            self.assertEqual(patch["sha256"], hashlib.sha256(raw_patch).hexdigest())
            self.assertEqual(
                patch["applied_lf_sha256"], hashlib.sha256(lf_patch).hexdigest()
            )
            for target in patch["targets"]:
                self.assertIn("normalized_sha256", target)
                self.assertIsNotNone(target["normalized_sha256"])
                if target["path"] in PRISTINE_HASHES:
                    # Course BSP files are CRLF; prepare normalizes them to LF.
                    self.assertNotEqual(target["before_sha256"], target["normalized_sha256"])
        self.assertTrue(report["source_preserved"]["unchanged"])
        self.assertEqual(report["source_preserved"]["before_sha256"], report["source_preserved"]["after_sha256"])
        self.assertEqual(report["upstream_source"]["upstream_config_ohos_version"], "OpenHarmony 3.2")
        self.assertEqual(report["upstream_source"]["upstream_vendor_para_software_version"], "OpenHarmony 4.1 Release")
        self.assertEqual(report["upstream_source"]["ohos_tree"]["version_gni_values"]["sdk_version"], "4.1.7.5")
        self.assertTrue(report["layout"]["checks"]["bsp_main_uart_before_kernel"])
        self.assertEqual(tree_content_hash(self.source), source_before)
        self.assertEqual(tree_content_hash(self.package), package_before)

    def test_rerun_is_idempotent_preserves_user_files_and_restores_patches(self) -> None:
        root = self.tmp / "root-idempotent"
        first = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(first.returncode, 0, first.stdout)
        report1 = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        user_file = root / "user-keep.txt"
        user_file.write_text("kept across prepare reruns\n", encoding="utf-8")
        # Simulate drift in a patched course file; rerun must restore from package.
        board = root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
        board.write_text("drifted\n", encoding="utf-8")
        # Simulate stale managed overlay file removal only when tracked; unknown user file stays.
        overlay_user = root / "vendor/hihope/route_car/demo/route_car/user-note.txt"
        overlay_user.write_text("user file in demo dir\n", encoding="utf-8")

        second = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(second.returncode, 0, second.stdout)
        report2 = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        self.assertEqual(report2["copy"]["mode"], "reuse")
        self.assertEqual(
            [(p["file"], p["sha256"]) for p in report1["patches"]],
            [(p["file"], p["sha256"]) for p in report2["patches"]],
        )
        self.assertEqual(
            [
                [
                    (t["path"], t["before_sha256"], t["normalized_sha256"], t["after_sha256"])
                    for t in p["targets"]
                ]
                for p in report1["patches"]
            ],
            [
                [
                    (t["path"], t["before_sha256"], t["normalized_sha256"], t["after_sha256"])
                    for t in p["targets"]
                ]
                for p in report2["patches"]
            ],
        )
        self.assertEqual(report2["inputs"]["input_tree_sha256"], report1["inputs"]["input_tree_sha256"])
        self.assertTrue(user_file.is_file())
        self.assertEqual(user_file.read_text(encoding="utf-8"), "kept across prepare reruns\n")
        self.assertTrue(overlay_user.is_file())
        self.assertIn("route_uart_board_init", board.read_text(encoding="utf-8", errors="replace"))
        marker = json.loads(
            (root / ".route_car_workspace.json").read_text(encoding="utf-8")
        )
        self.assertEqual(marker["status"], "prepared")
        self.assertEqual(marker["patch_count"], 3)

    def test_patch_mismatch_fails_and_marked_root_recovers(self) -> None:
        root = self.tmp / "root-mismatch"
        bad_patches = copy_patches(self.tmp / "bad-patches")
        serial_patch = bad_patches / "0002-usart1-bidirectional.patch"
        data = serial_patch.read_bytes()
        self.assertIn(b"uart_print_init(115200);", data)
        serial_patch.write_bytes(data.replace(b"uart_print_init(115200);", b"uart_print_init(999999);", 1))
        failed = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=bad_patches,
        )
        self.assertNotEqual(failed.returncode, 0)
        self.assertIn("patch dry-run failed", failed.stdout)
        self.assertIn("0002-usart1-bidirectional.patch", failed.stdout)
        marker = json.loads(
            (root / ".route_car_workspace.json").read_text(encoding="utf-8")
        )
        self.assertNotEqual(marker["status"], "prepared")
        # Marked root can recover once the patch set is valid again.
        recovered = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(recovered.returncode, 0, recovered.stdout)
        report = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        self.assertEqual(report["status"], "prepared")
        self.assertEqual([p["file"] for p in report["patches"]], ["0001-heap-from-linker.patch", "0002-usart1-bidirectional.patch", "0003-calibration-flash-reservation.patch"])

    def test_new_and_old_patch_sets_are_verifiable(self) -> None:
        root = self.tmp / "root-patchsets"
        target_rel = "device/soc/artery/at32f4xx/liteos_m/startup/AT32F403AxC_FLASH.ld"
        new_patches = copy_patches(self.tmp / "patches-new")
        patch3 = make_patch_for_file(
            target_rel,
            "/* route_car test patch 0003 marker */",
            self.tmp / "patch3work",
        )
        (new_patches / "0004-test-new-patch.patch").write_bytes(patch3)
        result_new = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=new_patches,
        )
        self.assertEqual(result_new.returncode, 0, result_new.stdout)
        report_new = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        self.assertEqual(
            [p["file"] for p in report_new["patches"]],
            [
                "0001-heap-from-linker.patch",
                "0002-usart1-bidirectional.patch",
                "0003-calibration-flash-reservation.patch",
                "0004-test-new-patch.patch",
            ],
        )
        patch3_record = report_new["patches"][3]
        self.assertEqual(patch3_record["order"], 4)
        self.assertEqual(patch3_record["targets"][0]["path"], target_rel)
        self.assertTrue(patch3_record["targets"][0]["changed"])
        ld_path = root / target_rel
        self.assertIn(b"route_car test patch 0003 marker", ld_path.read_bytes())

        # Rerun with the baseline patch set: restore each touched course file.
        result_old = run_prepare(
            root=root,
            source=self.source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(result_old.returncode, 0, result_old.stdout)
        report_old = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        self.assertEqual(
            [p["file"] for p in report_old["patches"]],
            ["0001-heap-from-linker.patch", "0002-usart1-bidirectional.patch", "0003-calibration-flash-reservation.patch"],
        )
        self.assertNotIn(b"route_car test patch 0003 marker", ld_path.read_bytes())
        # The old patch set (including parent's current 0001 linker changes)
        # must be applied cleanly; the recorded after hash must match the tree.
        old_ld_records = [
            target
            for patch in report_old["patches"]
            for target in patch["targets"]
            if target["path"] == target_rel
        ]
        self.assertEqual(len(old_ld_records), 2)
        self.assertTrue(old_ld_records[0]["changed"])
        self.assertEqual(
            sha256_file(ld_path), old_ld_records[-1]["after_sha256"]
        )
        self.assertEqual(report_old["copy"]["mode"], "reuse")

    def test_dangling_symlink_digest_does_not_follow_link(self) -> None:
        import route_car_common as common

        tree_a = self.tmp / "symlink-tree-a"
        tree_b = self.tmp / "symlink-tree-b"
        external = self.tmp / "external-target.txt"
        external.write_text("external payload A\n", encoding="utf-8")
        for tree, target in (
            (tree_a, "/definitely/missing/node/bin/node"),
            (tree_b, "/another/missing/node/bin/node"),
        ):
            (tree / "prebuilts/build-tools/common/nodejs").mkdir(parents=True)
            (tree / "regular.txt").write_text("same regular file\n", encoding="utf-8")
            os.symlink(
                target,
                tree / "prebuilts/build-tools/common/nodejs/current",
            )
        # Dangling symlinks must not raise FileNotFoundError in either mode.
        content_a = common.tree_digest(tree_a)
        metadata_a = common.tree_digest(tree_a, metadata_only=True)
        content_b = common.tree_digest(tree_b)
        metadata_b = common.tree_digest(tree_b, metadata_only=True)
        self.assertEqual(content_a["file_count"], 2)
        self.assertEqual(metadata_a["file_count"], 2)
        # Different symlink target strings must change the digest.
        self.assertNotEqual(content_a["sha256"], content_b["sha256"])
        self.assertNotEqual(metadata_a["sha256"], metadata_b["sha256"])

        # A symlink pointing outside the tree must hash the link target string,
        # not follow the link to the external file's contents.
        linked = self.tmp / "linked-tree"
        (linked / "links").mkdir(parents=True)
        os.symlink("../../external-target.txt", linked / "links" / "current")
        before_content = common.tree_digest(linked)["sha256"]
        before_metadata = common.tree_digest(linked, metadata_only=True)["sha256"]
        external.write_text("external payload B changed\n", encoding="utf-8")
        self.assertEqual(common.tree_digest(linked)["sha256"], before_content)
        self.assertEqual(
            common.tree_digest(linked, metadata_only=True)["sha256"],
            before_metadata,
        )

        # Symlink target string is part of the digest: a different target
        # string changes the digest even with identical external content.
        linked_other = self.tmp / "linked-tree-other"
        (linked_other / "links").mkdir(parents=True)
        os.symlink("../../external-target.txt", linked_other / "links" / "current")
        self.assertEqual(common.tree_digest(linked_other)["sha256"], before_content)
        (linked_other / "links" / "current").unlink()
        os.symlink("../../different-target.txt", linked_other / "links" / "current")
        self.assertNotEqual(common.tree_digest(linked_other)["sha256"], before_content)

    def test_prepare_succeeds_with_dangling_symlink_in_base_tree(self) -> None:
        source = self.tmp / "ohos-with-symlink"
        make_source_fixture(source)
        link = source / "prebuilts/build-tools/common/nodejs/current"
        link.parent.mkdir(parents=True)
        target_string = "/opt/missing/ohos-node/bin/node"
        os.symlink(target_string, link)
        root = self.tmp / "root-symlink"
        result = run_prepare(
            root=root,
            source=source,
            package=self.package,
            overlay=self.overlay,
            patches=self.patches,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        copied_link = root / "prebuilts/build-tools/common/nodejs/current"
        self.assertTrue(copied_link.is_symlink(), "dangling symlink should be copied")
        self.assertEqual(os.readlink(copied_link), target_string)
        report = json.loads(
            (root / ".route_car_prepare.json").read_text(encoding="utf-8")
        )
        # 4 regular fixture files + 1 symlink entry.
        self.assertEqual(report["inputs"]["base_source_manifest"]["file_count"], 5)
        self.assertTrue(report["source_preserved"]["unchanged"])
        self.assertEqual(
            report["source_preserved"]["before_sha256"],
            report["source_preserved"]["after_sha256"],
        )

    def test_lf_patch_on_crlf_target_normalizes_and_records_hashes(self) -> None:
        import route_car_prepare as prepare

        rel = "device/soc/artery/at32f4xx/liteos_m/src/crlf_target.c"
        crlf_target = b"line one\r\nline two\r\nline three\r\n"
        lf_target = crlf_target.replace(b"\r\n", b"\n")
        expected_after = b"line one\nline two route_car\nline three\n"
        lf_patch = (
            ("--- a/" + rel + "\n")
            + ("+++ b/" + rel + "\n")
            + "@@ -1,3 +1,3 @@\n"
            + " line one\n"
            + "-line two\n"
            + "+line two route_car\n"
            + " line three\n"
        ).encode("ascii")
        expected_before = hashlib.sha256(crlf_target).hexdigest()
        expected_normalized = hashlib.sha256(lf_target).hexdigest()
        expected_after_sha = hashlib.sha256(expected_after).hexdigest()
        self.assertNotEqual(expected_before, expected_normalized)

        # Case 1: pure LF patch applied to a CRLF target.
        root = self.tmp / "lf-patch-root"
        target_path = root / rel
        target_path.parent.mkdir(parents=True)
        target_path.write_bytes(crlf_target)
        patch_path = self.tmp / "0001-lf-crlf.patch"
        patch_path.write_bytes(lf_patch)
        logs: list[str] = []
        records = prepare.apply_patches(root, [patch_path], logs.append)
        self.assertEqual(len(records), 1)
        record = records[0]
        self.assertEqual(record["sha256"], hashlib.sha256(lf_patch).hexdigest())
        self.assertEqual(
            record["applied_lf_sha256"], hashlib.sha256(lf_patch).hexdigest()
        )
        target_record = record["targets"][0]
        self.assertEqual(target_record["path"], rel)
        self.assertEqual(target_record["before_sha256"], expected_before)
        self.assertEqual(target_record["normalized_sha256"], expected_normalized)
        self.assertEqual(target_record["after_sha256"], expected_after_sha)
        self.assertTrue(target_record["changed"])
        self.assertEqual(target_path.read_bytes(), expected_after)
        self.assertNotIn(b"\r", target_path.read_bytes())

        # Case 2: CRLF patch is also normalized to LF before dry-run/apply and
        # records both the original and normalized patch hashes.
        root_crlf_patch = self.tmp / "crlf-patch-root"
        target_crlf_patch = root_crlf_patch / rel
        target_crlf_patch.parent.mkdir(parents=True)
        target_crlf_patch.write_bytes(crlf_target)
        crlf_patch = lf_patch.replace(b"\n", b"\r\n")
        crlf_patch_path = self.tmp / "0001-crlf.patch"
        crlf_patch_path.write_bytes(crlf_patch)
        records2 = prepare.apply_patches(
            root_crlf_patch, [crlf_patch_path], lambda message: None
        )
        self.assertEqual(len(records2), 1)
        record2 = records2[0]
        self.assertEqual(record2["sha256"], hashlib.sha256(crlf_patch).hexdigest())
        self.assertEqual(
            record2["applied_lf_sha256"], hashlib.sha256(lf_patch).hexdigest()
        )
        self.assertNotEqual(record2["sha256"], record2["applied_lf_sha256"])
        target2 = record2["targets"][0]
        self.assertEqual(target2["before_sha256"], expected_before)
        self.assertEqual(target2["normalized_sha256"], expected_normalized)
        self.assertEqual(target2["after_sha256"], expected_after_sha)
        self.assertEqual(target_crlf_patch.read_bytes(), expected_after)
        self.assertNotIn(b"\r", target_crlf_patch.read_bytes())

    def test_missing_src_overlay_is_rejected(self) -> None:
        result = run_prepare(
            root=self.tmp / "root-no-overlay",
            source=self.source,
            package=self.package,
            overlay=self.tmp / "does-not-exist",
            patches=self.patches,
        )
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("source overlay directory not found", result.stdout)
        self.assertFalse((self.tmp / "root-no-overlay").exists())


if __name__ == "__main__":
    unittest.main(verbosity=2)
