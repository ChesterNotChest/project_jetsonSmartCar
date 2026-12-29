"""UTF-8 JSON route loading and crash-safe atomic saving."""

from __future__ import annotations

from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import tempfile
import time
from typing import Any, Callable, Optional

from .route_model import Route, RouteValidationError


class FileStoreError(Exception):
    """Filesystem error with stable code and path."""

    def __init__(self, code: str, message: str, path: Optional[str] = None) -> None:
        self.code = code
        self.message = message
        self.path = str(path) if path is not None else None
        suffix = f" [{self.path}]" if self.path else ""
        super().__init__(f"{code}: {message}{suffix}")


@dataclass(frozen=True)
class SaveResult:
    path: str
    sha256: str
    size: int
    bytes_written: int


def atomic_write_text(
    path: os.PathLike[str] | str,
    text: str,
    *,
    prefix: Optional[str] = None,
    suffix: str = ".tmp",
    replace_func: Optional[Callable[[Any, Any], Any]] = None,
    fsync_func: Optional[Callable[[int], None]] = None,
) -> SaveResult:
    """Write *text* to *path* atomically.

    A temporary file is created in the target directory, written, flushed,
    fsynced and closed before ``os.replace`` swaps it into place.  On any
    failure the temporary file is removed and the old target stays intact.
    """
    target = Path(path)
    parent = target.parent
    if not str(target):
        raise FileStoreError("SAVE_FAILED", "目标路径为空", path)
    if parent.exists() and not parent.is_dir():
        raise FileStoreError("SAVE_FAILED", "目标父路径不是目录", path)
    if not parent.exists():
        raise FileStoreError("SAVE_FAILED", "目标目录不存在", path)
    if target.exists() and target.is_dir():
        raise FileStoreError("SAVE_FAILED", "目标路径是目录", path)

    encoded = text.encode("utf-8")
    sha = hashlib.sha256(encoded).hexdigest()
    temp_path: Optional[str] = None
    tmp_file = None
    try:
        name_prefix = prefix if prefix is not None else f".{target.name}."
        tmp_file = tempfile.NamedTemporaryFile(
            mode="w",
            encoding="utf-8",
            newline="\n",
            delete=False,
            dir=str(parent),
            prefix=name_prefix,
            suffix=suffix,
        )
        temp_path = tmp_file.name
        tmp_file.write(text)
        tmp_file.flush()
        (fsync_func or os.fsync)(tmp_file.fileno())
        tmp_file.close()
        tmp_file = None
        # Windows readers can temporarily hold the destination without FILE_SHARE_DELETE.
        replace = replace_func or os.replace
        for delay in (0.01, 0.02, 0.04, 0.08, 0.16, None):
            try:
                replace(temp_path, str(target))
                break
            except OSError as exc:
                if delay is None or getattr(exc, "winerror", None) not in (5, 32, 33):
                    raise
                time.sleep(delay)
        temp_path = None
    except FileStoreError:
        raise
    except Exception as exc:  # noqa: BLE001 - map all IO failures to SAVE_FAILED
        if tmp_file is not None:
            try:
                tmp_file.close()
            except Exception:  # pragma: no cover - best effort cleanup
                pass
        raise FileStoreError("SAVE_FAILED", f"原子保存失败：{exc}", path) from exc
    finally:
        if temp_path is not None:
            try:
                os.unlink(temp_path)
            except OSError:
                pass
    return SaveResult(
        path=str(target),
        sha256=sha,
        size=len(text),
        bytes_written=len(encoded),
    )


def save_route_atomic(
    path: os.PathLike[str] | str,
    route: Route,
    *,
    replace_func: Optional[Callable[[Any, Any], Any]] = None,
    fsync_func: Optional[Callable[[int], None]] = None,
) -> SaveResult:
    """Validate *route*, serialize UTF-8 JSON and atomically replace *path*."""
    # Validate and serialize before touching the filesystem so a bad route
    # never disturbs an existing file.
    text = route.to_json_text()
    return atomic_write_text(
        path,
        text,
        prefix=f".{Path(path).name}.",
        suffix=".tmp",
        replace_func=replace_func,
        fsync_func=fsync_func,
    )


def save_json_atomic(
    path: os.PathLike[str] | str,
    data: Any,
    *,
    replace_func: Optional[Callable[[Any, Any], Any]] = None,
    fsync_func: Optional[Callable[[int], None]] = None,
) -> SaveResult:
    text = json.dumps(data, ensure_ascii=False, indent=2) + "\n"
    return atomic_write_text(
        path,
        text,
        prefix=f".{Path(path).name}.",
        suffix=".tmp",
        replace_func=replace_func,
        fsync_func=fsync_func,
    )


def load_route(path: os.PathLike[str] | str) -> Route:
    target = Path(path)
    try:
        raw = target.read_bytes()
    except OSError as exc:
        raise FileStoreError("READ_FAILED", f"读取路线文件失败：{exc}", path) from exc
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise RouteValidationError(
            "BAD_JSON", "$", f"文件不是有效 UTF-8：{exc}"
        ) from exc
    route = Route.from_json_text(text)
    return route


def route_file_sha256(path: os.PathLike[str] | str) -> str:
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()
