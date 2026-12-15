#!/usr/bin/env python3
"""Build route_car with build.py, verify and package versioned firmware.

Outputs (default under project/):
  dist/firmware/route_car.{bin,elf,hex,map}
  dist/firmware/manifest.json
  dist/firmware/SHA256SUMS
  dist/firmware/resource_table.json
  evidence/build/foundation_check.json
  evidence/build/resource_table.json
  evidence/build/manifest.json
  evidence/build/build_route_car.log
  dist/firmware/versions/<previous-build-id>/   (previous current set)
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

sys.path.insert(0, str(Path(__file__).resolve().parent))

import route_car_common as common  # noqa: E402
import route_car_resources as resources  # noqa: E402

PRODUCT = common.PRODUCT
PROJECT_ROOT = common.PROJECT_ROOT
REPO_ROOT = common.REPO_ROOT
SCRIPT_DIR = Path(__file__).resolve().parent

DIST_CURRENT_FILES = (
    "route_car.bin",
    "route_car.elf",
    "route_car.hex",
    "route_car.map",
    "manifest.json",
    "SHA256SUMS",
    "resource_table.json",
)
ARTIFACT_FILES = ("route_car.bin", "route_car.elf", "route_car.hex", "route_car.map")
SHA256SUMS_ENTRIES = (
    "route_car.bin",
    "route_car.elf",
    "route_car.hex",
    "route_car.map",
    "manifest.json",
    "resource_table.json",
)


class BuildError(RuntimeError):
    def __init__(self, code: int, message: str):
        super().__init__(message)
        self.code = code


def build_id_now(bin_sha: str) -> str:
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    return f"{stamp}-{bin_sha[:8]}"


def tool_versions(python: Path, compiler: Path, hc_gen: Path, prep: dict[str, Any]) -> dict[str, Any]:
    gcc = compiler / "arm-none-eabi-gcc"
    if hc_gen.is_dir():
        hc_gen = hc_gen / "hc-gen"
    return {
        "python": common.tool_version([str(python), "--version"]),
        "arm_gcc": {
            **common.tool_version([str(gcc), "--version"]),
            "path": str(gcc),
            "expected_version": "10.3-2021.10",
        },
        "hc_gen": {
            **common.tool_version([str(hc_gen), "--version"]),
            "path": str(hc_gen),
        },
        "build_py": {
            "path": str(prep.get("paths", {}).get("root", "")),
            "command": "build.py --python-dir ... --product-name route_car --ccache --no-prebuilt-sdk",
        },
        "openharmony": prep.get("upstream_source", {}).get("ohos_tree", {}),
        "prepare_tools": prep.get("tools", {}),
    }


def sha256sums_text(dist_dir: Path, entries: tuple[str, ...]) -> str:
    lines = []
    for name in entries:
        path = dist_dir / name
        if not path.is_file():
            raise BuildError(40, f"cannot generate SHA256SUMS: missing {path}")
        lines.append(f"{common.sha256_file(path)}  {name}")
    return "\n".join(lines) + "\n"


def parse_sha256sums(path: Path) -> dict[str, str]:
    entries: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line:
            continue
        parts = line.split(None, 1)
        if len(parts) != 2:
            raise BuildError(41, f"malformed SHA256SUMS line: {line!r}")
        digest, name = parts[0], parts[1].lstrip("*").strip()
        if name in entries:
            raise BuildError(41, f"duplicate SHA256SUMS entry: {name}")
        entries[name] = digest.lower()
    return entries


def validate_dist(
    dist_dir: Path,
    *,
    foundation_check_path: Path | None = None,
) -> dict[str, Any]:
    """Validate manifest/artifact/resource table/SHA256SUMS consistency."""
    errors: list[str] = []
    dist_dir = Path(dist_dir)
    manifest_path = dist_dir / "manifest.json"
    if not manifest_path.is_file():
        raise BuildError(41, f"missing manifest.json in {dist_dir}")
    try:
        manifest = common.read_json(manifest_path)
    except (OSError, ValueError) as exc:
        raise BuildError(41, f"manifest.json unreadable/corrupt: {exc}") from exc
    if not isinstance(manifest, dict):
        raise BuildError(41, "manifest.json must be an object")
    if manifest.get("product") != PRODUCT or manifest.get("product_name") != PRODUCT:
        errors.append("manifest product/product_name must be route_car")
    for required_key in (
        "schema_version",
        "build_id",
        "source_version",
        "input",
        "patches",
        "tools",
        "build",
        "artifacts",
        "memory",
        "resource_table",
        "foundation_check",
        "test_hooks",
    ):
        if required_key not in manifest:
            errors.append(f"manifest missing field: {required_key}")
    build = manifest.get("build", {})
    if build.get("exit_code") != 0:
        errors.append(f"manifest build.exit_code is not 0: {build.get('exit_code')}")
    if not build.get("command") or not build.get("command_line"):
        errors.append("manifest build command/command_line missing")
    if manifest.get("test_hooks") != []:
        errors.append(f"release manifest test_hooks must be []: {manifest.get('test_hooks')}")

    artifacts = manifest.get("artifacts", {})
    if not isinstance(artifacts, dict):
        errors.append("manifest artifacts must be object")
        artifacts = {}
    for name in ARTIFACT_FILES:
        path = dist_dir / name
        info = artifacts.get(name)
        if not isinstance(info, dict):
            errors.append(f"manifest missing artifact entry: {name}")
            continue
        if not path.is_file():
            errors.append(f"missing artifact file: {name}")
            continue
        size = path.stat().st_size
        digest = common.sha256_file(path)
        if info.get("size") != size:
            errors.append(f"artifact size mismatch {name}: manifest={info.get('size')} actual={size}")
        if info.get("sha256") != digest:
            errors.append(f"artifact SHA-256 mismatch {name}: manifest={info.get('sha256')} actual={digest}")
        if info.get("file") not in (None, name):
            errors.append(f"artifact file name mismatch {name}: {info.get('file')}")

    resource_path = dist_dir / "resource_table.json"
    resource_meta = manifest.get("resource_table", {})
    if not resource_path.is_file():
        errors.append("missing resource_table.json")
    elif not isinstance(resource_meta, dict):
        errors.append("manifest resource_table must be object")
    else:
        actual = common.sha256_file(resource_path)
        if resource_meta.get("sha256") != actual:
            errors.append(
                f"resource_table.json SHA-256 mismatch: manifest={resource_meta.get('sha256')} actual={actual}"
            )
        try:
            rt = common.read_json(resource_path)
            if not isinstance(rt, dict) or not all(
                key in rt for key in ("threads", "queues", "mutexes", "buffers", "peripherals")
            ):
                errors.append("resource_table.json missing resource lists")
        except (OSError, ValueError) as exc:
            errors.append(f"resource_table.json unreadable/corrupt: {exc}")

    foundation = manifest.get("foundation_check", {})
    if not isinstance(foundation, dict) or foundation.get("pass") is not True:
        errors.append("manifest foundation_check.pass must be true")
    if not foundation.get("sha256"):
        errors.append("manifest foundation_check.sha256 missing")
    if foundation_check_path is not None:
        fc_path = Path(foundation_check_path)
        if not fc_path.is_file():
            errors.append(f"foundation_check file missing: {fc_path}")
        else:
            actual_fc = common.sha256_file(fc_path)
            if foundation.get("sha256") != actual_fc:
                errors.append(
                    f"foundation_check SHA-256 mismatch: manifest={foundation.get('sha256')} actual={actual_fc}"
                )
            try:
                fc = common.read_json(fc_path)
                if fc.get("pass") is not True:
                    errors.append("foundation_check pass is not true")
                if fc.get("failed_checks"):
                    errors.append(f"foundation_check failed_checks: {fc.get('failed_checks')}")
            except (OSError, ValueError) as exc:
                errors.append(f"foundation_check unreadable/corrupt: {exc}")

    sums_path = dist_dir / "SHA256SUMS"
    if not sums_path.is_file():
        errors.append("missing SHA256SUMS")
    else:
        try:
            sums = parse_sha256sums(sums_path)
        except (OSError, ValueError, BuildError) as exc:
            errors.append(f"SHA256SUMS unreadable/corrupt: {exc}")
            sums = {}
        if set(sums) != set(SHA256SUMS_ENTRIES):
            errors.append(
                f"SHA256SUMS entries mismatch: got={sorted(sums)} expected={sorted(SHA256SUMS_ENTRIES)}"
            )
        for name, digest in sums.items():
            path = dist_dir / name
            if not path.is_file():
                errors.append(f"SHA256SUMS names missing file: {name}")
                continue
            actual = common.sha256_file(path)
            if actual != digest:
                errors.append(f"SHA256SUMS mismatch for {name}: sums={digest} actual={actual}")

    if errors:
        raise BuildError(41, "distribution validation failed:\n- " + "\n- ".join(errors))
    return manifest


def inspect_previous(dist_dir: Path) -> dict[str, Any] | None:
    dist_dir = Path(dist_dir)
    existing = [name for name in DIST_CURRENT_FILES if (dist_dir / name).exists()]
    if not existing:
        return None
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    version = None
    manifest_sha = None
    bin_sha = (dist_dir / "route_car.bin")
    bin_sha_value = common.sha256_file(bin_sha) if bin_sha.is_file() else None
    manifest_path = dist_dir / "manifest.json"
    if manifest_path.is_file():
        try:
            old = common.read_json(manifest_path)
            if isinstance(old, dict):
                version = old.get("build_id")
                manifest_sha = common.sha256_file(manifest_path)
        except (OSError, ValueError):
            version = None
    if not version:
        suffix = (bin_sha_value or "unknown")[:8]
        version = f"legacy-{stamp}-{suffix}"
    safe_version = "".join(c if c.isalnum() or c in "._-" else "_" for c in str(version))
    archive_dir_name = safe_version
    counter = 1
    while (dist_dir / "versions" / archive_dir_name).exists():
        archive_dir_name = f"{safe_version}-{counter}"
        counter += 1
    archive_rel = f"versions/{archive_dir_name}"
    return {
        "version": safe_version,
        "archive_dir": archive_rel,
        "manifest_sha256": manifest_sha,
        "bin_sha256": bin_sha_value,
        "existing_files": existing,
    }


def archive_current(
    dist_dir: Path, previous: dict[str, Any], evidence_dir: Path | None = None
) -> None:
    archive_dir = dist_dir / previous["archive_dir"]
    archive_dir.mkdir(parents=True, exist_ok=True)
    copied = []
    for name in previous.get("existing_files", []):
        source = dist_dir / name
        if not source.is_file():
            continue
        target = archive_dir / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        if common.sha256_file(source) != common.sha256_file(target):
            raise BuildError(42, f"archived previous file digest mismatch: {target}")
        copied.append(name)
    evidence_copied = []
    if evidence_dir is not None:
        for name in ("foundation_check.json", "resource_table.json"):
            source = evidence_dir / name
            if source.is_file():
                target = archive_dir / name
                shutil.copy2(source, target)
                if common.sha256_file(source) != common.sha256_file(target):
                    raise BuildError(
                        42, f"archived previous evidence digest mismatch: {target}"
                    )
                evidence_copied.append(name)
    (archive_dir / "archive_info.json").write_text(
        json.dumps(
            {
                "archived_at": common.now_iso(),
                "source_dist": str(dist_dir),
                "files": sorted(copied),
                "evidence_files": sorted(evidence_copied),
            },
            ensure_ascii=False,
            indent=2,
        )
        + "\n",
        encoding="utf-8",
    )


def write_atomic_bytes(target: Path, data: bytes) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    temp = target.with_name(f".{target.name}.tmp-{os.getpid()}")
    temp.write_bytes(data)
    os.replace(temp, target)


def commit_versioned(
    staging_dir: Path,
    dist_dir: Path,
    evidence_dir: Path,
    foundation_check_path: Path,
    build_log_path: Path,
) -> None:
    """Validate staging first, archive previous, then replace current files."""
    staging_dir = Path(staging_dir)
    dist_dir = Path(dist_dir)
    evidence_dir = Path(evidence_dir)
    manifest = validate_dist(staging_dir, foundation_check_path=foundation_check_path)
    previous_info = manifest.get("previous_version")
    dist_dir.mkdir(parents=True, exist_ok=True)
    evidence_dir.mkdir(parents=True, exist_ok=True)

    if previous_info:
        archive_current(dist_dir, previous_info, evidence_dir)

    # Replace artifacts and manifests; manifest.json is installed last.
    order = [
        "route_car.bin",
        "route_car.elf",
        "route_car.hex",
        "route_car.map",
        "resource_table.json",
        "SHA256SUMS",
        "manifest.json",
    ]
    for name in order:
        write_atomic_bytes(dist_dir / name, (staging_dir / name).read_bytes())

    # Evidence copies (no replace of evidence before validation passed).
    write_atomic_bytes(
        evidence_dir / "foundation_check.json",
        Path(foundation_check_path).read_bytes(),
    )
    write_atomic_bytes(
        evidence_dir / "resource_table.json",
        (staging_dir / "resource_table.json").read_bytes(),
    )
    write_atomic_bytes(
        evidence_dir / "manifest.json",
        (staging_dir / "manifest.json").read_bytes(),
    )
    if build_log_path.is_file():
        write_atomic_bytes(
            evidence_dir / "build_route_car.log",
            Path(build_log_path).read_bytes(),
        )
    else:
        # build log may already live at evidence_dir/build_route_car.log
        pass
    validate_dist(dist_dir, foundation_check_path=evidence_dir / "foundation_check.json")


def rollback_dist(dist_dir: Path, evidence_dir: Path, version: str) -> dict[str, Any]:
    dist_dir = Path(dist_dir)
    archive_dir = dist_dir / "versions" / version
    if not archive_dir.is_dir():
        # allow passing relative archive path
        candidate = dist_dir / version
        if candidate.is_dir():
            archive_dir = candidate
        else:
            raise BuildError(43, f"rollback version not found: {version}")
    archive_fc = archive_dir / "foundation_check.json"
    validate_dist(
        archive_dir,
        foundation_check_path=archive_fc if archive_fc.is_file() else None,
    )
    manifest = common.read_json(archive_dir / "manifest.json")
    written = []
    for name in DIST_CURRENT_FILES:
        source = archive_dir / name
        if not source.is_file():
            continue
        write_atomic_bytes(dist_dir / name, source.read_bytes())
        written.append(name)
    evidence_dir.mkdir(parents=True, exist_ok=True)
    for name in ("foundation_check.json", "manifest.json", "resource_table.json"):
        source = archive_dir / name
        if source.is_file():
            write_atomic_bytes(evidence_dir / name, source.read_bytes())
    validate_dist(
        dist_dir,
        foundation_check_path=evidence_dir / "foundation_check.json"
        if (evidence_dir / "foundation_check.json").is_file()
        else None,
    )
    return {
        "restored_version": manifest.get("build_id") or version,
        "archive_dir": str(archive_dir),
        "files": sorted(written),
    }


def make_resource_table_json(
    src_root: Path, staging_dir: Path
) -> tuple[dict[str, Any], dict[str, Any], Path]:
    table, source_export = resources.load_source_export(src_root)
    validation = resources.validate_resource_table(table)
    if not validation["pass"]:
        raise BuildError(
            31,
            "source-exported resource table failed validation: "
            + json.dumps(validation["checks"], ensure_ascii=False),
        )
    table = dict(table)
    table["product"] = PRODUCT
    table["schema_version"] = 1
    table["source_export"] = source_export
    table["validation"] = validation
    out_path = staging_dir / "resource_table.json"
    common.write_json(out_path, table)
    return table, validation, out_path


def locate_artifacts(root: Path) -> dict[str, Path]:
    out_dir = root / "out/slhsp104/route_car"
    bin_path = out_dir / "bin/route_car.bin"
    hex_path = out_dir / "bin/route_car.hex"
    elf_candidates = [
        out_dir / "unstripped/bin/route_car",
        out_dir / "bin/route_car",
    ]
    map_candidates = [
        out_dir / "bin/route_car.map",
        out_dir / "bin/HIHOPE-HH-SLHSP104.map",
        out_dir / "bin/liteos.map",
    ]
    if not any(p.is_file() for p in map_candidates) and (out_dir / "bin").is_dir():
        map_candidates += sorted((out_dir / "bin").glob("*.map"))
    elf_path = next((p for p in elf_candidates if p.is_file()), None)
    map_path = next((p for p in map_candidates if p.is_file()), None)
    missing = []
    if not bin_path.is_file():
        missing.append(str(bin_path))
    if not hex_path.is_file():
        missing.append(str(hex_path))
    if elf_path is None:
        missing.append(str(elf_candidates[0]))
    if map_path is None:
        missing.append(str(map_candidates[0]))
    if missing:
        raise BuildError(23, "missing build artifacts: " + ", ".join(missing))
    return {"bin": bin_path, "hex": hex_path, "elf": elf_path, "map": map_path}


def build_env(root: Path, python_dir: Path, hc_gen: Path, compiler: Path) -> dict[str, str]:
    env = os.environ.copy()
    env["PATH"] = os.pathsep.join(
        [str(python_dir), str(hc_gen), str(compiler), env.get("PATH", "")]
    )
    pythonpath_parts = [str(root / "build"), str(root / "build/hb")]
    if env.get("PYTHONPATH"):
        pythonpath_parts.append(env["PYTHONPATH"])
    env["PYTHONPATH"] = os.pathsep.join(pythonpath_parts)
    env["CCACHE_DISABLE"] = "1"
    env["LC_ALL"] = "C.UTF-8"
    env["TERM"] = "dumb"
    env["ROUTE_CAR_ARM_BIN"] = str(compiler)
    return env


def run_build(
    root: Path,
    python: Path,
    python_dir: Path,
    hc_gen: Path,
    compiler: Path,
    log_path: Path,
) -> tuple[int, list[str], str]:
    command = [
        str(python),
        str(root / "build.py"),
        "--python-dir",
        str(python_dir),
        "--product-name",
        PRODUCT,
        "--ccache",
        "--no-prebuilt-sdk",
    ]
    env = build_env(root, python_dir, hc_gen, compiler)
    log_path.parent.mkdir(parents=True, exist_ok=True)
    with log_path.open("w", encoding="utf-8", errors="replace") as log:
        log.write("=== route_car build ===\n")
        log.write(f"time={common.now_iso()}\n")
        log.write(f"root={root}\n")
        log.write(f"command={shlex.join(command)}\n")
        log.write(f"CCACHE_DISABLE={env.get('CCACHE_DISABLE')}\n")
        log.write(f"PATH={env.get('PATH')}\n")
        log.write(f"PYTHONPATH={env.get('PYTHONPATH')}\n")
        log.write("=== build output ===\n")
        log.flush()
        try:
            completed = subprocess.run(
                command,
                cwd=str(root),
                env=env,
                stdout=log,
                stderr=subprocess.STDOUT,
                check=False,
            )
            rc = completed.returncode
        except OSError as exc:
            log.write(f"\nBUILD_EXEC_ERROR={exc}\n")
            rc = 127
        log.write(f"\nBUILD_EXIT_CODE={rc}\n")
    command_line = shlex.join(command)
    return rc, command, command_line


def load_prepare_report(root: Path) -> dict[str, Any]:
    marker_path = root / common.MANAGED_MARKER
    report_path = root / common.PREPARE_REPORT
    if not marker_path.is_file():
        raise BuildError(
            11,
            f"workspace is not marked as a route_car workspace: {root} "
            f"(missing {common.MANAGED_MARKER}); run prepare_workspace.sh first",
        )
    try:
        marker = common.read_json(marker_path)
    except (OSError, ValueError) as exc:
        raise BuildError(11, f"workspace marker corrupt: {marker_path}: {exc}") from exc
    if marker.get("product") != PRODUCT or marker.get("status") != "prepared":
        raise BuildError(
            11,
            f"workspace marker is not in prepared state: {marker_path} "
            f"status={marker.get('status')!r} product={marker.get('product')!r}",
        )
    if marker.get("prepare_report"):
        report_path = common.resolve_path(marker["prepare_report"])
    if not report_path.is_file():
        raise BuildError(11, f"prepare report missing: {report_path}")
    if marker.get("prepare_report_sha256") and common.sha256_file(report_path) != marker["prepare_report_sha256"]:
        raise BuildError(11, f"prepare report hash mismatch: {report_path}")
    try:
        report = common.read_json(report_path)
    except (OSError, ValueError) as exc:
        raise BuildError(11, f"prepare report corrupt: {report_path}: {exc}") from exc
    if report.get("product") != PRODUCT or report.get("status") != "prepared":
        raise BuildError(11, "prepare report is not a completed route_car report")
    return report


def build_manifest(
    *,
    root: Path,
    project_root: Path,
    prepare_report: dict[str, Any],
    artifacts: dict[str, dict[str, Any]],
    resource_table: dict[str, Any],
    resource_table_sha: str,
    foundation_check: dict[str, Any],
    foundation_check_sha: str,
    build_command: list[str],
    build_command_line: str,
    build_log_path: Path,
    tools: dict[str, Any],
    previous: dict[str, Any] | None,
    build_id: str,
) -> dict[str, Any]:
    config_path = root / "vendor/hihope/route_car/config.json"
    config = common.read_json(config_path) if config_path.is_file() else {}
    upstream = prepare_report.get("upstream_source", {})
    heap = foundation_check.get("heap", {})
    memory = {
        "flash": heap.get("flash", {}),
        "ram": heap.get("ram", {}),
        "heap": {
            "start": f"0x{heap.get('heap_start', 0):08x}",
            "end": f"0x{heap.get('heap_end', 0):08x}",
            "size_bytes": heap.get("heap_size"),
            "length_symbol": heap.get("heap_length_symbol"),
            "size_from_linker_symbols": True,
        },
        "stack": {
            "limit": f"0x{heap.get('stack_limit', 0):08x}",
            "end": f"0x{heap.get('stack_end', 0):08x}",
            "region_bytes": heap.get("stack_region_bytes"),
            "estack": f"0x{heap.get('estack', 0):08x}",
        },
        "accounted_ram_bytes": heap.get("accounted_ram_bytes"),
        "map_sections": heap.get("map_sections", {}),
    }
    rb = resource_table.get("validation", {}).get("details", {}).get("static_budget_estimate", {})
    resource_summary = {
        "threads": resource_table.get("threads", []),
        "queues": resource_table.get("queues", []),
        "mutexes": resource_table.get("mutexes", []),
        "buffers": resource_table.get("buffers", []),
        "peripherals": resource_table.get("peripherals", []),
        "reserved_unused": resource_table.get("reserved_unused", []),
        "counts": {
            "threads": len(resource_table.get("threads", [])),
            "queues": len(resource_table.get("queues", [])),
            "mutexes": len(resource_table.get("mutexes", [])),
            "buffers": len(resource_table.get("buffers", [])),
            "peripherals": len(resource_table.get("peripherals", [])),
        },
        "static_budget_estimate": rb,
    }
    try:
        log_rel = str(build_log_path.relative_to(project_root))
    except ValueError:
        log_rel = str(build_log_path)
    manifest: dict[str, Any] = {
        "schema_version": 1,
        "product": PRODUCT,
        "product_name": PRODUCT,
        "board": config.get("board", "slhsp104"),
        "device_company": config.get("device_company", "hihope"),
        "soc": "artery/at32f4xx",
        "kernel": config.get("kernel_type", "liteos_m"),
        "kernel_type": config.get("kernel_type", "liteos_m"),
        "ohos_version": config.get("ohos_version"),
        "source_version": {
            "upstream_product_name": upstream.get("upstream_product_name"),
            "upstream_source": upstream.get("upstream_source"),
            "upstream_config_ohos_version": upstream.get("upstream_config_ohos_version"),
            "upstream_vendor_para_software_version": upstream.get(
                "upstream_vendor_para_software_version"
            ),
            "ohos_tree": upstream.get("ohos_tree"),
            "project_git_revision": common.git_revision(REPO_ROOT),
            "input_tree_sha256": prepare_report.get("inputs", {}).get("input_tree_sha256"),
        },
        "build_id": build_id,
        "generated_at": common.now_iso(),
        "build": {
            "cwd": str(root),
            "command": build_command,
            "command_line": build_command_line,
            "exit_code": 0,
            "ccache_disable": "1",
            "log_file": log_rel,
            "log_sha256": common.sha256_file(build_log_path)
            if build_log_path.is_file()
            else None,
            "flags": ["--ccache", "--no-prebuilt-sdk", "--product-name route_car"],
        },
        "tools": tools,
        "input": {
            "input_tree_sha256": prepare_report.get("inputs", {}).get("input_tree_sha256"),
            "base_source": prepare_report.get("inputs", {}).get("base_source_manifest"),
            "course_package_tree_sha256": prepare_report.get("inputs", {}).get(
                "course_package_tree_sha256"
            ),
            "product_source": prepare_report.get("inputs", {}).get("product_source"),
            "src_overlay": prepare_report.get("inputs", {}).get("src_overlay"),
            "installed_route_car": prepare_report.get("inputs", {}).get(
                "installed_route_car"
            ),
            "prepare_report_sha256": common.sha256_file(common.resolve_path(common.read_json(root / common.MANAGED_MARKER).get("prepare_report", str(root / common.PREPARE_REPORT)))),
            "patches": prepare_report.get("inputs", {}).get("patches", []),
            "source_preserved": prepare_report.get("source_preserved"),
            "product_layout": {
                "product_files": prepare_report.get("layout", {}).get("product_files", []),
                "overlay_files": prepare_report.get("layout", {}).get("overlay_files", []),
                "patched_device_files": prepare_report.get("layout", {}).get(
                    "patched_device_files", []
                ),
                "installed_files": prepare_report.get("layout", {}).get(
                    "installed_files", []
                ),
                "checks": prepare_report.get("layout", {}).get("checks", {}),
            },
        },
        "patches": prepare_report.get("patches", []),
        "artifacts": artifacts,
        "memory": memory,
        "resource_table": {
            "file": "resource_table.json",
            "sha256": resource_table_sha,
            "source_export": resource_table.get("source_export", {}),
            "threads": resource_table.get("threads", []),
            "queues": resource_table.get("queues", []),
            "mutexes": resource_table.get("mutexes", []),
            "buffers": resource_table.get("buffers", []),
            "peripherals": resource_table.get("peripherals", []),
            "summary": resource_summary,
        },
        "foundation_check": {
            "file": "evidence/build/foundation_check.json",
            "sha256": foundation_check_sha,
            "pass": foundation_check.get("pass") is True,
            "checks_total": len(foundation_check.get("checks", [])),
            "failed_checks": foundation_check.get("failed_checks", []),
        },
        "test_hooks": [],
        "build_info": {
            "generator": "firmware/scripts/route_car_build.py",
            "verify_script": "firmware/scripts/verify_foundation.py",
            "resource_table_export": resource_table.get("source_export", {}),
        },
        "test_records": {
            "host": ["tests/build/", "tests/foundation/"],
            "hardware": ["evidence/hardware/foundation/"],
            "evidence_index": "evidence/index.json",
        },
        "previous_version": previous,
        "rollback": {
            "versions_dir": "versions",
            "previous_archive": previous.get("archive_dir") if previous else None,
            "command": (
                f"bash firmware/scripts/build_route_car.sh --rollback {previous['version']}"
                if previous
                else None
            ),
        },
        "sha256sums": {"file": "SHA256SUMS", "entries": list(SHA256SUMS_ENTRIES)},
    }
    return manifest


def parse_args(argv: list[str]) -> argparse.Namespace:
    env_root = os.environ.get("ROOT", os.path.expanduser("~/ohos-route-car"))
    env_project = os.environ.get("ROUTE_CAR_PROJECT_ROOT", str(PROJECT_ROOT))
    env_dist = os.environ.get("DIST_DIR", "")
    env_evidence = os.environ.get("EVIDENCE_DIR", "")
    env_python_dir = os.environ.get(
        "ROUTE_CAR_PYTHON_DIR",
        os.environ.get("PYTHON_DIR", os.path.expanduser("~/miniconda3/envs/jetson/bin")),
    )
    env_python = os.environ.get(
        "PYTHON", str(Path(env_python_dir) / "python")
    )
    env_hc_gen = os.environ.get("HC_GEN", os.path.expanduser("~/ohos-tools/hc-gen"))
    env_compiler = os.environ.get(
        "COMPILER",
        os.path.expanduser("~/ohos-tools/gcc-arm-none-eabi-10.3-2021.10/bin"),
    )
    parser = argparse.ArgumentParser(description="Build and package route_car firmware")
    parser.add_argument("--root", default=env_root)
    parser.add_argument("--project-root", default=env_project)
    parser.add_argument("--dist-dir", default=env_dist)
    parser.add_argument("--evidence-dir", default=env_evidence)
    parser.add_argument("--python", default=env_python)
    parser.add_argument("--python-dir", default=env_python_dir)
    parser.add_argument("--hc-gen", default=env_hc_gen)
    parser.add_argument("--compiler", default=env_compiler)
    parser.add_argument("--rollback", default="")
    parser.add_argument("--validate-dist", default="")
    return parser.parse_args(argv)


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    root = common.resolve_path(args.root)
    project_root = common.resolve_path(args.project_root)
    dist_dir = (
        common.resolve_path(args.dist_dir)
        if args.dist_dir
        else project_root / "dist/firmware"
    )
    evidence_dir = (
        common.resolve_path(args.evidence_dir)
        if args.evidence_dir
        else project_root / "evidence/build"
    )
    if args.validate_dist:
        try:
            validate_dist(common.resolve_path(args.validate_dist))
            print(f"DIST_VALID={args.validate_dist}")
            return 0
        except BuildError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return exc.code
    if args.rollback:
        try:
            result = rollback_dist(dist_dir, evidence_dir, args.rollback)
            print(f"ROLLBACK_OK={result}")
            return 0
        except BuildError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return exc.code

    python = common.resolve_path(args.python)
    python_dir = common.resolve_path(args.python_dir)
    hc_gen = common.resolve_path(args.hc_gen)
    compiler = common.resolve_path(args.compiler)
    build_log_path = evidence_dir / "build_route_car.log"
    try:
        prep = load_prepare_report(root)
        if not python.is_file():
            raise BuildError(12, f"python interpreter not found: {python}")
        if not compiler.is_dir():
            raise BuildError(12, f"ARM GCC bin directory not found: {compiler}")
        if not hc_gen.exists():
            raise BuildError(12, f"hc-gen not found: {hc_gen}")
        src_root = root / "vendor/hihope/route_car/demo/route_car"
        if not (src_root / "BUILD.gn").is_file():
            raise BuildError(11, f"installed route_car source overlay missing: {src_root}")

        # Resource table is required from src before packaging; validate early.
        resources.load_source_export(src_root)

        rc, build_command, build_command_line = run_build(
            root, python, python_dir, hc_gen, compiler, build_log_path
        )
        if rc != 0:
            raise BuildError(rc if rc > 0 else 20, f"build.py failed with exit code {rc}; see {build_log_path}")
        artifact_paths = locate_artifacts(root)

        dist_dir.parent.mkdir(parents=True, exist_ok=True)
        staging_dir = Path(
            tempfile.mkdtemp(prefix=".route_car_stage_", dir=str(dist_dir.parent))
        )
        try:
            artifacts_meta: dict[str, dict[str, Any]] = {}
            name_map = {
                "route_car.bin": artifact_paths["bin"],
                "route_car.elf": artifact_paths["elf"],
                "route_car.hex": artifact_paths["hex"],
                "route_car.map": artifact_paths["map"],
            }
            for name, source in name_map.items():
                target = staging_dir / name
                shutil.copy2(source, target)
                artifacts_meta[name] = {
                    "file": name,
                    "size": target.stat().st_size,
                    "sha256": common.sha256_file(target),
                    "source": str(source),
                }
            resource_table, resource_validation, resource_path = make_resource_table_json(
                src_root, staging_dir
            )
            resource_sha = common.sha256_file(resource_path)

            verify_cmd = [
                sys.executable,
                str(SCRIPT_DIR / "verify_foundation.py"),
                "--root",
                str(root),
                "--elf",
                str(staging_dir / "route_car.elf"),
                "--bin",
                str(staging_dir / "route_car.bin"),
                "--hex",
                str(staging_dir / "route_car.hex"),
                "--map",
                str(staging_dir / "route_car.map"),
                "--resource-table",
                str(resource_path),
                "--out",
                str(staging_dir / "foundation_check.json"),
            ]
            verify_env = os.environ.copy()
            verify_env["ROUTE_CAR_ARM_BIN"] = str(compiler)
            verify = subprocess.run(
                verify_cmd,
                env=verify_env,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                check=False,
            )
            verify_output = verify.stdout.decode("utf-8", "replace")
            with build_log_path.open("a", encoding="utf-8", errors="replace") as log:
                log.write("\n=== verify_foundation output ===\n")
                log.write(verify_output)
            if verify.returncode != 0:
                raise BuildError(
                    30,
                    f"verify_foundation.py failed (exit {verify.returncode}):\n{verify_output}",
                )
            fc_path = staging_dir / "foundation_check.json"
            foundation = common.read_json(fc_path)
            if foundation.get("pass") is not True or foundation.get("failed_checks"):
                raise BuildError(30, "foundation_check did not pass")
            foundation_sha = common.sha256_file(fc_path)

            previous = inspect_previous(dist_dir)
            build_id = build_id_now(artifacts_meta["route_car.bin"]["sha256"])
            while (dist_dir / "versions" / build_id).exists() or build_id == (
                previous or {}
            ).get("version"):
                build_id += "-b"

            tools = tool_versions(python, compiler, hc_gen, prep)
            manifest = build_manifest(
                root=root,
                project_root=project_root,
                prepare_report=prep,
                artifacts=artifacts_meta,
                resource_table=resource_table,
                resource_table_sha=resource_sha,
                foundation_check=foundation,
                foundation_check_sha=foundation_sha,
                build_command=build_command,
                build_command_line=build_command_line,
                build_log_path=build_log_path,
                tools=tools,
                previous=previous,
                build_id=build_id,
            )
            common.write_json(staging_dir / "manifest.json", manifest)
            (staging_dir / "SHA256SUMS").write_text(
                sha256sums_text(staging_dir, SHA256SUMS_ENTRIES),
                encoding="utf-8",
            )
            validate_dist(staging_dir, foundation_check_path=fc_path)
            commit_versioned(
                staging_dir, dist_dir, evidence_dir, fc_path, build_log_path
            )
            print(f"BUILD_OK product={PRODUCT} build_id={build_id}")
            print(f"BIN={dist_dir / 'route_car.bin'}")
            print(f"BIN_SHA256={artifacts_meta['route_car.bin']['sha256']}")
            print(f"MANIFEST={dist_dir / 'manifest.json'}")
            print(f"FOUNDATION_CHECK={evidence_dir / 'foundation_check.json'}")
            print(f"RESOURCE_TABLE={dist_dir / 'resource_table.json'}")
            return 0
        finally:
            shutil.rmtree(staging_dir, ignore_errors=True)
    except BuildError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return exc.code
    except Exception as exc:  # pragma: no cover
        print(f"ERROR: unexpected build failure: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
