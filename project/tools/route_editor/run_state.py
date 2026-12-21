"""Local run state persisted across UI restarts.

Default path: ``%LOCALAPPDATA%\\RouteEditor\\last_run.json`` on Windows.
The ``ROUTE_EDITOR_STATE_DIR`` environment variable overrides the directory.
"""

from __future__ import annotations

from dataclasses import dataclass, field
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import secrets
from typing import Any, Optional

from .file_store import FileStoreError, SaveResult, atomic_write_text
from .protocol import MAX_UINT32, ZERO_SESSION, format_session

STATE_VERSION = 1
STATE_FILENAME = "last_run.json"


class RunStateError(Exception):
    def __init__(self, code: str, message: str) -> None:
        self.code = code
        self.message = message
        super().__init__(f"{code}: {message}")


def default_state_dir() -> Path:
    override = os.environ.get("ROUTE_EDITOR_STATE_DIR")
    if override:
        return Path(override)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        return Path(local) / "RouteEditor"
    return Path.home() / ".local" / "share" / "RouteEditor"


def default_state_path() -> Path:
    return default_state_dir() / STATE_FILENAME


def generate_session_token() -> str:
    while True:
        value = secrets.randbits(64)
        if value != 0:
            return format_session(value)


def _require_int(value: Any, name: str, minimum: int, maximum: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        raise RunStateError("STATE_INVALID", f"{name} 必须为整数")
    if not minimum <= value <= maximum:
        raise RunStateError("STATE_INVALID", f"{name} 超出范围 {minimum}..{maximum}")
    return value


@dataclass
class RunState:
    state_version: int = STATE_VERSION
    session_token: str = ZERO_SESSION
    request_counter: int = 1
    route_id: int = 0
    run_id: int = 0
    last_request: Optional[dict[str, Any]] = None
    last_response: Optional[dict[str, Any]] = None
    route_path: Optional[str] = None
    calibration_path: Optional[str] = None
    updated_at: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "state_version": self.state_version,
            "session_token": self.session_token,
            "request_counter": self.request_counter,
            "route_id": self.route_id,
            "run_id": self.run_id,
            "last_request": self.last_request,
            "last_response": self.last_response,
            "route_path": self.route_path,
            "calibration_path": self.calibration_path,
            "updated_at": self.updated_at,
        }

    @classmethod
    def from_dict(cls, data: Any) -> "RunState":
        if not isinstance(data, dict):
            raise RunStateError("STATE_INVALID", "状态文件顶层必须为对象")
        version = data.get("state_version", STATE_VERSION)
        if version != STATE_VERSION:
            raise RunStateError(
                "STATE_INVALID", f"不支持的状态版本 {version!r}"
            )
        token_raw = data.get("session_token", ZERO_SESSION)
        if not isinstance(token_raw, str):
            raise RunStateError("STATE_INVALID", "session_token 必须为字符串")
        try:
            token = format_session(token_raw)
        except Exception as exc:  # noqa: BLE001
            raise RunStateError("STATE_INVALID", "session_token 格式非法") from exc
        request_counter = _require_int(
            data.get("request_counter", 1), "request_counter", 1, MAX_UINT32 + 1
        )
        route_id = _require_int(data.get("route_id", 0), "route_id", 0, MAX_UINT32)
        run_id = _require_int(data.get("run_id", 0), "run_id", 0, MAX_UINT32)
        last_request = data.get("last_request")
        if last_request is not None and not isinstance(last_request, dict):
            raise RunStateError("STATE_INVALID", "last_request 必须为对象或 null")
        last_response = data.get("last_response")
        if last_response is not None and not isinstance(last_response, dict):
            raise RunStateError("STATE_INVALID", "last_response 必须为对象或 null")
        route_path = data.get("route_path")
        if route_path is not None and not isinstance(route_path, str):
            raise RunStateError("STATE_INVALID", "route_path 必须为字符串或 null")
        calibration_path = data.get("calibration_path")
        if calibration_path is not None and not isinstance(calibration_path, str):
            raise RunStateError("STATE_INVALID", "calibration_path 必须为字符串或 null")
        updated_at = data.get("updated_at", "")
        if not isinstance(updated_at, str):
            raise RunStateError("STATE_INVALID", "updated_at 必须为字符串")
        return cls(
            state_version=version,
            session_token=token,
            request_counter=request_counter,
            route_id=route_id,
            run_id=run_id,
            last_request=last_request,
            last_response=last_response,
            route_path=route_path,
            calibration_path=calibration_path,
            updated_at=updated_at,
        )

    # ------------------------------------------------------------------
    # Monotonic allocation helpers
    # ------------------------------------------------------------------
    def allocate_request(self) -> int:
        if self.request_counter < 1:
            self.request_counter = 1
        if self.request_counter > MAX_UINT32:
            raise RunStateError(
                "ID_EXHAUSTED", "请求号已用尽，需要复位 MCU 并重新绑定会话"
            )
        value = self.request_counter
        self.request_counter = value + 1
        return value

    def allocate_route_id(self) -> int:
        if self.route_id >= MAX_UINT32:
            raise RunStateError(
                "ID_EXHAUSTED", "route_id 已用尽，需要复位 MCU 并重新绑定会话"
            )
        self.route_id += 1
        return self.route_id

    def allocate_run_id(self) -> int:
        if self.run_id >= MAX_UINT32:
            raise RunStateError(
                "ID_EXHAUSTED", "run_id 已用尽，需要复位 MCU 并重新绑定会话"
            )
        self.run_id += 1
        return self.run_id

    def reset_for_new_mcu(self, keep_paths: bool = True) -> None:
        """Clear session/run associations after MCU reboot detection.

        ``request_counter`` is deliberately NOT reset: the zero-session STATUS
        probe that discovered the reboot already consumed a request id in the
        MCU power-cycle high-water mark (including the real C route_service),
        so the following OPEN must continue strictly above both the probe id
        and any persisted counter.
        """
        self.session_token = ZERO_SESSION
        self.route_id = 0
        self.run_id = 0
        self.last_request = None
        self.last_response = None
        if not keep_paths:
            self.route_path = None
            self.calibration_path = None


class RunStateStore:
    def __init__(self, path: os.PathLike[str] | str | None = None) -> None:
        self.path = Path(path) if path is not None else default_state_path()

    def load(self) -> RunState:
        if not self.path.exists():
            return RunState()
        try:
            raw = self.path.read_text(encoding="utf-8")
            data = json.loads(raw)
        except (OSError, UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise RunStateError("STATE_INVALID", f"读取状态文件失败：{exc}") from exc
        state = RunState.from_dict(data)
        return state

    def save(self, state: RunState) -> SaveResult:
        state.state_version = STATE_VERSION
        state.updated_at = datetime.now(timezone.utc).strftime(
            "%Y-%m-%dT%H:%M:%SZ"
        )
        try:
            self.path.parent.mkdir(parents=True, exist_ok=True)
            return atomic_write_text(
                self.path,
                json.dumps(state.to_dict(), ensure_ascii=False, indent=2) + "\n",
                prefix=f".{self.path.name}.",
                suffix=".tmp",
            )
        except FileStoreError as exc:
            raise RunStateError("STATE_SAVE_FAILED", str(exc)) from exc
        except OSError as exc:
            raise RunStateError("STATE_SAVE_FAILED", f"写入状态文件失败：{exc}") from exc
