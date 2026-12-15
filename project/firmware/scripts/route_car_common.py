#!/usr/bin/env python3
"""Shared standard-library helpers for route_car prepare/build/verify scripts."""
from __future__ import annotations

import datetime as dt
import hashlib
import json
import os
import re
import shutil
import subprocess
from pathlib import Path
from typing import Any, Iterable

PRODUCT = "route_car"
SCRIPT_DIR = Path(__file__).resolve().parent
PROJECT_ROOT = SCRIPT_DIR.parents[1]
REPO_ROOT = PROJECT_ROOT.parent

MANAGED_MARKER = ".route_car_workspace.json"
PREPARE_REPORT = ".route_car_prepare.json"
PREPARE_LOG = ".route_car_prepare.log"

BASE_COPY_EXCLUDES = ["/out", "/.repo", "/.git", "/vendor", "/device"]

PATCH_TARGET_PREFIXES = ("device/", "vendor/")


def now_iso() -> str:
    return dt.datetime.now().astimezone().isoformat(timespec="seconds")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def read_json(path: Path) -> Any:
    return json.loads(path.read_text(encoding="utf-8"))


def write_json(path: Path, data: Any) -> str:
    path.parent.mkdir(parents=True, exist_ok=True)
    text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
    path.write_text(text, encoding="utf-8")
    return sha256_bytes(text.encode("utf-8"))


def resolve_path(value: str | Path) -> Path:
    return Path(os.path.expanduser(str(value))).resolve(strict=False)


def is_same_or_ancestor(parent: Path, child: Path) -> bool:
    """True when parent == child or child is inside parent."""
    try:
        child.relative_to(parent)
        return True
    except ValueError:
        return False


def paths_intersect(first: Path, second: Path) -> bool:
    return is_same_or_ancestor(first, second) or is_same_or_ancestor(second, first)


def list_files(root: Path, exclude_top: Iterable[str] = ()) -> list[Path]:
    excludes = set(exclude_top)
    files: list[Path] = []
    if not root.is_dir():
        return files
    for dirpath, dirnames, filenames in os.walk(root):
        rel_dir = Path(dirpath).relative_to(root)
        if rel_dir == Path("."):
            dirnames[:] = sorted(d for d in dirnames if d not in excludes)
        else:
            dirnames.sort()
        for name in sorted(filenames):
            files.append(Path(dirpath) / name)
    return files


def tree_digest(
    root: Path,
    *,
    exclude_top: Iterable[str] = (),
    metadata_only: bool = False,
) -> dict[str, Any]:
    """Deterministic tree digest.

    Content mode hashes sorted relative path, NUL, file bytes, NUL.
    Metadata mode hashes sorted relative path, NUL, size:mtime_ns, NUL (fast
    identity check for the huge OpenHarmony base tree).
    """
    digest = hashlib.sha256()
    file_count = 0
    total_bytes = 0
    for path in list_files(root, exclude_top=exclude_top):
        rel = path.relative_to(root).as_posix()
        stat = path.lstat()
        file_count += 1
        total_bytes += stat.st_size
        digest.update(rel.encode("utf-8"))
        digest.update(b"\0")
        if path.is_symlink():
            digest.update(b"L")
            digest.update(os.readlink(path).encode("utf-8"))
        elif metadata_only:
            digest.update(f"{stat.st_size}:{stat.st_mtime_ns}".encode("ascii"))
        else:
            digest.update(b"F")
            with path.open("rb") as handle:
                for chunk in iter(lambda: handle.read(1024 * 1024), b""):
                    digest.update(chunk)
        digest.update(b"\0")
    return {
        "root": str(root),
        "mode": "metadata" if metadata_only else "content",
        "file_count": file_count,
        "total_bytes": total_bytes,
        "sha256": digest.hexdigest(),
    }


def run_command(
    args: list[str] | tuple[str, ...],
    *,
    cwd: Path | None = None,
    input_bytes: bytes | None = None,
    env: dict[str, str] | None = None,
    check: bool = False,
) -> subprocess.CompletedProcess:
    completed = subprocess.run(
        [str(arg) for arg in args],
        cwd=str(cwd) if cwd is not None else None,
        input=input_bytes,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        env=env,
        check=False,
    )
    if check and completed.returncode != 0:
        raise RuntimeError(
            f"command failed ({completed.returncode}): {' '.join(str(a) for a in args)}\n"
            + completed.stdout.decode("utf-8", "replace")
        )
    return completed


def tool_version(args: list[str] | tuple[str, ...]) -> dict[str, Any]:
    try:
        completed = run_command(args)
        first = completed.stdout.decode("utf-8", "replace").strip().splitlines()
        return {
            "command": list(args),
            "exit_code": completed.returncode,
            "version": first[0] if first else "",
        }
    except FileNotFoundError as exc:
        return {"command": list(args), "exit_code": None, "version": f"not found: {exc}"}


