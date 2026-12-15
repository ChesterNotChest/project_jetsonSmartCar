#!/usr/bin/env python3
"""Prepare the isolated route_car OpenHarmony workspace.

Default behaviour (see firmware/scripts/README.md):
  ROOT=~/ohos-route-car  OHOS_SRC=~/ohos
  - fresh tree: rsync base source excluding /out /repo /.git /vendor /device
  - re-run: only allowed on a marked workspace, never deletes user files
  - installs course vendor/device from exp_2/task2/附件
  - installs firmware/product/route_car as vendor/hihope/route_car/
  - overlays firmware/src onto vendor/hihope/route_car/demo/route_car/
  - applies firmware/patches/NNNN-*.patch in order after dry-run validation
  - records input hashes, patch before/after file hashes, layout and tools
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import sys
import traceback
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))

import route_car_common as common  # noqa: E402

PRODUCT = common.PRODUCT
PROJECT_ROOT = common.PROJECT_ROOT
REPO_ROOT = common.REPO_ROOT


class PrepareError(RuntimeError):
    def __init__(self, code: int, message: str):
        super().__init__(message)
        self.code = code


class Logger:
    def __init__(self) -> None:
        self.lines: list[str] = []

    def __call__(self, message: str = "") -> None:
        print(message)
        self.lines.append(message)

    def write(self, path: Path) -> None:
        try:
            if not common.is_same_or_ancestor(path.parent, path):
                return
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("\n".join(self.lines) + "\n", encoding="utf-8")
        except OSError:
            pass


def repo_path(path: Path) -> str:
    try:
        return path.relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return str(path)


def validate_paths(
    root: Path,
    source: Path,
    package: Path,
    product: Path,
    overlay: Path,
    patch_dir: Path,
) -> None:
    # Bidirectional intersection between ROOT and source/base tree.
    if common.paths_intersect(root, source):
        raise PrepareError(
            5,
            f"ROOT and SRC intersect (must be separate trees): ROOT={root} SRC={source}",
        )
    # ROOT must never be, contain, or sit inside the repository/course package
    # or the project directory.
    for label, protected in (
        ("repository", REPO_ROOT),
        ("project", PROJECT_ROOT),
        ("course package", package),
        ("course package vendor", package / "vendor"),
        ("course package device", package / "device"),
    ):
        if common.is_same_or_ancestor(root, protected):
            raise PrepareError(
                5,
                f"ROOT must not be or contain the {label} directory: "
                f"ROOT={root} {label}={protected}",
            )
        if common.is_same_or_ancestor(protected, root):
            raise PrepareError(
                5,
                f"ROOT must not be inside the {label} directory: "
                f"ROOT={root} {label}={protected}",
            )
    try:
        relative_home = root.relative_to(Path.home())
    except ValueError:
        relative_home = None
    if root == Path("/") or root == Path.home():
        raise PrepareError(5, f"refusing unsafe ROOT directory: {root}")
    if relative_home is not None and len(relative_home.parts) == 0:
        raise PrepareError(5, f"refusing home directory as ROOT: {root}")
    for label, path in (("SRC", source), ("PRODUCT_DIR", product), ("SRC_OVERLAY", overlay), ("PATCH_DIR", patch_dir)):
        if common.is_same_or_ancestor(path, root) and label != "SRC":
            raise PrepareError(
                5,
                f"ROOT must not be inside {label}: ROOT={root} {label}={path}",
            )


def check_inputs(
    source: Path,
    package: Path,
    product: Path,
    overlay: Path,
    patch_dir: Path,
) -> list[Path]:
    if not source.is_dir():
        raise PrepareError(2, f"OpenHarmony source tree not found: {source}")
    if not (source / "build/config/BUILDCONFIG.gn").is_file() or not (
        source / "build.py"
    ).is_file():
        raise PrepareError(
            2,
            f"SRC does not look like an OpenHarmony 4.1 source tree "
            f"(missing build.py or build/config/BUILDCONFIG.gn): {source}",
        )
    if not (package / "vendor").is_dir() or not (package / "device").is_dir():
        raise PrepareError(
            3, f"course package vendor/device not found: {package}"
        )
    required_product = [
        "BUILD.gn",
        "config.json",
        "ohos.build",
        "kernel_configs/debug.config",
        "hals/utils/sys_param/BUILD.gn",
        "hals/utils/sys_param/hal_sys_param.c",
        "hals/utils/sys_param/vendor.para",
        "hals/utils/token/BUILD.gn",
        "hals/utils/token/hal_token.c",
    ]
    missing = [rel for rel in required_product if not (product / rel).is_file()]
    if missing:
        raise PrepareError(
            4,
            f"product layout incomplete in {product}: missing {missing}",
        )
    if (product / "demo").exists():
        raise PrepareError(
            4,
            f"product source must not contain course demo directory: {product / 'demo'}",
        )
    if not overlay.is_dir():
        raise PrepareError(4, f"source overlay directory not found: {overlay}")
    if not (overlay / "BUILD.gn").is_file():
        raise PrepareError(
            4,
            f"source overlay is missing BUILD.gn (route_car_app): {overlay}",
        )
    try:
        patches = common.list_patch_files(patch_dir)
    except (FileNotFoundError, ValueError) as exc:
        raise PrepareError(4, str(exc)) from exc
    for patch in patches:
        data = patch.read_bytes()
        try:
            targets = common.parse_patch_targets(data)
        except Exception as exc:  # pragma: no cover - defensive
            raise PrepareError(7, f"cannot parse patch {patch.name}: {exc}") from exc
        if not targets:
            raise PrepareError(7, f"patch has no target paths: {patch.name}")
        for rel in targets:
            try:
                common.validate_patch_relpath(rel)
            except ValueError as exc:
                raise PrepareError(7, f"{patch.name}: {exc}") from exc
    return patches


def check_root(
    root: Path, source: Path, marker_path: Path
) -> tuple[bool, dict[str, Any] | None]:
    if root.exists() and not root.is_dir():
        raise PrepareError(5, f"ROOT exists and is not a directory: {root}")
    marker: dict[str, Any] | None = None
    if marker_path.is_file():
        try:
            marker = common.read_json(marker_path)
        except (OSError, ValueError) as exc:
            raise PrepareError(
                6, f"workspace marker unreadable/corrupt: {marker_path}: {exc}"
            ) from exc
        if (
            not isinstance(marker, dict)
            or marker.get("product") != PRODUCT
            or marker.get("managed_by") != "route_car prepare_workspace"
        ):
            raise PrepareError(
                6, f"workspace marker does not belong to route_car: {marker_path}"
            )
        previous_source = marker.get("source")
        if previous_source and Path(previous_source).resolve(strict=False) != source:
            raise PrepareError(
                6,
                "marked workspace was created from a different SRC "
                f"(marker={previous_source}, requested={source}); "
                "use a new ROOT or set ALLOW_SOURCE_CHANGE=1",
            )
        return True, marker
    if root.exists():
        entries = list(root.iterdir())
        if entries:
            raise PrepareError(
                6,
                "refusing unmarked non-empty ROOT "
                f"(no {common.MANAGED_MARKER}): {root}",
            )
        return False, None
    return False, None


def rsync_install(source: Path, target: Path, logger: Logger, label: str) -> None:
    target.mkdir(parents=True, exist_ok=True)
    completed = common.run_command(
        ["rsync", "-a", f"{source}/", f"{target}/"]
    )
    if completed.returncode != 0:
        raise PrepareError(
            7,
            f"rsync failed installing {label}: {completed.stdout.decode('utf-8', 'replace')}",
        )
    logger(f"installed {label}: {source} -> {target}")


def rsync_base_copy(source: Path, root: Path, logger: Logger) -> None:
    root.mkdir(parents=True, exist_ok=True)
    args = ["rsync", "-a"]
    for pattern in common.BASE_COPY_EXCLUDES:
        args.append(f"--exclude={pattern}")
    args += [f"{source}/", f"{root}/"]
    completed = common.run_command(args)
    if completed.returncode != 0:
        raise PrepareError(
            7,
            f"rsync base copy failed: {completed.stdout.decode('utf-8', 'replace')}",
        )
    for excluded in ("out", ".repo", ".git"):
        if (root / excluded).exists():
            raise PrepareError(
                7,
                f"excluded path unexpectedly present in fresh workspace: {root / excluded}",
            )
    logger(
        "copied base source (excluded "
        + " ".join(common.BASE_COPY_EXCLUDES)
        + ")"
    )


def sync_managed_tree(
    source: Path,
    target: Path,
    previous_files: list[str],
    logger: Logger,
    label: str,
) -> list[str]:
    desired_files = sorted(
        path.relative_to(source).as_posix() for path in common.list_files(source)
    )
    rsync_install(source, target, logger, label)
    serialized: list[str] = []
    for rel in previous_files:
        if rel in desired_files:
            continue
        candidate = (target / rel).resolve(strict=False)
        if not common.is_same_or_ancestor(target, candidate) or candidate == target.resolve():
            continue
        if candidate.is_file() or candidate.is_symlink():
            candidate.unlink()
            logger(f"removed stale managed file: {label}/{rel}")
            serialized.append(rel)
    return desired_files


def apply_patches(
    root: Path, patches: list[Path], logger: Logger
) -> list[dict[str, Any]]:
    records: list[dict[str, Any]] = []
    for index, patch in enumerate(patches, start=1):
        original_patch = patch.read_bytes()
        data = original_patch.replace(b"\r\n", b"\n")
        targets = common.parse_patch_targets(data)
        before: dict[str, str | None] = {}
        for rel in targets:
            common.validate_patch_relpath(rel)
            target = root / rel
            if target.is_file():
                before[rel] = common.sha256_file(target)
            elif (root / rel).exists():
                raise PrepareError(7, f"patch target is not a file: {root / rel}")
            else:
                before[rel] = None
        normalized = {}
        for rel in targets:
            target = root / rel
            if target.is_file():
                raw = target.read_bytes()
                text = raw.replace(b"\r\n", b"\n")
                if text != raw:
                    target.write_bytes(text)
                normalized[rel] = common.sha256_file(target)
        dry = common.run_command(
            [
                "patch",
                "-p1",
                "--dry-run",
                "--binary",
                "--no-backup-if-mismatch",
                "--batch",
                "--forward",
                "--fuzz=0",
                "--reject-file=-",
                "-d",
                str(root),
            ],
            input_bytes=data,
        )
        if dry.returncode != 0:
            out = dry.stdout.decode("utf-8", "replace")
            raise PrepareError(
                7,
                f"patch dry-run failed for {patch.name} (exit {dry.returncode}):\n{out}",
            )
        applied = common.run_command(
            [
                "patch",
                "-p1",
                "--binary",
                "--no-backup-if-mismatch",
                "--batch",
                "--forward",
                "--fuzz=0",
                "--reject-file=-",
                "-d",
                str(root),
            ],
            input_bytes=data,
        )
        if applied.returncode != 0:
            out = applied.stdout.decode("utf-8", "replace")
            raise PrepareError(
                7,
                f"patch apply failed for {patch.name} (exit {applied.returncode}):\n{out}",
            )
        target_records: list[dict[str, Any]] = []
        for rel in targets:
            target = root / rel
            if not target.is_file():
                raise PrepareError(7, f"patch target missing after apply: {target}")
            after = common.sha256_file(target)
            target_records.append(
                {
                    "path": rel,
                    "before_sha256": before[rel],
                    "normalized_sha256": normalized.get(rel),
                    "after_sha256": after,
                    "changed": before[rel] != after,
                }
            )
        record = {
            "order": index,
            "file": patch.name,
            "sha256": common.sha256_bytes(original_patch),
            "applied_lf_sha256": common.sha256_bytes(data),
            "size": len(original_patch),
            "targets": target_records,
        }
        records.append(record)
        logger(
            f"patch {index:02d} {patch.name} applied; targets="
            + ", ".join(t["path"] for t in target_records)
        )
    return records


def strip_c_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def strip_gn_comments(text: str) -> str:
    return "\n".join(line.split("#", 1)[0] for line in text.splitlines())


def verify_layout(
    root: Path,
    package: Path,
    product: Path,
    overlay_files: list[str],
    patches: list[dict[str, Any]],
) -> dict[str, Any]:
    installed = root / "vendor/hihope/route_car"
    checks: dict[str, bool] = {}
    details: dict[str, Any] = {}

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
    ]
    missing = [rel for rel in required if not (installed / rel).is_file()]
    checks["required_files_present"] = not missing
    details["missing_files"] = missing

    config = common.read_json(installed / "config.json")
    checks["config_product_name"] = config.get("product_name") == PRODUCT
    checks["config_board"] = config.get("board") == "slhsp104"
    checks["config_kernel"] = config.get("kernel_type") == "liteos_m"
    checks["config_adapter_dir"] = (
        config.get("product_adapter_dir") == "//vendor/hihope/route_car/hals"
    )
    details["config"] = {
        "product_name": config.get("product_name"),
        "board": config.get("board"),
        "kernel_type": config.get("kernel_type"),
        "product_adapter_dir": config.get("product_adapter_dir"),
        "ohos_version": config.get("ohos_version"),
        "subsystem_count": len(config.get("subsystems", [])),
    }

    ohos_build = common.read_json(installed / "ohos.build")
    module_list = []
    for part in ohos_build.get("parts", {}).values():
        module_list += part.get("module_list", [])
    checks["ohos_build_module"] = "//vendor/hihope/route_car:route_car" in module_list
    checks["ohos_build_subsystem"] = ohos_build.get("subsystem") == "product_route_car"
    details["ohos_build"] = ohos_build

    build_gn_raw = (installed / "BUILD.gn").read_text(encoding="utf-8", errors="replace")
    build_gn = strip_gn_comments(build_gn_raw)
    checks["build_gn_wholearchive_libs"] = all(
        token in build_gn
        for token in ('"bootstrap"', '"broadcast"', '"route_car_app"', "at32f4xxx_firmware(\"route_car\")")
    )
    checks["build_gn_route_car_app_dep"] = (
        "//vendor/hihope/route_car/demo/route_car:route_car_app" in build_gn
    )
    checks["build_gn_no_course_demo"] = (
        "demo_group" not in build_gn and "led_demo" not in build_gn and "task8_" not in build_gn
    )
    checks["source_overlay_present"] = bool(overlay_files) and "BUILD.gn" in overlay_files
    checks["no_course_product_demo_installed"] = not any(
        (installed / "demo" / name).exists()
        for name in ("led_demo", "task8_delay", "task8_chassis", "task8_msgq")
    ) and not (installed / "demo/BUILD.gn").exists()

    installed_course = root / "vendor/hihope/HIHOPE-HH-SLHSP104"
    source_course = package / "vendor/hihope/HIHOPE-HH-SLHSP104"
    if source_course.is_dir() and installed_course.is_dir():
        source_hash = common.tree_digest(source_course)
        installed_hash = common.tree_digest(installed_course)
        checks["course_product_preserved"] = (
            source_hash["sha256"] == installed_hash["sha256"]
        )
        details["course_product_hash"] = installed_hash["sha256"]
        details["course_product_source_hash"] = source_hash["sha256"]
    else:
        checks["course_product_preserved"] = False

    target_lookup = {
        target["path"] for patch in patches for target in patch["targets"]
    }
    device_files = {
        "device/soc/artery/at32f4xx/liteos_m/include/target_config.h",
        "device/soc/artery/at32f4xx/liteos_m/include/at32f403a_407_board.h",
        "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c",
        "device/soc/artery/at32f4xx/liteos_m/src/main/main.c",
    }
    checks["patches_target_expected_files"] = device_files.issubset(target_lookup)
    target_config = (
        root
        / "device/soc/artery/at32f4xx/liteos_m/include/target_config.h"
    ).read_text(encoding="utf-8", errors="replace")
    checks["heap_macro_from_linker"] = (
        "__heap_end" in target_config
        and "__heap_start" in target_config
        and "200*1024" not in target_config
    )
    board_c = (
        root / "device/soc/artery/at32f4xx/liteos_m/src/at32f403a_407_board.c"
    ).read_text(encoding="utf-8", errors="replace")
    board_c_active = strip_c_comments(board_c)
    checks["bsp_console_delegates"] = (
        "route_uart_board_init" in board_c_active
        and "route_uart_putchar" in board_c_active
        and "USART2_IRQHandler" not in board_c_active
        and "DMA_CH_RX" not in board_c_active
        and "DMA_CH_TX" not in board_c_active
        and "Usart2_send" not in board_c_active
    )
    main_c = (
        root / "device/soc/artery/at32f4xx/liteos_m/src/main/main.c"
    ).read_text(encoding="utf-8", errors="replace")
    uart_pos = main_c.find("uart_print_init(")
    kernel_pos = main_c.find("LOS_KernelInit(")
    checks["bsp_main_uart_before_kernel"] = 0 <= uart_pos < kernel_pos

    if not all(checks.values()):
        failed = [name for name, ok in checks.items() if not ok]
        raise PrepareError(8, f"prepared layout verification failed: {failed}")
    return {"checks": checks, "details": details}


def source_snapshot(source: Path) -> dict[str, Any]:
    return common.tree_digest(
        source,
        exclude_top={"out", ".repo", ".git", "vendor", "device"},
        metadata_only=True,
    )


def package_info(package: Path, product: Path, source: Path) -> dict[str, Any]:
    course_product = package / "vendor/hihope/HIHOPE-HH-SLHSP104"
    upstream_config: dict[str, Any] = {}
    config_path = course_product / "config.json"
    if config_path.is_file():
        try:
            upstream_config = common.read_json(config_path)
        except ValueError:
            upstream_config = {}
    vendor_para = course_product / "hals/utils/sys_param/vendor.para"
    software_version = None
    if vendor_para.is_file():
        for line in vendor_para.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.startswith("const.product.software.version="):
                software_version = line.split("=", 1)[1].strip().strip('"')
                break
    provenance_path = product / "provenance.json"
    provenance = None
    if provenance_path.is_file():
        try:
            provenance = common.read_json(provenance_path)
        except ValueError:
            provenance = None
    return {
        "upstream_product_name": upstream_config.get("product_name", "HIHOPE-HH-SLHSP104"),
        "upstream_source": repo_path(course_product),
        "upstream_device_source": repo_path(package / "device"),
        "upstream_config_ohos_version": upstream_config.get("ohos_version"),
        "upstream_config_kernel_version": upstream_config.get("kernel_version"),
        "upstream_vendor_para_software_version": software_version,
        "upstream_config_relative": repo_path(config_path),
        "upstream_config_sha256": common.sha256_file(config_path) if config_path.is_file() else None,
        "provenance_file": repo_path(provenance_path) if provenance_path.is_file() else None,
        "provenance": provenance,
        "ohos_tree": common.detect_ohos_tree(source),
    }


def collect_tools() -> dict[str, Any]:
    return {
        "python": common.tool_version([sys.executable, "--version"]),
        "rsync": common.tool_version(["rsync", "--version"]),
        "patch": common.tool_version(["patch", "--version"]),
        "bash": common.tool_version(["bash", "--version"]),
        "uname": common.tool_version(["uname", "-srm"]),
    }


def parse_args(argv: list[str]) -> argparse.Namespace:
    default_root = os.environ.get("ROOT", os.path.expanduser("~/ohos-route-car"))
    default_src = os.environ.get("OHOS_SRC", os.environ.get("SRC", os.path.expanduser("~/ohos")))
    default_pkg = os.environ.get("PKG", str(REPO_ROOT / "exp_2/task2/附件"))
    default_product = os.environ.get("PRODUCT_DIR", str(PROJECT_ROOT / "firmware/product/route_car"))
    default_overlay = os.environ.get("SRC_OVERLAY", str(PROJECT_ROOT / "firmware/src"))
    default_patches = os.environ.get("PATCH_DIR", str(PROJECT_ROOT / "firmware/patches"))
    parser = argparse.ArgumentParser(description="Prepare isolated route_car OpenHarmony workspace")
    parser.add_argument("--root", default=default_root)
    parser.add_argument("--src", default=default_src)
    parser.add_argument("--pkg", default=default_pkg)
    parser.add_argument("--product-dir", default=default_product)
    parser.add_argument("--src-overlay", default=default_overlay)
    parser.add_argument("--patch-dir", default=default_patches)
    parser.add_argument("--report", default=os.environ.get("REPORT", ""))
    parser.add_argument("--log", default=os.environ.get("LOG", ""))
    return parser.parse_args(argv)


def run(args: argparse.Namespace, logger: Logger) -> dict[str, Any]:
    root = common.resolve_path(args.root)
    source = common.resolve_path(args.src)
    package = common.resolve_path(args.pkg)
    product = common.resolve_path(args.product_dir)
    overlay = common.resolve_path(args.src_overlay)
    patch_dir = common.resolve_path(args.patch_dir)
    report_path = (
        common.resolve_path(args.report)
        if args.report
        else root / common.PREPARE_REPORT
    )
    log_path = (
        common.resolve_path(args.log) if args.log else root / common.PREPARE_LOG
    )

    validate_paths(root, source, package, product, overlay, patch_dir)
    patches = check_inputs(source, package, product, overlay, patch_dir)
    marker_path = root / common.MANAGED_MARKER
    marker = None
    allow_source_change = os.environ.get("ALLOW_SOURCE_CHANGE") == "1"
    if marker_path.is_file() and allow_source_change:
        try:
            marker = common.read_json(marker_path)
            if not isinstance(marker, dict) or marker.get("product") != PRODUCT:
                marker = None
        except (OSError, ValueError):
            marker = None
        if marker is not None:
            marker["source"] = str(source)
            common.write_json(marker_path, marker)
    managed, marker = check_root(root, source, marker_path)
    if managed and marker is None:
        raise PrepareError(6, f"workspace marker invalid: {marker_path}")

    logger("=== route_car workspace preparation ===")
    logger(f"time={common.now_iso()}")
    logger(f"root={root}")
    logger(f"source={source}")
    logger(f"package={package}")
    logger(f"product={product}")
    logger(f"overlay={overlay}")
    logger(f"patches={patch_dir}")

    tools = collect_tools()
    logger(f"python={tools['python']['version']}")
    logger(f"rsync={tools['rsync']['version']}")
    logger(f"patch={tools['patch']['version']}")

    base_before = source_snapshot(source)
    course_vendor = common.tree_digest(package / "vendor")
    course_device = common.tree_digest(package / "device")
    product_source = common.tree_digest(product)
    overlay_source = common.tree_digest(overlay)
    patch_rehashes = [
        {
            "order": index,
            "file": patch.name,
            "sha256": common.sha256_file(patch),
            "size": patch.stat().st_size,
        }
        for index, patch in enumerate(patches, start=1)
    ]
    upstream = package_info(package, product, source)
    input_tree_sha256 = common.canonical_digest(
        {
            "base_source_manifest_sha256": base_before["sha256"],
            "course_vendor_sha256": course_vendor["sha256"],
            "course_device_sha256": course_device["sha256"],
            "product_source_sha256": product_source["sha256"],
            "src_overlay_sha256": overlay_source["sha256"],
            "patches": [(p["order"], p["file"], p["sha256"]) for p in patch_rehashes],
            "product": PRODUCT,
        }
    )
    logger(f"input_tree_sha256={input_tree_sha256}")

    previous_report: dict[str, Any] = {}
    if report_path.is_file():
        try:
            previous_report = common.read_json(report_path)
        except (OSError, ValueError):
            previous_report = {}
    previous_product_files = previous_report.get("layout", {}).get("product_files", [])
    previous_overlay_files = previous_report.get("layout", {}).get("overlay_files", [])

    created_at = (marker or {}).get("created_at") or common.now_iso()
    base_marker = {
        "schema_version": 1,
        "managed_by": "route_car prepare_workspace",
        "product": PRODUCT,
        "source": str(source),
        "root": str(root),
        "created_at": created_at,
        "updated_at": common.now_iso(),
    }

    copy_mode = "reuse"
    if not managed or (marker or {}).get("status") == "copying":
        copy_mode = "fresh"
        marker_path.parent.mkdir(parents=True, exist_ok=True)
        common.write_json(marker_path, {**base_marker, "status": "copying"})
        logger("creating isolated workspace (fresh base copy, no deletion of user files)")
        rsync_base_copy(source, root, logger)
    else:
        logger("workspace already marked; refreshing course/product/src/patches only")
        common.write_json(marker_path, {**base_marker, "status": "preparing"})

    logger("installing course vendor/device package")
    rsync_install(package / "vendor", root / "vendor", logger, "course vendor")
    rsync_install(package / "device", root / "device", logger, "course device")

    logger("installing route_car product layout")
    product_files = sync_managed_tree(
        product,
        root / "vendor/hihope/route_car",
        previous_product_files,
        logger,
        "vendor/hihope/route_car",
    )

    logger("overlaying firmware/src to vendor/hihope/route_car/demo/route_car")
    overlay_files = sync_managed_tree(
        overlay,
        root / "vendor/hihope/route_car/demo/route_car",
        previous_overlay_files,
        logger,
        "vendor/hihope/route_car/demo/route_car",
    )

    logger("applying patches in numeric order with dry-run validation")
    patch_records = apply_patches(root, patches, logger)

    layout_checks = verify_layout(
        root, package, product, overlay_files, patch_records
    )

    installed_route_car = root / "vendor/hihope/route_car"
    installed_tree = common.tree_digest(installed_route_car)
    installed_files = [
        {
            "path": path.relative_to(root).as_posix(),
            "size": path.stat().st_size,
            "sha256": common.sha256_file(path),
        }
        for path in common.list_files(installed_route_car)
    ]
    patched_device_files = sorted(
        {
            target["path"]
            for record in patch_records
            for target in record["targets"]
        }
    )
    base_after = source_snapshot(source)
    if base_after["sha256"] != base_before["sha256"]:
        raise PrepareError(
            9,
            "SRC tree changed during preparation (source must be read-only): "
            f"before={base_before['sha256']} after={base_after['sha256']}",
        )

    report: dict[str, Any] = {
        "schema_version": 1,
        "product": PRODUCT,
        "status": "prepared",
        "prepared_at": common.now_iso(),
        "paths": {
            "root": str(root),
            "source": str(source),
            "package": str(package),
            "product_source": str(product),
            "src_overlay": str(overlay),
            "patch_dir": str(patch_dir),
            "installed_product": str(installed_route_car),
            "installed_demo": str(installed_route_car / "demo/route_car"),
        },
        "tools": tools,
        "upstream_source": upstream,
        "inputs": {
            "input_tree_sha256": input_tree_sha256,
            "base_source_manifest": base_before,
            "course_vendor": course_vendor,
            "course_device": course_device,
            "course_package_tree_sha256": common.canonical_digest(
                {
                    "vendor": course_vendor["sha256"],
                    "device": course_device["sha256"],
                }
            ),
            "product_source": product_source,
            "src_overlay": overlay_source,
            "patches": patch_rehashes,
            "installed_route_car": installed_tree,
        },
        "copy": {
            "mode": copy_mode,
            "excluded": common.BASE_COPY_EXCLUDES,
            "delete_user_files": False,
        },
        "layout": {
            "product_files": product_files,
            "overlay_files": overlay_files,
            "installed_files": installed_files,
            "patched_device_files": patched_device_files,
            "checks": layout_checks["checks"],
            "details": layout_checks["details"],
        },
        "patches": patch_records,
        "source_preserved": {
            "before_sha256": base_before["sha256"],
            "after_sha256": base_after["sha256"],
            "unchanged": True,
            "method": "tree metadata digest (path,size,mtime_ns) excluding out/.repo/.git/vendor/device",
        },
    }

    report_sha = common.write_json(report_path, report)
    marker_final = {
        **base_marker,
        "status": "prepared",
        "updated_at": common.now_iso(),
        "prepare_report": str(report_path),
        "prepare_report_sha256": report_sha,
        "input_tree_sha256": input_tree_sha256,
        "patch_count": len(patch_records),
    }
    common.write_json(marker_path, marker_final)
    logger(f"PREPARE_OK={root}")
    logger(f"REPORT={report_path}")
    logger(f"INPUT_TREE_SHA256={input_tree_sha256}")
    return report


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    logger = Logger()
    try:
        run(args, logger)
        log_path = (
            common.resolve_path(args.log)
            if args.log
            else common.resolve_path(args.root) / common.PREPARE_LOG
        )
        logger.write(log_path)
        return 0
    except PrepareError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        logger(f"ERROR: {exc}")
        if args.log:
            logger.write(common.resolve_path(args.log))
        elif args.root:
            root = common.resolve_path(args.root)
            marker = root / common.MANAGED_MARKER
            if marker.is_file():
                logger.write(root / common.PREPARE_LOG)
        return exc.code
    except Exception as exc:  # pragma: no cover - unexpected
        print(f"ERROR: unexpected prepare failure: {exc}", file=sys.stderr)
        traceback.print_exc()
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