def parse_version_gni(path: Path) -> dict[str, str]:
    values: dict[str, str] = {}
    if not path.is_file():
        return values
    text = path.read_text(encoding="utf-8", errors="replace")
    for key in (
        "sdk_version",
        "api_version",
        "release_type",
        "meta_version",
        "platform_version",
    ):
        match = re.search(rf"^\s*{key}\s*=\s*\"([^\"]*)\"", text, re.M)
        if match:
            values[key] = match.group(1)
    return values


def detect_ohos_tree(source: Path) -> dict[str, Any]:
    version_gni = source / "build/version.gni"
    info: dict[str, Any] = {
        "source_root": str(source),
        "version_gni": str(version_gni) if version_gni.is_file() else None,
        "version_gni_sha256": sha256_file(version_gni) if version_gni.is_file() else None,
        "version_gni_values": parse_version_gni(version_gni),
    }
    values = info["version_gni_values"]
    if values.get("sdk_version"):
        info["declared"] = (
            f"OpenHarmony {values.get('sdk_version')} "
            f"(API {values.get('api_version', '?')}, {values.get('release_type', '?')})"
        )
    else:
        info["declared"] = ""
    # git describe is best-effort and bounded; ~/ohos is a repo checkout.
    git = shutil.which("git")
    liteos = source / "kernel/liteos_m"
    if git and (liteos / ".git").exists():
        try:
            completed = subprocess.run(
                [git, "-C", str(liteos), "describe", "--tags", "--always"],
                stdout=subprocess.PIPE,
                stderr=subprocess.DEVNULL,
                timeout=10,
                check=False,
            )
            if completed.returncode == 0:
                info["liteos_m_git_describe"] = completed.stdout.decode(
                    "utf-8", "replace"
                ).strip()
        except (subprocess.TimeoutExpired, OSError):
            pass
    return info


def parse_patch_targets(patch_bytes: bytes) -> list[str]:
    targets: list[str] = []
    text = patch_bytes.decode("utf-8", errors="replace")
    for line in text.splitlines():
        match = re.match(r"^(?:---|\+\+\+)\s+(?:[ab]/)?([^\t\r\n]+)", line)
        if not match:
            continue
        candidate = match.group(1).strip().strip('"')
        if candidate.startswith("/dev/null"):
            continue
        if candidate.startswith("a/") or candidate.startswith("b/"):
            candidate = candidate[2:]
        if candidate and candidate not in targets:
            targets.append(candidate)
    return targets


def validate_patch_relpath(rel: str) -> None:
    if not rel or rel.startswith("/") or ".." in Path(rel).parts:
        raise ValueError(f"unsafe patch target path: {rel!r}")
    if not rel.startswith(PATCH_TARGET_PREFIXES):
        raise ValueError(f"patch target must be under device/ or vendor/: {rel!r}")


def list_patch_files(patch_dir: Path) -> list[Path]:
    if not patch_dir.is_dir():
        raise FileNotFoundError(f"patch directory not found: {patch_dir}")
    patches: list[tuple[int, Path]] = []
    seen: set[int] = set()
    for path in sorted(patch_dir.iterdir(), key=lambda p: p.name):
        if not path.is_file() or path.suffix != ".patch":
            continue
        match = re.match(r"^(\d{4})-[A-Za-z0-9._-]+\.patch$", path.name)
        if not match:
            raise ValueError(
                f"patch file must be named NNNN-name.patch: {path.name!r}"
            )
        number = int(match.group(1))
        if number in seen:
            raise ValueError(f"duplicate patch sequence number {number:04d}")
        seen.add(number)
        patches.append((number, path))
    patches.sort(key=lambda item: (item[0], item[1].name))
    if not patches:
        raise FileNotFoundError(f"no NNNN-*.patch files in {patch_dir}")
    return [path for _, path in patches]


def canonical_digest(parts: dict[str, Any]) -> str:
    payload = json.dumps(parts, ensure_ascii=False, sort_keys=True, separators=(",", ":"))
    return sha256_bytes(payload.encode("utf-8"))


def git_revision(path: Path) -> str | None:
    git = shutil.which("git")
    if not git or not (path / ".git").exists():
        return None
    try:
        completed = subprocess.run(
            [git, "-C", str(path), "rev-parse", "HEAD"],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            timeout=10,
            check=False,
        )
        if completed.returncode == 0:
            return completed.stdout.decode("ascii", "replace").strip()
    except (subprocess.TimeoutExpired, OSError):
        pass
    return None
