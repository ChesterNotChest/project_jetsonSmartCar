"""Session, route upload/execute, result paging and calibration workflows.

All blocking serial work happens here; the Tk UI submits these methods to a
single background worker thread.  Tests drive the controller synchronously
with a real :class:`SerialClient` over the in-memory simulator transport.
"""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass, field
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import re
import threading
from typing import Any, Callable, Optional, Sequence, Union

from . import calibration as cal_mod
from .calibration import (
    Calibration,
    CalibrationValidationError,
    build_upload_actions,
    compare_get_readback,
    load_calibration,
    parse_calibrate_ok,
    parse_check_payload,
    parse_diag_payload,
    parse_get_status,
    parse_get_test,
    save_calibration_atomic,
)
from .file_store import (
    FileStoreError,
    SaveResult,
    atomic_write_text,
    load_route,
    save_route_atomic,
)
from .protocol import (
    Frame,
    MAX_UINT32,
    ProtocolError,
    ZERO_SESSION,
    encode_frame,
    format_session,
    parse_int,
    parse_route_crc,
    parse_uint,
)
from .route_model import Route, RouteValidationError, POLICY_TO_PROTOCOL, VALID_POLICIES
from .run_state import (
    RunState,
    RunStateError,
    RunStateStore,
    ZERO_SESSION as STATE_ZERO_SESSION,
    generate_session_token,
)
from .serial_client import (
    MockTransport,
    PyserialTransport,
    RequestResult,
    SerialClient,
    SerialClientError,
    TransportError,
)


class ControllerError(Exception):
    def __init__(
        self,
        code: str,
        message: str = "",
        *,
        stage: str = "",
        details: Any = None,
    ) -> None:
        self.code = code
        self.message = message or code
        self.stage = stage
        self.details = details
        stage_part = f"[{stage}] " if stage else ""
        super().__init__(f"{stage_part}{code}: {self.message}")


@dataclass
class StatusInfo:
    state: str = "idle"
    route_id: int = 0
    run_id: int = 0
    point_index: int = -1
    countdown_ms: int = 0
    fault: str = "NONE"
    calibrated: int = 0
    session_token: str = ZERO_SESSION
    updated_at: str = ""

    @property
    def faulted(self) -> bool:
        return self.state == "fault" or self.fault != "NONE"

    def to_dict(self) -> dict[str, Any]:
        return {
            "state": self.state,
            "route_id": self.route_id,
            "run_id": self.run_id,
            "point_index": self.point_index,
            "countdown_ms": self.countdown_ms,
            "fault": self.fault,
            "calibrated": self.calibrated,
            "session_token": self.session_token,
        }


@dataclass
class ExecutionOutcome:
    accepted: bool
    route_id: int
    run_id: int
    state: str = "idle"
    countdown_ms: int = 0
    persisted: bool = True
    message: str = ""
    via_status_fallback: bool = False


@dataclass
class CalibrationStatusInfo:
    cal_ver: int = 0
    complete: int = 0
    calibrated: int = 0
    verified_mask: int = 0
    fault: str = "NONE"

    def to_dict(self) -> dict[str, Any]:
        return {
            "cal_ver": self.cal_ver,
            "complete": self.complete,
            "calibrated": self.calibrated,
            "verified_mask": self.verified_mask,
            "fault": self.fault,
        }


@dataclass
class CalibrationUploadResult:
    success: bool
    calibrated: int = 0
    complete: int = 0
    verified_mask: int = 0
    mismatches: list[dict[str, str]] = field(default_factory=list)
    error: Optional[str] = None
    message: str = ""
    flash_saved: bool = False
    flash_error: Optional[str] = None
    checked: bool = False
    status: Optional[CalibrationStatusInfo] = None
    flash_generation: Optional[int] = None


@dataclass
class ResultSummary:
    state: str
    fault: str
    reached_count: int
    sample_count: int
    trace_count: int
    records_truncated: int
    trace_interval_ms: int
    rx_overflow: int
    tx_dropped: int
    max_control_interval_us: int
    calibration_version: int

    @classmethod
    def from_fields(cls, fields: Sequence[str]) -> "ResultSummary":
        if len(fields) < 11:
            raise ControllerError(
                "BAD_FRAME", f"SUMMARY 字段不足：{len(fields)}", stage="RESULT"
            )
        return cls(
            state=fields[0],
            fault=fields[1],
            reached_count=_parse_field_int(fields[2], "reached_count"),
            sample_count=_parse_field_int(fields[3], "sample_count"),
            trace_count=_parse_field_int(fields[4], "trace_count"),
            records_truncated=_parse_field_int(fields[5], "records_truncated"),
            trace_interval_ms=_parse_field_int(fields[6], "trace_interval_ms"),
            rx_overflow=_parse_field_int(fields[7], "rx_overflow"),
            tx_dropped=_parse_field_int(fields[8], "tx_dropped"),
            max_control_interval_us=_parse_field_int(
                fields[9], "max_control_interval_us"
            ),
            calibration_version=_parse_field_int(fields[10], "calibration_version"),
        )

    def to_dict(self) -> dict[str, Any]:
        return dict(self.__dict__)


@dataclass
class SampleRecord:
    point_index: int
    timestamp_ms: int
    x_mm: int
    y_mm: int
    heading_mdeg: int
    gas_adc: int
    gas_permille: int
    gas_quality: str
    pm_adc: int
    pm_course_milli: int
    pm_quality: str

    @classmethod
    def from_fields(cls, fields: Sequence[str]) -> "SampleRecord":
        if len(fields) < 11:
            raise ControllerError(
                "BAD_FRAME", f"SAMPLES 字段不足：{len(fields)}", stage="RESULT"
            )
        return cls(
            point_index=_parse_field_int(fields[0], "point_index"),
            timestamp_ms=_parse_field_int(fields[1], "timestamp_ms"),
            x_mm=_parse_field_int(fields[2], "x_mm"),
            y_mm=_parse_field_int(fields[3], "y_mm"),
            heading_mdeg=_parse_field_int(fields[4], "heading_mdeg"),
            gas_adc=_parse_field_int(fields[5], "gas_adc"),
            gas_permille=_parse_field_int(fields[6], "gas_permille"),
            gas_quality=fields[7],
            pm_adc=_parse_field_int(fields[8], "pm_adc"),
            pm_course_milli=_parse_field_int(fields[9], "pm_course_milli"),
            pm_quality=fields[10],
        )

    @property
    def gas_percent(self) -> Optional[float]:
        if self.gas_permille < 0:
            return None
        return self.gas_permille / 10.0

    @property
    def pm_ug_m3(self) -> Optional[float]:
        if self.pm_course_milli == -1:
            return None
        return self.pm_course_milli / 1000.0

    @property
    def formula_text(self) -> str:
        return (
            "MQ2_ADC_RATIO_V1: gas_permille=(raw_adc*1000+2047)//4095 (/10 %) | "
            "PM25_COURSE_V1: pm_course_milli=170*raw_adc-100 (/1000 µg/m³) | "
            "course_uncalibrated"
        )

    def to_dict(self) -> dict[str, Any]:
        d = dict(self.__dict__)
        d["gas_percent"] = self.gas_percent
        d["pm_ug_m3"] = self.pm_ug_m3
        return d


@dataclass
class TracePoint:
    timestamp_ms: int
    x_mm: int
    y_mm: int
    heading_mdeg: int

    @classmethod
    def from_fields(cls, fields: Sequence[str]) -> "TracePoint":
        if len(fields) < 4:
            raise ControllerError(
                "BAD_FRAME", f"TRACE 字段不足：{len(fields)}", stage="RESULT"
            )
        return cls(
            timestamp_ms=_parse_field_int(fields[0], "timestamp_ms"),
            x_mm=_parse_field_int(fields[1], "x_mm"),
            y_mm=_parse_field_int(fields[2], "y_mm"),
            heading_mdeg=_parse_field_int(fields[3], "heading_mdeg"),
        )

    def to_dict(self) -> dict[str, Any]:
        return dict(self.__dict__)


@dataclass
class ResultSnapshot:
    run_id: int
    summary: ResultSummary
    samples: list[SampleRecord]
    trace: list[TracePoint]
    fetched_at: str = ""

    def to_dict(self) -> dict[str, Any]:
        return {
            "run_id": self.run_id,
            "summary": self.summary.to_dict(),
            "samples": [s.to_dict() for s in self.samples],
            "trace": [t.to_dict() for t in self.trace],
            "fetched_at": self.fetched_at,
        }


@dataclass
class TestStatus:
    state: str = "IDLE"
    test_action: str = "NONE"
    wheel: int = -1
    duration_ms: int = 0
    elapsed_ms: int = 0
    enc_fl: int = 0
    enc_fr: int = 0
    enc_rl: int = 0
    enc_rr: int = 0
    distance_mm: int = 0
    heading_delta_mdeg: int = 0
    fault: str = "NONE"

    @classmethod
    def from_payload(cls, payload: Sequence[str]) -> "TestStatus":
        d = parse_get_test(payload)
        return cls(**d)

    def to_dict(self) -> dict[str, Any]:
        return dict(self.__dict__)

    @property
    def running(self) -> bool:
        return self.state in ("RUNNING", "ACCEPTED")

    @property
    def mean_speed_mm_s(self) -> Optional[float]:
        if self.test_action == "WHEEL" and self.elapsed_ms > 0:
            return round(self.distance_mm * 1000 / self.elapsed_ms, 1)
        return None


@dataclass
class LogEntry:
    timestamp: str
    level: str
    message: str

    def format(self) -> str:
        return f"{self.timestamp} [{self.level}] {self.message}"


class _ResultChanged(Exception):
    pass


def _parse_field_int(token: str, name: str) -> int:
    try:
        return parse_int(token, name)
    except ProtocolError as exc:
        raise ControllerError(exc.code, f"{name}: {exc.message}", stage="RESULT") from exc


def _utc_now() -> str:
    return datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


DIAGNOSTICS_SCHEMA_VERSION = 1
MAX_DIAGNOSTIC_FILES = 20


def default_diagnostics_dir() -> Path:
    """Return the discoverable local directory for automatic diagnostics."""
    override = os.environ.get("ROUTE_EDITOR_DEBUG_DIR")
    if override:
        return Path(override)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        return Path(local) / "RouteEditor" / "debug"
    return Path.home() / ".local" / "share" / "RouteEditor" / "debug"


def _safe_diagnostic_token(value: str, max_len: int = 32) -> str:
    cleaned = re.sub(r"[^A-Za-z0-9_.-]+", "_", str(value)).strip("._")
    return (cleaned or "failure")[:max_len]


def _is_plain_text_snapshot(
    stats: dict[str, Any],
    issues: list[dict[str, Any]],
    trace: list[dict[str, Any]],
) -> bool:
    """Identify readable non-protocol text without claiming a hardware cause."""
    if int(stats.get("frames", 0) or 0) != 0:
        return False
    for key in ("bad_crc", "overflow", "bad_session", "unsolicited"):
        if int(stats.get(key, 0) or 0) > 0:
            return False
    if issues:
        for issue in issues:
            if issue.get("code") != "BAD_FRAME":
                return False
            text = str(issue.get("text", "")).lstrip()
            if not text or text.startswith("@") or "@1|" in text:
                return False
            if not any(ch.isprintable() and not ch.isspace() for ch in text):
                return False
            if not any(ch.isalnum() for ch in text):
                return False
        return True
    rx_text = "".join(
        str(entry.get("text", ""))
        for entry in trace
        if entry.get("direction") == "RX"
    )
    stripped = rx_text.lstrip()
    if not stripped or stripped.startswith("@") or "@1|" in stripped:
        return False
    return any(ch.isalnum() for ch in stripped)


def _build_failure_observations(
    snapshot: dict[str, Any], error: Optional[ControllerError] = None
) -> list[dict[str, Any]]:
    stats = snapshot.get("stats")
    if not isinstance(stats, dict):
        stats = {}
    trace = snapshot.get("trace")
    if not isinstance(trace, list):
        trace = []
    issues = snapshot.get("recent_issues")
    if not isinstance(issues, list):
        issues = []

    observations: list[dict[str, Any]] = []

    def add(code: str, summary: str, **details: Any) -> None:
        item: dict[str, Any] = {"code": code, "summary": summary}
        item.update(details)
        observations.append(item)

    rx_bytes = int(stats.get("rx_bytes", 0) or 0)
    tx_frames = int(stats.get("tx_frames", 0) or 0)
    tx_bytes = int(stats.get("tx_bytes", 0) or 0)
    connects = int(stats.get("connects", 0) or 0)
    frames = int(stats.get("frames", 0) or 0)
    rx_frames = int(stats.get("rx_frames", 0) or 0)
    rx_events = int(stats.get("rx_events", 0) or 0)
    bad_crc = int(stats.get("bad_crc", 0) or 0)
    bad_frame = int(stats.get("bad_frame", 0) or 0)
    overflow = int(stats.get("overflow", 0) or 0)
    bad_session = int(stats.get("bad_session", 0) or 0)
    unsolicited = int(stats.get("unsolicited", 0) or 0)
    rx_err_frames = int(stats.get("rx_err_frames", 0) or 0)
    decode_errors = int(stats.get("decode_errors", 0) or 0)
    io_errors = int(stats.get("io_errors", 0) or 0)
    last_serial_error = snapshot.get("last_error") or snapshot.get(
        "last_disconnect_reason"
    )
    rx_trace = [
        entry for entry in trace if entry.get("direction") == "RX"
    ]

    if rx_bytes == 0 and tx_frames == 0 and connects == 0:
        add(
            "NO_SERIAL_IO",
            "串口尚未完成打开或尚未发生收发（TX 0 帧 / 0 字节，RX 0 字节）",
        )
    elif rx_bytes == 0:
        add(
            "ZERO_RX",
            f"收到 0 字节原始数据；已发送 {tx_frames} 帧 / {tx_bytes} 字节",
            tx_frames=tx_frames,
            tx_bytes=tx_bytes,
        )
    else:
        plain_text = _is_plain_text_snapshot(stats, issues, trace)
        preview = ""
        if issues:
            preview = str(issues[-1].get("text", ""))[:96]
        elif rx_trace:
            preview = str(rx_trace[-1].get("text", ""))[:96]
        if plain_text:
            add(
                "PLAIN_TEXT_RX",
                f"收到可读文本 {rx_bytes} 字节，未解析出 v1 协议帧；片段：{preview}",
                rx_bytes=rx_bytes,
                decoder_bad_frame=bad_frame,
                preview=preview,
            )
        if bad_crc > 0:
            add(
                "BAD_CRC_FRAMES",
                f"收到 {bad_crc} 个 CRC 校验失败的行帧",
                count=bad_crc,
            )
        if overflow > 0:
            add(
                "RX_OVERFLOW",
                f"接收缓冲区溢出或超长行 {overflow} 次",
                count=overflow,
            )
        if bad_frame > 0 and not plain_text:
            add(
                "BAD_FRAME_RX",
                f"收到 {bad_frame} 个无法解码为 v1 协议帧的行",
                count=bad_frame,
            )
        if decode_errors > 0:
            add(
                "DECODE_EXCEPTION",
                f"解码过程抛出异常 {decode_errors} 次：{last_serial_error or ''}".rstrip("："),
                count=decode_errors,
            )
        mismatch_reported = bad_session > 0 or unsolicited > 0
        if mismatch_reported:
            add(
                "RESPONSE_MISMATCH",
                f"会话不匹配 {bad_session} 次，未匹配待处理请求的帧 {unsolicited} 次",
                bad_session=bad_session,
                unsolicited=unsolicited,
            )
        if (
            error is not None
            and error.code in ("BAD_FRAME", "PROTOCOL_MISMATCH")
            and frames > 0
            and not mismatch_reported
        ):
            add(
                "RESPONSE_MISMATCH",
                f"已收到协议帧，但响应解析或匹配失败：{error.code}: {error.message}",
                bad_session=bad_session,
                unsolicited=unsolicited,
            )
        if rx_err_frames > 0:
            error_part = f"（{error.code}）" if error is not None else ""
            add(
                "ERROR_FRAME_RX",
                f"收到 MCU ERR 响应帧 {rx_err_frames} 个{error_part}",
                count=rx_err_frames,
            )
        if frames == 0 and not plain_text and not issues and not bad_crc:
            add(
                "RAW_RX_NO_COMPLETE_FRAME",
                f"收到原始字节 {rx_bytes} 字节，尚未组成完整 v1 帧；片段：{preview}",
                rx_bytes=rx_bytes,
            )
        elif (
            frames > 0
            and rx_frames == 0
            and rx_events > 0
            and bad_session == 0
            and unsolicited == 0
        ):
            add(
                "RX_EVENT_ONLY",
                f"仅收到 EVENT 帧 {rx_events} 个，未收到与请求匹配的响应",
                count=rx_events,
            )
    if io_errors > 0 or snapshot.get("last_disconnect_reason"):
        add(
            "IO_ERROR",
            f"串口读写异常 {io_errors} 次：{last_serial_error or ''}".rstrip("："),
            count=io_errors,
        )
    if not observations:
        if error is not None:
            add(
                "CONNECTION_FAILED",
                f"连接失败：{error.code}: {error.message}",
            )
        else:
            add("NO_OBSERVATION", "本次快照没有可归类的串口观察")
    return observations


class EditorController:
    """Testable orchestration layer used by the Tk application."""

    def __init__(
        self,
        *,
        client: Optional[SerialClient] = None,
        state_store: Optional[RunStateStore] = None,
        on_log: Optional[Callable[[LogEntry], None]] = None,
        on_notification: Optional[Callable[[str, dict[str, Any]], None]] = None,
        timeout: float = 1.0,
        max_retries: int = 3,
        auto_load_flash_on_connect: bool = True,
        debug_dir: Optional[Union[str, Path]] = None,
    ) -> None:
        self.client: Optional[SerialClient] = client
        self.state_store = state_store or RunStateStore()
        self.timeout = timeout
        self.max_retries = max_retries
        self.auto_load_flash_on_connect = auto_load_flash_on_connect
        self.debug_dir: Optional[Path] = (
            Path(debug_dir) if debug_dir is not None else None
        )
        self._on_log = on_log
        self._on_notification = on_notification
        self._log_lock = threading.RLock()
        self._logs: deque[LogEntry] = deque(maxlen=4000)
        self.session_log_path: Optional[Path] = None
        self._pending_test: Optional[tuple[str, tuple[str, ...]]] = None
        self._turn_samples: list[list[int]] = []
        self.turn_observation: Optional[tuple[int, int]] = None
        self._notifications: deque[tuple[str, dict[str, Any]]] = deque(maxlen=200)

        self.run_state = RunState()
        self.state_warning: Optional[str] = None
        self.connected = False
        self.bound = False
        self.port_label = ""
        self.session_token = ZERO_SESSION
        self.occupied_token: Optional[str] = None
        self.disconnect_reason: Optional[str] = None
        self.last_connection_failure: Optional[dict[str, Any]] = None
        self.last_diagnostics_path: Optional[str] = None
        self._last_serial_diagnostics: dict[str, Any] = {}

        self.route: Optional[Route] = None
        self.route_path: Optional[str] = None
        self.calibration: Optional[Calibration] = None
        self.calibration_path: Optional[str] = None
        self.status: Optional[StatusInfo] = None
        self.calibration_status = CalibrationStatusInfo()
        self.last_result: Optional[ResultSnapshot] = None
        self.last_test = TestStatus()
        self.board_calibration: dict[str, Any] = {}
        self.calibration_diag: dict[str, Any] = {}
        self.events: deque[Frame] = deque(maxlen=100)
        self.last_execution: Optional[ExecutionOutcome] = None
        self.last_calibration_upload: Optional[CalibrationUploadResult] = None
        self.upload_progress: str = ""

        self._load_state()

    # ------------------------------------------------------------------
    # Logging / notifications / state
    # ------------------------------------------------------------------
    def _log(self, level: str, message: str) -> LogEntry:
        entry = LogEntry(_utc_now(), level, message)
        warning = None
        with self._log_lock:
            self._logs.append(entry)
            if self.session_log_path:
                try:
                    with self.session_log_path.open("a", encoding="utf-8") as stream:
                        stream.write(re.sub(r"\b[A-Fa-f0-9]{16}\b", "<session>", entry.format()) + "\n")
                except OSError as exc:
                    self.session_log_path = None
                    warning = f"会话日志写入失败，仍可手动保存日志。{exc}"
        callback = self._on_log
        if callback is not None:
            try:
                callback(entry)
            except Exception:
                pass
        if warning:
            self._log("WARN", warning)
        return entry

    def get_log_entries(self) -> list[LogEntry]:
        with self._log_lock:
            return list(self._logs)

    def export_log_text(self) -> str:
        return "\n".join(entry.format() for entry in self.get_log_entries()) + "\n"

    def _notify(self, event: str, **data: Any) -> None:
        with self._log_lock:
            self._notifications.append((event, data))
        callback = self._on_notification
        if callback is not None:
            try:
                callback(event, data)
            except Exception:
                pass

    def drain_notifications(self) -> list[tuple[str, dict[str, Any]]]:
        with self._log_lock:
            items = list(self._notifications)
            self._notifications.clear()
            return items

    def _load_state(self) -> None:
        try:
            self.run_state = self.state_store.load()
        except RunStateError as exc:
            self.run_state = RunState()
            self.state_warning = str(exc)
            self._log("WARN", f"读取本地运行状态失败，回到空状态：{exc}")
        self.session_token = self.run_state.session_token
        self.route_path = self.run_state.route_path
        self.calibration_path = self.run_state.calibration_path

    def _save_state(self, *, required: bool = False, stage: str = "STATE") -> bool:
        try:
            self.state_store.save(self.run_state)
            return True
        except RunStateError as exc:
            self._log("ERROR", f"[{stage}] {exc.code}: {exc.message}")
            if required:
                raise ControllerError(
                    "STATE_SAVE_FAILED", str(exc), stage=stage
                ) from exc
            return False

    def _allocate_request(self) -> int:
        try:
            return self.run_state.allocate_request()
        except RunStateError as exc:
            raise ControllerError(exc.code, exc.message, stage="REQUEST") from exc

    # ------------------------------------------------------------------
    # Connection failure diagnostics
    # ------------------------------------------------------------------
    def _resolve_diagnostics_dir(self) -> Path:
        if self.debug_dir is not None:
            return Path(self.debug_dir)
        return default_diagnostics_dir()

    def _snapshot_serial_diagnostics(
        self, client: Optional[SerialClient]
    ) -> dict[str, Any]:
        if client is None:
            return {}
        error_text: Optional[str] = None
        try:
            snapshot = client.get_diagnostics()
            if isinstance(snapshot, dict):
                return snapshot
            error_text = "SerialClient.get_diagnostics 返回非字典"
        except Exception as exc:  # noqa: BLE001 - never mask original failure
            error_text = f"{type(exc).__name__}: {exc}"
        try:
            stats = dict(client.get_stats())
        except Exception as exc:  # noqa: BLE001
            stats = {}
            error_text = f"{error_text or ''}; get_stats: {type(exc).__name__}: {exc}"
        return {
            "connected": False,
            "stats": stats,
            "trace": [],
            "recent_issues": [],
            "last_error": f"采集串口诊断快照失败：{error_text or '未知错误'}",
            "last_disconnect_reason": None,
            "trace_limit": None,
            "trace_entry_bytes_limit": None,
            "trace_dropped": int(stats.get("trace_dropped", 0) or 0),
        }

    def _capture_connection_failure(
        self,
        error: ControllerError,
        snapshot: dict[str, Any],
        port_label: str,
    ) -> dict[str, Any]:
        stats = snapshot.get("stats")
        if not isinstance(stats, dict):
            stats = {}
        trace = snapshot.get("trace")
        if not isinstance(trace, list):
            trace = []
        issues = snapshot.get("recent_issues")
        if not isinstance(issues, list):
            issues = []
        observations = _build_failure_observations(snapshot, error)
        failure: dict[str, Any] = {
            "timestamp": _utc_now(),
            "port": port_label or self.port_label or "",
            "code": error.code,
            "message": error.message,
            "stage": error.stage,
            "error": f"{error.code}: {error.message}",
            "session_token": self.session_token,
            "request": (
                dict(self.run_state.last_request)
                if isinstance(self.run_state.last_request, dict)
                else None
            ),
            "response": (
                dict(self.run_state.last_response)
                if isinstance(self.run_state.last_response, dict)
                else None
            ),
            "serial": dict(stats),
            "serial_trace": [dict(entry) for entry in trace],
            "serial_issues": [dict(entry) for entry in issues],
            "last_error": snapshot.get("last_error")
            or snapshot.get("last_disconnect_reason"),
            "observations": observations,
            "observation_codes": [item["code"] for item in observations],
            "observation_summary": "；".join(
                str(item.get("summary", "")) for item in observations
            ),
            "diagnostic_path": None,
            "diagnostic_attempt_path": None,
            "diagnostic_save_error": None,
        }
        return failure

    def _prune_diagnostic_files(
        self, directory: Path, keep_limit: int = MAX_DIAGNOSTIC_FILES
    ) -> None:
        try:
            files = sorted(
                directory.glob("serial_failure_*.json"),
                key=lambda item: item.name,
            )
            excess = len(files) - keep_limit
            for old in files[: max(0, excess)]:
                try:
                    old.unlink()
                except OSError:
                    pass
        except Exception:
            pass

    def _write_connection_failure_diagnostics(
        self,
        failure: dict[str, Any],
        error: ControllerError,
        port_label: str,
    ) -> None:
        directory = self._resolve_diagnostics_dir()
        stamp = datetime.now(timezone.utc).strftime("%Y%m%d_%H%M%S_%f")
        port_part = _safe_diagnostic_token(
            port_label or self.port_label or "port", 16
        )
        code_part = _safe_diagnostic_token(error.code, 24)
        raw_target = (
            directory
            / f"serial_failure_{stamp}_{port_part}_{code_part}.json"
        )
        failure["diagnostic_attempt_path"] = str(raw_target)
        try:
            target = raw_target.resolve()
            failure["diagnostic_attempt_path"] = str(target)
            failure["diagnostic_path"] = str(target)
            failure["diagnostic_save_error"] = None
            target.parent.mkdir(parents=True, exist_ok=True)
            payload = {
                "schema_version": DIAGNOSTICS_SCHEMA_VERSION,
                "written_at": _utc_now(),
                "failure": failure,
                "controller": self._diagnostic_context(),
            }
            text = (
                json.dumps(payload, ensure_ascii=False, indent=2, default=str)
                + "\n"
            )
            atomic_write_text(
                target,
                text,
                prefix=f".{target.name}.",
                suffix=".tmp",
            )
        except Exception as exc:  # noqa: BLE001 - archive failure is non-fatal
            failure["diagnostic_path"] = None
            failure["diagnostic_save_error"] = f"{type(exc).__name__}: {exc}"
            return
        self._prune_diagnostic_files(target.parent)

    def _record_connection_failure_safely(
        self,
        error: ControllerError,
        snapshot: dict[str, Any],
        port_label: str,
    ) -> None:
        try:
            failure = self._capture_connection_failure(
                error, snapshot, port_label
            )
            self.last_connection_failure = failure
            self._write_connection_failure_diagnostics(
                failure, error, port_label
            )
        except Exception as exc:  # noqa: BLE001 - never replace original error
            try:
                self._log(
                    "WARN",
                    f"[DIAG] 连接失败诊断处理失败：{type(exc).__name__}: {exc}；"
                    f"原始错误：{error.code}: {error.message}",
                )
            except Exception:
                pass
            return
        path = failure.get("diagnostic_path")
        if path:
            self.last_diagnostics_path = str(path)
            self._log("INFO", f"[DIAG] 连接失败诊断 JSON 已保存：{path}")
        else:
            attempt = failure.get("diagnostic_attempt_path") or ""
            save_error = failure.get("diagnostic_save_error") or "未知错误"
            self.last_diagnostics_path = None
            self._log(
                "WARN",
                f"[DIAG] 连接失败诊断 JSON 保存失败（目标：{attempt}）："
                f"{save_error}；原始错误：{error.code}: {error.message}",
            )

    # ------------------------------------------------------------------
    # Connection / handshake
    # ------------------------------------------------------------------
    def connect_transport(
        self,
        transport: Any,
        *,
        port_label: str = "MOCK",
        serial_factory: Optional[Callable[..., object]] = None,
    ) -> StatusInfo:
        self.disconnect(silent=True)
        self._pending_test = None
        self.turn_observation = None
        self.session_log_path = None
        directory = self.state_store.path.parent / "logs"
        if port_label in ("MOCK", "FAKE"):
            directory = directory / "mock"
        try:
            directory.mkdir(parents=True, exist_ok=True)
            stamp = datetime.now(timezone.utc).strftime("%Y%m%d_%H%M%S_%f")
            self.session_log_path = directory / f"session_{stamp}_{_safe_diagnostic_token(port_label)}.log"
            self._log("INFO", f"会话日志 {self.session_log_path}")
        except OSError as exc:
            self._log("WARN", f"会话日志目录创建失败，仍可手动保存日志。{exc}")
        self._load_state()
        self.disconnect_reason = None
        client = SerialClient(
            transport=transport,
            port=None,
            timeout=self.timeout,
            max_retries=self.max_retries,
            request_id_provider=self._allocate_request,
            on_event=self._on_client_event,
            on_disconnect=self._on_client_disconnect,
            serial_factory=serial_factory,
        )
        self.client = client
        try:
            client.open()
        except Exception as exc:  # noqa: BLE001 - release port on any open failure
            snapshot = self._snapshot_serial_diagnostics(client)
            self.disconnect(silent=True)
            code = getattr(exc, "code", "OPEN_FAILED")
            error = ControllerError(code, str(exc), stage="CONNECT")
            self._log("ERROR", f"[CONNECT] {code}: {exc}")
            self._record_connection_failure_safely(
                error, snapshot, port_label
            )
            raise error from exc
        self.connected = True
        self.port_label = port_label
        self._log("INFO", f"已打开端口 {port_label}（115200 8N1，无流控，DTR/RTS=False）")
        self._notify("connected", port=port_label)
        try:
            return self._handshake()
        except Exception as exc:  # noqa: BLE001 - any handshake failure releases port
            # Capture the full client diagnostics BEFORE closing the client /
            # releasing the port, then close and retain the failure snapshot.
            snapshot = self._snapshot_serial_diagnostics(client)
            # Close the client/transport and clear transient connection flags,
            # but keep local session/run state so an immediate reconnect can
            # resume the same token/session watermark.
            self.disconnect(silent=True)
            if isinstance(exc, ControllerError):
                error = exc
            else:
                error = ControllerError(
                    "HANDSHAKE_FAILED",
                    f"{type(exc).__name__}: {exc}",
                    stage="HANDSHAKE",
                )
            self._log(
                "ERROR",
                f"[{error.stage or 'HANDSHAKE'}] {error.code}: {error.message}",
            )
            self._notify(
                "error",
                code=error.code,
                message=error.message,
                stage=error.stage,
            )
            self._record_connection_failure_safely(
                error, snapshot, port_label
            )
            if isinstance(exc, ControllerError):
                raise
            raise error from exc

    def connect_port(
        self,
        port: str,
        *,
        serial_factory: Optional[Callable[..., object]] = None,
    ) -> StatusInfo:
        transport = PyserialTransport(
            port, serial_factory=serial_factory
        )
        return self.connect_transport(
            transport, port_label=port, serial_factory=serial_factory
        )

    def connect_mock(
        self,
        mcu: Any,
        *,
        fragment_size: Optional[int] = None,
    ) -> StatusInfo:
        from .mock_mcu import MockMcuTransport

        transport = MockMcuTransport(mcu, fragment_size=fragment_size)
        return self.connect_transport(transport, port_label="MOCK")

    def disconnect(self, *, silent: bool = False) -> None:
        client = self.client
        if client is not None:
            snapshot = self._snapshot_serial_diagnostics(client)
            if snapshot:
                self._last_serial_diagnostics = snapshot
        self.client = None
        self.connected = False
        self.bound = False
        if client is not None:
            try:
                client.close()
            except Exception:
                pass
        if not silent:
            self._log("INFO", "串口连接已关闭，端口已释放")
            self._notify("disconnected")

    def _on_client_disconnect(self, message: str) -> None:
        self.connected = False
        self.disconnect_reason = message
        self._log("ERROR", f"[SERIAL] DISCONNECTED: {message}")
        self._notify("disconnected", message=message)

    def _on_client_event(self, frame: Frame) -> None:
        self.events.append(frame)
        self._notify("event", fields=list(frame.fields))

    def _client_required(self) -> SerialClient:
        if self.client is None or not self.connected or not self.client.is_connected:
            raise ControllerError("NOT_CONNECTED", "串口未连接", stage="CONNECT")
        return self.client

    def _bound_required(self) -> SerialClient:
        client = self._client_required()
        if not self.bound:
            if self.occupied_token:
                raise ControllerError(
                    "SESSION_BUSY",
                    f"其他客户端占用会话 {self.occupied_token}",
                    stage="SESSION",
                )
            raise ControllerError("BAD_SESSION", "尚未绑定会话", stage="SESSION")
        return client

    def _send(
        self,
        verb: str,
        fields: Sequence[Union[str, int]] = (),
        *,
        session: Optional[str] = None,
        expected_session: Optional[str] = "auto",
        request_id: Optional[int] = None,
        timeout: Optional[float] = None,
        max_retries: Optional[int] = None,
        allow_status_fallback: bool = True,
        update_state: bool = True,
        persist: bool = True,
        stage: Optional[str] = None,
    ) -> RequestResult:
        client = self._client_required()
        sess = session if session is not None else self.session_token
        if request_id is None:
            request_id = self._allocate_request()
        try:
            frame_bytes = encode_frame(sess, request_id, verb, fields)
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage=stage or verb) from exc
        frame_text = frame_bytes.decode("ascii").rstrip("\n")
        try:
            result = client.exchange(
                verb,
                fields,
                sess,
                expected_session=expected_session,
                timeout=timeout,
                max_retries=max_retries,
                allow_status_fallback=allow_status_fallback,
                request_id=request_id,
            )
        except SerialClientError as exc:
            self._log("ERROR", f"[{stage or verb}] {exc.code}: {exc.message}")
            raise ControllerError(exc.code, exc.message, stage=stage or verb) from exc
        if update_state:
            self.run_state.session_token = (
                sess if sess != ZERO_SESSION else self.run_state.session_token
            )
            self.run_state.last_request = {
                "request": request_id,
                "verb": verb,
                "frame": frame_text,
            }
            response = result.response or result.fallback_status
            if response is not None:
                self.run_state.last_response = {
                    "request": response.request,
                    "verb": response.verb,
                    "action": response.action,
                    "session": response.session,
                    "fields": list(response.fields),
                    "frame": response.raw + "\n",
                }
            if persist:
                self._save_state(stage=stage or verb)
        return result

    # ------------------------------------------------------------------
    # Handshake / status
    # ------------------------------------------------------------------
    def _handshake(self) -> StatusInfo:
        # Probe current session token with all-zero session STATUS.
        # The zero-session STATUS probe consumes this request id in the MCU's
        # power-cycle high-water mark (real C route_service updates it too).
        # Persist the advanced counter immediately and never reuse the probe
        # id for OPEN or later requests.
        result = self._send(
            "STATUS",
            [],
            session=ZERO_SESSION,
            expected_session=None,
            allow_status_fallback=False,
            stage="HANDSHAKE",
        )
        if result.response is None:
            raise ControllerError("TIMEOUT", "STATUS 探测无响应", stage="HANDSHAKE")
        if result.response.is_err:
            code = result.response.error_code or "BAD_FRAME"
            raise ControllerError(code, f"STATUS 探测返回 {code}", stage="HANDSHAKE")
        board_token = result.response.session
        status = self._parse_status_frame(result.response, from_open=False)
        self.status = status
        if board_token == ZERO_SESSION:
            self._log("INFO", "MCU 已复位或尚未绑定会话，重新生成会话 token")
            self.run_state.reset_for_new_mcu(keep_paths=True)
            self.board_calibration = {}
            self.calibration_diag = {}
            # A new MCU power cycle invalidates any cached result/execution
            # from the previous session; same-token reconnect alone keeps it.
            self.last_result = None
            self.last_execution = None
            self.last_test = TestStatus()
            self.session_token = ZERO_SESSION
            new_token = generate_session_token()
            self.run_state.session_token = new_token
            self.bound = False
            self.occupied_token = None
            # Continue the monotonic power-cycle request sequence: the probe
            # above already used its id, so OPEN gets the next strictly larger
            # id (also above any persisted counter from a previous session).
            open_rid = self._allocate_request()
            try:
                open_frame_text = (
                    encode_frame(new_token, open_rid, "OPEN", [])
                    .decode("ascii")
                    .rstrip("\n")
                )
            except ProtocolError as exc:
                raise ControllerError(
                    exc.code, exc.message, stage="OPEN"
                ) from exc
            self.run_state.session_token = new_token
            self.run_state.last_request = {
                "request": open_rid,
                "verb": "OPEN",
                "frame": open_frame_text,
            }
            # Persist the advanced request watermark and proposed token before
            # transmitting OPEN so a lost ACK/reconnect cannot reuse open_rid.
            self._save_state(stage="OPEN")
            open_result = self._send(
                "OPEN",
                [],
                session=new_token,
                expected_session=new_token,
                request_id=open_rid,
                allow_status_fallback=False,
                update_state=False,
                persist=False,
                stage="OPEN",
            )
            if open_result.response is None:
                raise ControllerError("TIMEOUT", "OPEN 无响应", stage="OPEN")
            if open_result.response.is_err:
                code = open_result.response.error_code or "BAD_FRAME"
                raise ControllerError(code, f"OPEN 返回 {code}", stage="OPEN")
            self.session_token = new_token
            self.bound = True
            status = self._parse_status_frame(open_result.response, from_open=True)
            self.status = status
            self.run_state.session_token = new_token
            self.run_state.last_request = {
                "request": open_rid,
                "verb": "OPEN",
                "frame": encode_frame(new_token, open_rid, "OPEN", []).decode("ascii").rstrip("\n"),
            }
            self.run_state.last_response = {
                "request": open_result.response.request,
                "verb": open_result.response.verb,
                "action": open_result.response.action,
                "session": open_result.response.session,
                "fields": list(open_result.response.fields),
                "frame": open_result.response.raw + "\n",
            }
            self._save_state(stage="OPEN")
            self._log("INFO", f"会话已绑定：token={new_token} request={open_rid}")
            self._notify("session_bound", token=new_token)
            # Refresh full STATUS to get point_index/countdown/fault.
            try:
                status = self.refresh_status()
            except ControllerError:
                pass
            self._after_connect_calibration(status)
        elif (
            self.run_state.session_token != ZERO_SESSION
            and board_token == self.run_state.session_token
        ):
            self.session_token = board_token
            self.bound = True
            self.occupied_token = None
            self._log("INFO", f"同会话重连：token={board_token}")
            self.run_state.session_token = board_token
            self._save_state(stage="HANDSHAKE")
            self._notify("session_resumed", token=board_token)
            self._after_connect_calibration(status)
            # Reconnect result read for terminal runs.
            if status.run_id != 0 and status.state in (
                "completed",
                "cancelled",
                "fault",
                "ready",
            ):
                if status.state in ("completed", "cancelled", "fault"):
                    try:
                        self.fetch_results(status.run_id, auto_status=False)
                    except ControllerError as exc:
                        self._log(
                            "WARN",
                            f"[RECONNECT] 读取原任务结果失败：{exc.code}: {exc.message}",
                        )
        else:
            self.session_token = self.run_state.session_token
            self.bound = False
            self.occupied_token = board_token
            self.status = status
            self._log(
                "ERROR",
                f"[SESSION] SESSION_BUSY: 端口当前由其他会话 {board_token} 占用，"
                f"本地会话 {self.run_state.session_token} 保留，等待释放或 MCU 复位",
            )
            self._notify("session_busy", token=board_token)
        self._notify("status", status=status.to_dict())
        return status

    def _after_connect_calibration(self, status: StatusInfo) -> None:
        self.calibration_status = CalibrationStatusInfo(
            calibrated=int(status.calibrated),
            fault=status.fault,
        )
        if status.faulted:
            self._log("WARN", f"任务故障 {status.fault}，停车后点击「清故障并检查」")
            try:
                self.board_calibration["turn"] = self.read_turn_parameters()
            except (ControllerError, ProtocolError) as exc:
                self._log("WARN", f"转角参数回读失败 {exc.code}")
            return
        if status.calibrated:
            self._log("INFO", "板上 calibrated=1，直接使用板上参数，核对轮位与方向")
            try:
                self.refresh_calibration_snapshot()
            except ControllerError as exc:
                self._log(
                    "WARN",
                    f"[CALIBRATE] 读取板上标定参数/DIAG 快照失败：{exc.code}: {exc.message}",
                )
            if not self.calibration_diag:
                # Older firmware without DIAG: fall back to GET STATUS.
                try:
                    self.read_calibration_status()
                except ControllerError as exc:
                    self._log(
                        "WARN",
                        f"[CALIBRATE] 读取板上标定状态失败：{exc.code}: {exc.message}",
                    )
            return
        # Not calibrated: try loading a previously saved Flash calibration once.
        if (
            self.auto_load_flash_on_connect
            and status.fault == "NONE"
            and self.bound
        ):
            try:
                info = self.calibration_load(auto=True)
                if info.calibrated:
                    self._log(
                        "INFO",
                        "已从 MCU Flash 加载有效校准并直接使用，无需手动上传",
                    )
                    return
            except ControllerError as exc:
                if exc.code not in ("INCOMPLETE", "NO_SAVED", "BAD_ACTION"):
                    self._log(
                        "WARN",
                        f"[CALIBRATE] 自动从 Flash 加载标定未成功：{exc.code}: {exc.message}",
                    )
        try:
            self.read_calibration_status()
        except ControllerError as exc:
            self._log(
                "WARN",
                f"[CALIBRATE] 读取板上标定状态失败：{exc.code}: {exc.message}",
            )
        self._log(
            "WARN",
            "板上 calibrated=0，请导入并上传标定 JSON、从 Flash 加载或完成首次标定向导",
        )

    def _parse_status_frame(self, frame: Frame, *, from_open: bool) -> StatusInfo:
        fields = frame.fields
        if frame.is_err:
            code = frame.error_code or "BAD_FRAME"
            raise ControllerError(code, f"STATUS 返回 {code}", stage="STATUS")
        if not fields:
            raise ControllerError("BAD_FRAME", "STATUS 响应为空", stage="STATUS")
        action = fields[0]
        try:
            if from_open or action == "OPEN":
                if len(fields) < 5:
                    raise ControllerError(
                        "BAD_FRAME", "OPEN 响应字段不足", stage="OPEN"
                    )
                state = fields[1]
                route_id = parse_uint(fields[2], "route_id")
                run_id = parse_uint(fields[3], "run_id")
                calibrated = parse_uint(fields[4], "calibrated", 0, 1)
                return StatusInfo(
                    state=state,
                    route_id=route_id,
                    run_id=run_id,
                    point_index=-1,
                    countdown_ms=0,
                    fault=self.status.fault if self.status else "NONE",
                    calibrated=calibrated,
                    session_token=frame.session,
                    updated_at=_utc_now(),
                )
            if action != "STATUS" or len(fields) < 8:
                raise ControllerError(
                    "BAD_FRAME", f"STATUS 响应字段非法：{fields}", stage="STATUS"
                )
            state = fields[1]
            route_id = parse_uint(fields[2], "route_id")
            run_id = parse_uint(fields[3], "run_id")
            point_index = parse_int(fields[4], "point_index", -1, 32)
            countdown_ms = parse_uint(fields[5], "countdown_ms", 0, 100000)
            fault = fields[6]
            calibrated = parse_uint(fields[7], "calibrated", 0, 1)
            return StatusInfo(
                state=state,
                route_id=route_id,
                run_id=run_id,
                point_index=point_index,
                countdown_ms=countdown_ms,
                fault=fault,
                calibrated=calibrated,
                session_token=frame.session,
                updated_at=_utc_now(),
            )
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="STATUS") from exc

    def refresh_status(self) -> StatusInfo:
        if not self.bound:
            # Occupied session can still be observed with zero-session STATUS.
            result = self._send(
                "STATUS",
                [],
                session=ZERO_SESSION,
                expected_session=None,
                allow_status_fallback=False,
                stage="STATUS",
            )
        else:
            result = self._send(
                "STATUS",
                [],
                session=self.session_token,
                expected_session=self.session_token,
                allow_status_fallback=False,
                stage="STATUS",
            )
        if result.response is None:
            raise ControllerError("TIMEOUT", "STATUS 无响应", stage="STATUS")
        if result.response.is_err:
            code = result.response.error_code or "BAD_FRAME"
            if code == "BAD_SESSION":
                self._log(
                    "ERROR",
                    "[STATUS] BAD_SESSION: 会话失效，MCU 可能已复位，请重新连接",
                )
            raise ControllerError(code, f"STATUS 返回 {code}", stage="STATUS")
        status = self._parse_status_frame(result.response, from_open=False)
        if status.faulted and (not self.status or self.status.fault != status.fault or self.status.state != status.state):
            self._log("ERROR", f"STATUS run_id={status.run_id} point={status.point_index} fault={status.fault}")
        self.status = status
        if status.session_token != ZERO_SESSION and status.session_token != self.session_token and self.bound:
            # Board token changed unexpectedly.
            self._log(
                "WARN",
                f"[STATUS] 板上会话 {status.session_token} 与本地 {self.session_token} 不一致",
            )
        self.calibration_status.calibrated = int(status.calibrated)
        if status.fault != "NONE":
            self.calibration_status.fault = status.fault
        self._notify("status", status=status.to_dict())
        return status

    # ------------------------------------------------------------------
    # Route loading / saving / execution
    # ------------------------------------------------------------------
    def set_route(self, route: Route) -> None:
        self.route = route

    def load_route_file(self, path: Union[str, Path]) -> Route:
        route = load_route(path)
        self.route = route
        self.route_path = str(path)
        self.run_state.route_path = self.route_path
        self._save_state(stage="ROUTE_LOAD")
        self._log("INFO", f"已加载路线 {path}（{route.waypoint_count()} 点）")
        self._notify("route_loaded", path=str(path))
        return route

    def save_route(
        self, path: Union[str, Path], route: Optional[Route] = None
    ) -> SaveResult:
        route_obj = route if route is not None else self.route
        if route_obj is None:
            raise ControllerError("NO_ROUTE", "没有可保存的路线", stage="SAVE_ROUTE")
        try:
            result = save_route_atomic(path, route_obj)
        except RouteValidationError as exc:
            self._log(
                "ERROR", f"[SAVE_ROUTE] {exc.code} {exc.field}: {exc.message}"
            )
            raise ControllerError(
                exc.code, f"{exc.field}: {exc.message}", stage="SAVE_ROUTE"
            ) from exc
        except FileStoreError as exc:
            self._log("ERROR", f"[SAVE_ROUTE] {exc.code}: {exc.message}")
            raise ControllerError(exc.code, exc.message, stage="SAVE_ROUTE") from exc
        self.route_path = str(path)
        self.run_state.route_path = self.route_path
        self._save_state(stage="SAVE_ROUTE")
        self._log(
            "INFO",
            f"路线已原子保存：{result.path}（{route_obj.waypoint_count()} 点，SHA-256 {result.sha256[:12]}…）",
        )
        self._notify("route_saved", path=result.path, sha256=result.sha256)
        # Deliberately does not touch the serial client.
        return result

    def execute_route(
        self,
        path: Union[str, Path],
        route: Optional[Route] = None,
        *,
        confirm_callback: Optional[Callable[[StatusInfo], bool]] = None,
    ) -> ExecutionOutcome:
        route_obj = route if route is not None else self.route
        if route_obj is None:
            raise ControllerError("NO_ROUTE", "没有可执行的路线", stage="VALIDATE")
        # 1. Validate
        try:
            route_obj.validate()
        except RouteValidationError as exc:
            self._log(
                "ERROR", f"[VALIDATE] {exc.code} {exc.field}: {exc.message}"
            )
            raise ControllerError(
                exc.code, f"{exc.field}: {exc.message}", stage="VALIDATE"
            ) from exc
        # 2. Local atomic save first; failure blocks all serial traffic.
        try:
            save_result = self.save_route(path, route_obj)
        except ControllerError as exc:
            self._log("ERROR", f"[SAVE_ROUTE] {exc.code}: {exc.message}")
            raise
        # 3. Connection, STATUS and calibrated check.
        client = self._bound_required()
        status = self.refresh_status()
        if status.state in ("countdown", "running"):
            raise ControllerError("BUSY", "任务正在执行，不能上传/执行新路线", stage="EXECUTE")
        if status.faulted:
            raise ControllerError("FAULT", f"任务故障 {status.fault}，停车后点击「清故障并检查」", stage="EXECUTE")
        if not status.calibrated:
            self._log(
                "ERROR",
                "[EXECUTE] NOT_CALIBRATED: 板上 calibrated=0，请先上传/加载标定并 CHECK",
            )
            raise ControllerError(
                "NOT_CALIBRATED", "板上未校准，已阻止 EXECUTE", stage="EXECUTE"
            )
        if status.state in ("completed", "cancelled", "fault") or status.run_id != 0:
            if confirm_callback is not None:
                try:
                    confirmed = bool(confirm_callback(status))
                except Exception:
                    confirmed = False
                if not confirmed:
                    raise ControllerError(
                        "CANCELLED",
                        "用户未确认车辆重新摆到原点并朝 +Y",
                        stage="EXECUTE",
                    )
        self._log("INFO", "ROUTE_INPUT " + json.dumps(route_obj.to_dict(), ensure_ascii=False))
        # 4. Allocate route_id > local highwater and board active route id.
        if status.route_id > self.run_state.route_id:
            self.run_state.route_id = status.route_id
        try:
            route_id = self.run_state.allocate_route_id()
        except RunStateError as exc:
            raise ControllerError(exc.code, exc.message, stage="EXECUTE") from exc
        self.run_state.route_path = str(path)
        self.run_state.session_token = self.session_token
        if not self._save_state(required=True, stage="PERSIST_ROUTE"):
            raise ControllerError(
                "STATE_SAVE_FAILED", "上传前持久化 route_id 失败", stage="PERSIST_ROUTE"
            )
        crc_int = route_obj.route_crc(route_id)
        crc_hex = f"{crc_int:04X}"
        crc_field = str(crc_int)  # contracts: fields use decimal
        self._log(
            "INFO",
            f"开始上传路线 route_id={route_id} 点数={route_obj.waypoint_count()} "
            f"route_crc={crc_field} (0x{crc_hex}) policy={route_obj.policy_protocol()}",
        )
        # 5. BEGIN / POINT / COMMIT
        self.upload_progress = "BEGIN"
        res = self._send(
            "BEGIN",
            [
                route_id,
                route_obj.waypoint_count(),
                route_obj.speed_mm_s,
                route_obj.turn_rate_mdeg_s,
                route_obj.policy_protocol(),
            ],
            session=self.session_token,
            expected_session=self.session_token,
            stage="BEGIN",
        )
        self._expect_single_ok(res, "BEGIN", "BEGIN")
        self._validate_action_fields(res.response, "BEGIN", 2)
        if (
            parse_uint(res.response.fields[1], "route_id") != route_id
            or parse_uint(res.response.fields[2], "count") != route_obj.waypoint_count()
        ):
            raise ControllerError(
                "PROTOCOL_MISMATCH", "BEGIN 响应 route_id/count 不一致", stage="BEGIN"
            )
        self._notify("progress", stage="BEGIN", route_id=route_id)
        for index, wp in enumerate(route_obj.waypoints):
            self.upload_progress = f"POINT {index + 1}/{route_obj.waypoint_count()}"
            res = self._send(
                "POINT",
                [
                    route_id,
                    index,
                    wp.x_mm,
                    wp.y_mm,
                    1 if wp.sample else 0,
                    wp.dwell_ms,
                ],
                session=self.session_token,
                expected_session=self.session_token,
                stage="POINT",
            )
            self._expect_single_ok(res, "POINT", "POINT")
            self._validate_action_fields(res.response, "POINT", 2)
            if (
                parse_uint(res.response.fields[1], "route_id") != route_id
                or parse_uint(res.response.fields[2], "index") != index
            ):
                raise ControllerError(
                    "PROTOCOL_MISMATCH",
                    f"POINT 响应 index 不一致（期望 {index}）",
                    stage="POINT",
                )
            self._notify(
                "progress",
                stage="POINT",
                index=index,
                total=route_obj.waypoint_count(),
            )
        self.upload_progress = "COMMIT"
        res = self._send(
            "COMMIT",
            [route_id, crc_field],
            session=self.session_token,
            expected_session=self.session_token,
            stage="COMMIT",
        )
        self._expect_single_ok(res, "COMMIT", "COMMIT")
        self._validate_action_fields(res.response, "COMMIT", 3)
        resp_route_id = parse_uint(res.response.fields[1], "route_id")
        resp_count = parse_uint(res.response.fields[2], "count")
        try:
            resp_crc = parse_route_crc(res.response.fields[3])
        except ProtocolError as exc:
            raise ControllerError("ROUTE_CRC", "COMMIT 响应 route_crc 非法", stage="COMMIT") from exc
        if resp_route_id != route_id or resp_count != route_obj.waypoint_count():
            raise ControllerError(
                "PROTOCOL_MISMATCH", "COMMIT 响应 route_id/count 不一致", stage="COMMIT"
            )
        if resp_crc != crc_int:
            raise ControllerError(
                "ROUTE_CRC",
                f"COMMIT 响应 route_crc={resp_crc} 期望 {crc_int} (0x{crc_hex})",
                stage="COMMIT",
            )
        self._log(
            "INFO",
            f"路线提交成功：route_id={route_id} route_crc={crc_field} (0x{crc_hex})",
        )
        self._notify(
            "progress", stage="COMMIT", route_id=route_id, route_crc=crc_field
        )
        # 6. Allocate run_id and persist state BEFORE sending EXECUTE.
        if status.run_id > self.run_state.run_id:
            self.run_state.run_id = status.run_id
        try:
            run_id = self.run_state.allocate_run_id()
        except RunStateError as exc:
            raise ControllerError(exc.code, exc.message, stage="EXECUTE") from exc
        exec_rid = self._allocate_request()
        try:
            exec_frame = encode_frame(
                self.session_token, exec_rid, "EXECUTE", [route_id, run_id]
            )
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="EXECUTE") from exc
        self.run_state.session_token = self.session_token
        self.run_state.route_id = route_id
        self.run_state.run_id = run_id
        self.run_state.route_path = str(path)
        self.run_state.last_request = {
            "request": exec_rid,
            "verb": "EXECUTE",
            "frame": exec_frame.decode("ascii").rstrip("\n"),
        }
        if not self._save_state(required=True, stage="PERSIST_EXECUTE"):
            raise ControllerError(
                "STATE_SAVE_FAILED",
                "发送 EXECUTE 前持久化运行状态失败，已停止发送",
                stage="PERSIST_EXECUTE",
            )
        self._log(
            "INFO",
            f"EXECUTE 前状态已持久化：route_id={route_id} run_id={run_id} "
            f"request={exec_rid} counter={self.run_state.request_counter}",
        )
        self._notify("progress", stage="EXECUTE_PERSISTED", run_id=run_id)
        # 7. Send EXECUTE with identical-frame retries; fallback STATUS on timeout.
        self.upload_progress = "EXECUTE"
        try:
            result = client.exchange(
                "EXECUTE",
                [route_id, run_id],
                self.session_token,
                expected_session=self.session_token,
                request_id=exec_rid,
                allow_status_fallback=True,
            )
        except SerialClientError as exc:
            self._log("ERROR", f"[EXECUTE] {exc.code}: {exc.message}")
            raise ControllerError(exc.code, exc.message, stage="EXECUTE") from exc
        if result.timed_out:
            if result.fallback_status is not None and result.fallback_status.is_ok:
                fb_status = self._parse_status_frame(
                    result.fallback_status, from_open=False
                ) if result.fallback_status.fields and result.fallback_status.fields[0] == "STATUS" else None
                if fb_status is not None:
                    self.status = fb_status
                    self.run_state.last_response = {
                        "request": result.fallback_status.request,
                        "verb": "STATUS",
                        "action": "STATUS",
                        "session": result.fallback_status.session,
                        "fields": list(result.fallback_status.fields),
                        "frame": result.fallback_status.raw + "\n",
                    }
                    self._save_state(stage="EXECUTE_FALLBACK")
                    if (
                        fb_status.route_id == route_id
                        and fb_status.run_id == run_id
                        and fb_status.state
                        in ("countdown", "running", "completed", "cancelled", "fault")
                    ):
                        self._log(
                            "WARN",
                            "EXECUTE ACK 超时，STATUS 确认任务已受理，继续按 MCU 状态显示",
                        )
                        outcome = ExecutionOutcome(
                            accepted=True,
                            route_id=route_id,
                            run_id=run_id,
                            state=fb_status.state,
                            countdown_ms=fb_status.countdown_ms,
                            persisted=True,
                            message="ACK 丢失，STATUS 确认已受理",
                            via_status_fallback=True,
                        )
                        self.last_execution = outcome
                        self._notify(
                            "execute",
                            accepted=True,
                            route_id=route_id,
                            run_id=run_id,
                            state=fb_status.state,
                            countdown_ms=fb_status.countdown_ms,
                            via_fallback=True,
                        )
                        return outcome
                    if (
                        fb_status.run_id != run_id
                        and fb_status.state in ("ready", "idle")
                    ):
                        self._log(
                            "WARN",
                            f"EXECUTE 未受理：STATUS state={fb_status.state} "
                            f"run_id={fb_status.run_id}（本次 {run_id}）",
                        )
                        outcome = ExecutionOutcome(
                            accepted=False,
                            route_id=route_id,
                            run_id=run_id,
                            state=fb_status.state,
                            countdown_ms=fb_status.countdown_ms,
                            persisted=True,
                            message="STATUS 显示 EXECUTE 未受理，可重新执行（新 run_id）",
                            via_status_fallback=True,
                        )
                        self.last_execution = outcome
                        self._notify(
                            "execute",
                            accepted=False,
                            route_id=route_id,
                            run_id=run_id,
                            state=fb_status.state,
                            via_fallback=True,
                        )
                        return outcome
            raise ControllerError(
                "EXECUTE_TIMEOUT",
                "EXECUTE 重试后无响应且 STATUS 无法确认受理",
                stage="EXECUTE",
            )
        if result.response is None:
            raise ControllerError("TIMEOUT", "EXECUTE 无响应", stage="EXECUTE")
        if result.response.is_err:
            code = result.response.error_code or "BAD_FRAME"
            self.run_state.last_response = {
                "request": result.response.request,
                "verb": result.response.verb,
                "action": result.response.action,
                "session": result.response.session,
                "fields": list(result.response.fields),
                "frame": result.response.raw + "\n",
            }
            self._save_state(stage="EXECUTE")
            self._log("ERROR", f"[EXECUTE] {code}: MCU 拒绝执行")
            raise ControllerError(code, f"EXECUTE 返回 {code}", stage="EXECUTE")
        # Accepted OK response.
        self._validate_action_fields(result.response, "EXECUTE", 4)
        resp_route_id = parse_uint(result.response.fields[1], "route_id")
        resp_run_id = parse_uint(result.response.fields[2], "run_id")
        resp_state = result.response.fields[3]
        resp_countdown = parse_uint(
            result.response.fields[4], "countdown_ms", 0, 100000
        )
        if resp_route_id != route_id or resp_run_id != run_id:
            raise ControllerError(
                "PROTOCOL_MISMATCH", "EXECUTE 响应身份与请求不一致", stage="EXECUTE"
            )
        self.run_state.last_response = {
            "request": result.response.request,
            "verb": result.response.verb,
            "action": result.response.action,
            "session": result.response.session,
            "fields": list(result.response.fields),
            "frame": result.response.raw + "\n",
        }
        persisted = self._save_state(stage="EXECUTE_ACK")
        self.status = StatusInfo(
            state=resp_state,
            route_id=route_id,
            run_id=run_id,
            point_index=self.status.point_index if self.status else -1,
            countdown_ms=resp_countdown,
            fault="NONE",
            calibrated=self.status.calibrated if self.status else 0,
            session_token=self.session_token,
            updated_at=_utc_now(),
        )
        outcome = ExecutionOutcome(
            accepted=True,
            route_id=route_id,
            run_id=run_id,
            state=resp_state,
            countdown_ms=resp_countdown,
            persisted=persisted,
            message=(
                "下位机已接受执行，可在倒计时期间拔线（默认保持 USB 连接）"
            ),
        )
        self.last_execution = outcome
        self._log(
            "INFO",
            f"EXECUTE 已受理：route_id={route_id} run_id={run_id} "
            f"state={resp_state} countdown={resp_countdown}ms",
        )
        self.upload_progress = ""
        self._notify(
            "execute",
            accepted=True,
            route_id=route_id,
            run_id=run_id,
            state=resp_state,
            countdown_ms=resp_countdown,
            via_fallback=False,
        )
        return outcome

    def _expect_single_ok(self, result: RequestResult, action: str, stage: str) -> None:
        if result.timed_out or result.response is None:
            raise ControllerError("TIMEOUT", f"{action} 响应超时", stage=stage)
        if result.response.is_err:
            code = result.response.error_code or "BAD_FRAME"
            raise ControllerError(code, f"{action} 返回 {code}", stage=stage)
        self._validate_action_fields(result.response, action, 0)

    def _validate_action_fields(
        self, response: Optional[Frame], action: str, min_payload: int
    ) -> None:
        if response is None or not response.is_ok:
            raise ControllerError("BAD_FRAME", f"{action} 无有效 OK 响应", stage=action)
        if not response.fields or response.fields[0] != action:
            raise ControllerError(
                "BAD_FRAME",
                f"{action} 响应字段首项不匹配：{response.fields[:1]}",
                stage=action,
            )
        if len(response.fields) < 1 + min_payload:
            raise ControllerError(
                "BAD_FRAME",
                f"{action} 响应字段不足",
                stage=action,
            )

    def stop_run(self, run_id: Optional[int] = None) -> str:
        self._bound_required()
        if run_id is None:
            if self.status is not None and self.status.run_id:
                run_id = self.status.run_id
            else:
                run_id = self.run_state.run_id
        if not run_id:
            raise ControllerError("BAD_RUN", "当前没有可停止的 run_id", stage="STOP")
        res = self._send(
            "STOP",
            [run_id],
            session=self.session_token,
            expected_session=self.session_token,
            stage="STOP",
        )
        self._expect_single_ok(res, "STOP", "STOP")
        self._validate_action_fields(res.response, "STOP", 2)
        if parse_uint(res.response.fields[1], "run_id") != run_id:
            raise ControllerError("PROTOCOL_MISMATCH", "STOP 响应 run_id 不一致", stage="STOP")
        state = res.response.fields[2]
        if self.status is not None:
            self.status.state = state
            self.status.countdown_ms = 0 if state != "countdown" else self.status.countdown_ms
            self.status.updated_at = _utc_now()
        self._log("INFO", f"STOP 已受理：run_id={run_id} state={state}")
        self._notify("stop", run_id=run_id, state=state)
        return state

    # ------------------------------------------------------------------
    # RESULT paging
    # ------------------------------------------------------------------
    def _record_run(self, snapshot: ResultSnapshot) -> None:
        wheels = []
        if snapshot.summary.fault == "WHEEL_NO_COUNT":
            try:
                frame = self._calibrate_send("GET", ["STALL"], stage="CALIBRATE.GET.STALL")
                action, fields = parse_calibrate_ok(frame)
                if action == "GET" and len(fields) == 2 and fields[0] == "STALL":
                    mask = parse_uint(fields[1], "stall_mask", 0, 15)
                    wheels = [name.upper() for i, name in enumerate(cal_mod.WHEEL_NAMES) if mask & (1 << i)]
                    if wheels:
                        self._log("WARN", "无编码器计数轮位 " + ", ".join(wheels))
            except (ControllerError, ProtocolError) as exc:
                self._log("WARN", f"轮位诊断不可用 {exc.code}")
        if self.session_log_path:
            path = self.session_log_path.with_suffix(f".run{snapshot.run_id}.json")
            data = snapshot.to_dict()
            data["stall_wheels"] = wheels
            try:
                atomic_write_text(path, json.dumps(data, ensure_ascii=False, indent=2))
            except FileStoreError as exc:
                self._log("WARN", f"保存轨迹失败 {exc}")
            else:
                self._log("INFO", f"轨迹记录 {path.name}")

    def fetch_results(
        self, run_id: Optional[int] = None, *, auto_status: bool = True, max_rounds: int = 4
    ) -> ResultSnapshot:
        self._bound_required()
        if auto_status:
            status = self.refresh_status()
            if status.state in ("countdown", "running"):
                raise ControllerError(
                    "BUSY", "任务仍在运行，结果暂不可读", stage="RESULT"
                )
            if run_id is None:
                if status.run_id == 0:
                    raise ControllerError("NO_RESULT", "当前没有任务结果", stage="RESULT")
                run_id = status.run_id
            elif status.run_id != 0 and run_id != status.run_id:
                raise ControllerError(
                    "STALE_RUN",
                    f"请求 run_id={run_id}，当前 run_id={status.run_id}",
                    stage="RESULT",
                )
        if run_id is None:
            run_id = self.run_state.run_id
        if not run_id:
            raise ControllerError("NO_RESULT", "没有可读取的 run_id", stage="RESULT")

        last_error: Optional[ControllerError] = None
        for round_index in range(max_rounds):
            try:
                snapshot = self._fetch_results_once(run_id, round_index)
                self.last_result = snapshot
                self._save_state(stage="RESULT")
                self._log(
                    "INFO",
                    f"结果回读完成：run_id={run_id} state={snapshot.summary.state} "
                    f"samples={len(snapshot.samples)} trace={len(snapshot.trace)} "
                    f"fault={snapshot.summary.fault} reached={snapshot.summary.reached_count}",
                )
                self._record_run(snapshot)
                self._notify("result", snapshot=snapshot.to_dict())
                return snapshot
            except _ResultChanged:
                self._log(
                    "WARN",
                    f"RESULT_CHANGED：run_id={run_id} 结果已替换，从 SUMMARY 重新读取"
                    f"（第 {round_index + 1} 轮）",
                )
                continue
            except ControllerError as exc:
                last_error = exc
                if exc.code == "RESULT_CHANGED":
                    continue
                raise
        raise ControllerError(
            "RESULT_CHANGED",
            f"结果持续变化，重试 {max_rounds} 轮后仍未获得一致快照",
            stage="RESULT",
        ) from last_error

    def _fetch_results_once(self, run_id: int, round_index: int) -> ResultSnapshot:
        summary: Optional[ResultSummary] = None
        samples: list[SampleRecord] = []
        trace: list[TracePoint] = []
        # SUMMARY
        records, _total = self._fetch_kind(run_id, "SUMMARY", limit=1)
        if len(records) != 1:
            raise ControllerError(
                "BAD_FRAME", f"SUMMARY 记录数应为 1，收到 {len(records)}", stage="RESULT"
            )
        summary = ResultSummary.from_fields(records[0])
        # SAMPLES
        sample_fields, _ = self._fetch_kind(run_id, "SAMPLES", limit=8)
        for fields in sample_fields:
            samples.append(SampleRecord.from_fields(fields))
        # TRACE
        trace_fields, _ = self._fetch_kind(run_id, "TRACE", limit=8)
        for fields in trace_fields:
            trace.append(TracePoint.from_fields(fields))
        if len(samples) != summary.sample_count:
            self._log(
                "WARN",
                f"SAMPLES 条数 {len(samples)} 与摘要 sample_count={summary.sample_count} 不一致",
            )
        if len(trace) != summary.trace_count:
            self._log(
                "WARN",
                f"TRACE 条数 {len(trace)} 与摘要 trace_count={summary.trace_count} 不一致",
            )
        return ResultSnapshot(
            run_id=run_id,
            summary=summary,
            samples=samples,
            trace=trace,
            fetched_at=_utc_now(),
        )

    def _fetch_kind(
        self, run_id: int, kind: str, *, limit: int
    ) -> tuple[list[list[str]], int]:
        offset = 0
        records: list[list[str]] = []
        total = 0
        for page_index in range(256):
            result = self._send(
                "RESULT",
                [run_id, kind, offset, limit],
                session=self.session_token,
                expected_session=self.session_token,
                stage=f"RESULT.{kind}",
                persist=False,
            )
            if result.timed_out or result.response is None:
                raise ControllerError(
                    "TIMEOUT", f"RESULT {kind} 页超时", stage=f"RESULT.{kind}"
                )
            if result.response.is_err:
                code = result.response.error_code or "BAD_FRAME"
                if code == "RESULT_CHANGED":
                    raise _ResultChanged()
                raise ControllerError(
                    code,
                    f"RESULT {kind} offset={offset} 返回 {code}",
                    stage=f"RESULT.{kind}",
                )
            # All OK frames for RESULT are collected by the client until END.
            frames = list(result.responses) if result.responses else [result.response]
            if not frames:
                raise ControllerError("BAD_FRAME", "RESULT 响应为空", stage="RESULT")
            page_records: list[tuple[int, list[str]]] = []
            end_found = False
            next_offset = offset
            page_total = total
            for frame in frames:
                if frame.is_err:
                    code = frame.error_code or "BAD_FRAME"
                    if code == "RESULT_CHANGED":
                        raise _ResultChanged()
                    raise ControllerError(
                        code,
                        f"RESULT {kind} 返回 {code}",
                        stage=f"RESULT.{kind}",
                    )
                fields = frame.fields
                if (
                    len(fields) < 6
                    or fields[0] != "RESULT"
                ):
                    raise ControllerError(
                        "BAD_FRAME", f"RESULT 响应格式非法：{fields[:4]}", stage="RESULT"
                    )
                try:
                    recv_run_id = parse_uint(fields[1], "run_id")
                    recv_kind = fields[2]
                    marker = fields[3]
                except ProtocolError as exc:
                    raise ControllerError(exc.code, exc.message, stage="RESULT") from exc
                if recv_run_id != run_id:
                    raise ControllerError(
                        "PROTOCOL_MISMATCH",
                        f"RESULT run_id={recv_run_id} 与请求 {run_id} 不一致",
                        stage="RESULT",
                    )
                if recv_kind != kind:
                    raise ControllerError(
                        "PROTOCOL_MISMATCH",
                        f"RESULT kind={recv_kind} 与请求 {kind} 不一致",
                        stage="RESULT",
                    )
                if marker == "ITEM":
                    try:
                        index = parse_uint(fields[4], "index", 0, 100000)
                    except ProtocolError as exc:
                        raise ControllerError(exc.code, exc.message, stage="RESULT") from exc
                    page_records.append((index, list(fields[5:])))
                elif marker == "END":
                    if len(fields) < 6:
                        raise ControllerError(
                            "BAD_FRAME", "RESULT END 帧字段不足", stage="RESULT"
                        )
                    try:
                        next_offset = parse_uint(fields[4], "next_offset", 0, 100000)
                        page_total = parse_uint(fields[5], "total", 0, 100000)
                    except ProtocolError as exc:
                        raise ControllerError(exc.code, exc.message, stage="RESULT") from exc
                    end_found = True
                else:
                    raise ControllerError(
                        "BAD_FRAME", f"未知 RESULT 标记 {marker}", stage="RESULT"
                    )
            if not end_found:
                raise ControllerError(
                    "BAD_FRAME", f"RESULT {kind} 缺少 END 帧", stage="RESULT"
                )
            for index, rec in page_records:
                if index != len(records):
                    raise ControllerError(
                        "PROTOCOL_MISMATCH",
                        f"RESULT {kind} index={index} 期望 {len(records)}",
                        stage="RESULT",
                    )
                records.append(rec)
            total = page_total
            if next_offset <= offset and offset < total:
                raise ControllerError(
                    "BAD_FRAME",
                    f"RESULT {kind} 分页未前进：offset={offset} next={next_offset}",
                    stage="RESULT",
                )
            offset = next_offset
            if offset >= total:
                break
        else:
            raise ControllerError(
                "BAD_FRAME", f"RESULT {kind} 分页次数超过上限", stage="RESULT"
            )
        if offset < total:
            raise ControllerError(
                "BAD_FRAME", f"RESULT {kind} 分页不完整：{offset}/{total}", stage="RESULT"
            )
        return records, total

    # ------------------------------------------------------------------
    # Calibration file / upload / Flash actions
    # ------------------------------------------------------------------
    def set_calibration(self, calibration: Calibration) -> None:
        calibration.validate()
        self.calibration = calibration

    def load_calibration_file(self, path: Union[str, Path]) -> Calibration:
        try:
            calibration = load_calibration(path)
        except CalibrationValidationError as exc:
            self._log(
                "ERROR",
                f"[CALIBRATE.JSON] {exc.code} {exc.path}: {exc.message}",
            )
            raise ControllerError(
                exc.code,
                f"{exc.path}: {exc.message}",
                stage="CALIBRATE.JSON",
                details={"path": exc.path},
            ) from exc
        except FileStoreError as exc:
            self._log("ERROR", f"[CALIBRATE.JSON] {exc.code}: {exc.message}")
            raise ControllerError(exc.code, exc.message, stage="CALIBRATE.JSON") from exc
        self.calibration = calibration
        self.calibration_path = str(path)
        self.run_state.calibration_path = self.calibration_path
        self._save_state(stage="CALIBRATE_LOAD")
        self._log(
            "INFO",
            f"标定 JSON 校验通过：{path} version={calibration.calibration_version}",
        )
        self._notify("calibration_loaded", path=str(path))
        return calibration

    def save_calibration_file(
        self, path: Union[str, Path], calibration: Optional[Calibration] = None
    ) -> SaveResult:
        cal = calibration if calibration is not None else self.calibration
        if cal is None:
            raise ControllerError("CALIBRATE", "没有可保存的标定数据", stage="CALIBRATE.SAVE_JSON")
        try:
            result = save_calibration_atomic(path, cal)
        except (CalibrationValidationError, FileStoreError) as exc:
            self._log("ERROR", f"[CALIBRATE.SAVE_JSON] {getattr(exc, 'code', 'SAVE_FAILED')}: {exc}")
            raise ControllerError(
                getattr(exc, "code", "SAVE_FAILED"), str(exc), stage="CALIBRATE.SAVE_JSON"
            ) from exc
        self.calibration = cal
        self.calibration_path = str(path)
        self.run_state.calibration_path = self.calibration_path
        self._save_state(stage="CALIBRATE_SAVE_JSON")
        self._log("INFO", f"标定 JSON 已原子保存：{result.path}")
        self._notify("calibration_saved", path=result.path)
        return result

    def _calibrate_send(
        self,
        action: str,
        args: Sequence[Union[str, int]] = (),
        *,
        stage: Optional[str] = None,
    ) -> Frame:
        res = self._send(
            "CALIBRATE",
            [action, *args],
            session=self.session_token,
            expected_session=self.session_token,
            stage=stage or f"CALIBRATE.{action}",
        )
        if res.timed_out or res.response is None:
            raise ControllerError(
                "TIMEOUT", f"CALIBRATE {action} 响应超时", stage=stage or f"CALIBRATE.{action}"
            )
        if res.response.is_err:
            code = res.response.error_code or "BAD_FRAME"
            raise ControllerError(
                code,
                f"CALIBRATE {action} 返回 {code}",
                stage=stage or f"CALIBRATE.{action}",
            )
        return res.response

    def read_calibration_status(self) -> CalibrationStatusInfo:
        self._bound_required()
        frame = self._calibrate_send("GET", ["STATUS"], stage="CALIBRATE.GET.STATUS")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "GET":
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"CALIBRATE GET 响应 action={resp_action}",
                stage="CALIBRATE.GET.STATUS",
            )
        try:
            d = parse_get_status(rest)
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="CALIBRATE.GET.STATUS") from exc
        info = CalibrationStatusInfo(**d)
        self.calibration_status = info
        if self.status is not None:
            self.status.calibrated = int(info.calibrated)
            if info.fault != "NONE":
                self.status.fault = info.fault
        self._notify("calibration_status", status=info.to_dict())
        return info

    def read_turn_parameters(self) -> dict[str, int]:
        self._bound_required()
        frame = self._calibrate_send("GET", ["TURN"], stage="CALIBRATE.GET.TURN")
        action, rest = parse_calibrate_ok(frame)
        if action != "GET" or len(rest) != 4 or rest[0] != "TURN":
            raise ControllerError("BAD_FRAME", "GET TURN 回读异常", stage="CALIBRATE.GET.TURN")
        return {
            "forward_scale_permille": parse_uint(rest[1], "forward_scale", 800, 1200),
            "effective_track_mm": parse_uint(rest[2], "track", cal_mod.TRACK_MIN, cal_mod.TRACK_MAX),
            "scale_permille": parse_uint(rest[3], "turn_scale", cal_mod.TURN_SCALE_MIN, cal_mod.TURN_SCALE_MAX),
        }

    def trial_turn_track(self, track: int) -> dict[str, int]:
        self._bound_required()
        if not cal_mod.TRACK_MIN <= track <= cal_mod.TRACK_MAX:
            raise ControllerError("RANGE", "等效轮距范围为 50–1000 mm", stage="CALIBRATE.SET_TURN")
        status = self.refresh_status()
        if status.faulted or not status.calibrated or status.state not in ("idle", "ready"):
            raise ControllerError("NOT_READY", "请停车并确认标定有效，清除任务故障", stage="CALIBRATE.SET_TURN")
        current = self.read_turn_parameters()
        expected = dict(current, effective_track_mm=track)
        if current != expected:
            args = [current["forward_scale_permille"], track, current["scale_permille"]]
            frame = self._calibrate_send("SET_TURN", args, stage="CALIBRATE.SET_TURN")
            action, _ = parse_calibrate_ok(frame)
            self.calibration_status.calibrated = 0
            status.calibrated = 0
            if action != "SET_TURN" or self.read_turn_parameters() != expected:
                raise ControllerError("READBACK_MISMATCH", "转角参数回读异常", stage="CALIBRATE.GET.TURN")
            check = self.calibration_check()
            if not check["calibrated"] or not self.refresh_status().calibrated:
                raise ControllerError("NOT_CALIBRATED", "转角参数检查失败", stage="CALIBRATE.CHECK")
        self.board_calibration["turn"] = expected
        self.turn_observation = None
        self._log("INFO", f"TURN_TRIAL before={current} after={expected}")
        return expected

    def refresh_calibration_snapshot(self) -> dict[str, Any]:
        self._bound_required()
        snapshot: dict[str, Any] = {}
        frame = self._calibrate_send("GET", ["LIMITS"], stage="CALIBRATE.GET.LIMITS")
        action, rest = parse_calibrate_ok(frame)
        if action == "GET" and len(rest) >= 3 and rest[0] == "LIMITS":
            snapshot["max_speed_mm_s"] = parse_uint(rest[1], "max_speed_mm_s")
            snapshot["pwm_max"] = parse_uint(rest[2], "pwm_max")
        wheels: dict[str, dict[str, int]] = {}
        for index, name in enumerate(cal_mod.WHEEL_NAMES):
            frame = self._calibrate_send(
                "GET", ["WHEEL", index], stage="CALIBRATE.GET.WHEEL"
            )
            action, rest = parse_calibrate_ok(frame)
            if action == "GET" and len(rest) >= 6 and rest[0] == "WHEEL":
                wheels[name] = {
                    "counts_per_m": parse_uint(rest[2], "counts_per_m"),
                    "pwm_start": parse_uint(rest[3], "pwm_start"),
                    "pwm_deadzone": parse_uint(rest[4], "pwm_deadzone"),
                    "speed_deadzone_mm_s": parse_uint(
                        rest[5], "speed_deadzone_mm_s"
                    ),
                }
        if wheels:
            snapshot["wheels"] = wheels
        for section, keys in (("MAP", ("wheel_map",)), ("SIGNS", ("encoder_sign", "motor_sign"))):
            frame = self._calibrate_send("GET", [section], stage=f"CALIBRATE.GET.{section}")
            action, rest = parse_calibrate_ok(frame)
            if action != "GET" or len(rest) != 1 + 4 * len(keys) or rest[0] != section:
                raise ControllerError("BAD_FRAME", f"GET {section} 响应异常", stage="CALIBRATE.GET")
            for i, key in enumerate(keys):
                snapshot[key] = {w: parse_int(rest[1 + i * 4 + j], key)
                                 for j, w in enumerate(cal_mod.WHEEL_NAMES)}
        snapshot["turn"] = self.read_turn_parameters()
        self._log("INFO", "BOARD_CALIBRATION " + json.dumps(snapshot))
        self.board_calibration = snapshot
        try:
            self.read_calibration_diag()
        except ControllerError as exc:
            if exc.code != "BAD_ACTION":
                self._log(
                    "WARN",
                    f"[CALIBRATE.DIAG] 读取 Flash 诊断失败：{exc.code}: {exc.message}",
                )
        return snapshot

    def read_calibration_diag(self) -> dict[str, Any]:
        """Send CALIBRATE DIAG and return the persistence/diagnostic snapshot."""
        self._bound_required()
        frame = self._calibrate_send("DIAG", stage="CALIBRATE.DIAG")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "DIAG":
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"DIAG 响应 action={resp_action}",
                stage="CALIBRATE.DIAG",
            )
        try:
            diag = parse_diag_payload(rest)
        except ProtocolError as exc:
            raise ControllerError(
                exc.code, exc.message, stage="CALIBRATE.DIAG"
            ) from exc
        self.calibration_diag = diag
        info = CalibrationStatusInfo(
            cal_ver=int(diag["cal_ver"]),
            complete=int(diag["complete"]),
            calibrated=int(diag["calibrated"]),
            verified_mask=int(diag["verified_mask"]),
            fault=str(diag["fault"]),
        )
        self.calibration_status = info
        if self.status is not None:
            self.status.calibrated = int(info.calibrated)
            if info.fault != "NONE":
                self.status.fault = info.fault
        self._notify("calibration_status", status=info.to_dict())
        self._notify("calibration_diag", diag=diag)
        return diag

    def _probe_calibration_readback(
        self, cal: Calibration
    ) -> list[dict[str, str]]:
        """GET every calibration section and return readback mismatches."""
        probe_actions = build_upload_actions(
            cal, include_reset=False, include_set=False
        )
        mismatches: list[dict[str, str]] = []
        for action in probe_actions:
            if action.action != "GET":
                continue
            section = str(action.args[0]) if action.args else "GET"
            stage = f"CALIBRATE.PROBE.{section}"
            frame = self._calibrate_send(action.action, action.args, stage=stage)
            resp_action, rest = parse_calibrate_ok(frame)
            if resp_action != "GET":
                raise ControllerError(
                    "PROTOCOL_MISMATCH",
                    f"{action.label}: 响应 action={resp_action}",
                    stage=stage,
                )
            payload = ("GET", *rest)
            for item in compare_get_readback(cal, action.args, payload):
                item = dict(item)
                item["section"] = section
                mismatches.append(item)
        return mismatches

    def upload_calibration(
        self,
        calibration: Optional[Calibration] = None,
        *,
        save_flash: bool = False,
        run_check: bool = True,
        reset: bool = True,
        sync_only_changed: bool = False,
    ) -> CalibrationUploadResult:
        if calibration is not None:
            try:
                calibration.validate()
            except CalibrationValidationError as exc:
                self._log("ERROR", f"[CALIBRATE.JSON] {exc.code} {exc.path}: {exc.message}")
                raise ControllerError(
                    exc.code, f"{exc.path}: {exc.message}", stage="CALIBRATE.JSON"
                ) from exc
            self.calibration = calibration
        cal = calibration or self.calibration
        if cal is None:
            raise ControllerError("CALIBRATE", "未选择标定文件", stage="CALIBRATE.UPLOAD")
        self._bound_required()
        # Use cached status for a fast local BUSY check; the MCU also enforces
        # BUSY for modifying actions during a mission. Avoid extra wire frames
        # so the upload sequence is exactly RESET..GET..CHECK (plus SAVE).
        if self.status is not None and self.status.state in ("countdown", "running"):
            raise ControllerError(
                "BUSY", "任务运行中不能上传标定", stage="CALIBRATE.UPLOAD"
            )
        if sync_only_changed:
            # Probe all sections first; only write SET_* when parameters or
            # completeness actually differ from the final desired calibration.
            # This keeps verified_mask/test evidence untouched when finish is
            # called without measurement changes, and explicitly SET_*s final
            # corrected values (without RESET, preserving the test record)
            # when anything changed.
            probe_mismatches = self._probe_calibration_readback(cal)
            actions = build_upload_actions(
                cal,
                include_reset=False,
                include_set=bool(probe_mismatches),
            )
        else:
            actions = build_upload_actions(cal, include_reset=reset)
        mismatches: list[dict[str, str]] = []
        flash_saved = False
        flash_error: Optional[str] = None
        checked = False
        flash_generation: Optional[int] = None
        final_status: Optional[CalibrationStatusInfo] = None
        error: Optional[str] = None
        message = ""
        complete = 0
        calibrated = 0
        verified_mask = 0
        for action in actions:
            if action.action == "CHECK":
                if not run_check or mismatches:
                    break
            self.upload_progress = f"CALIBRATE {action.label}"
            try:
                frame = self._calibrate_send(action.action, action.args)
            except ControllerError as exc:
                error = exc.code
                message = f"{action.label}: {exc.message}"
                self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                break
            try:
                resp_action, rest = parse_calibrate_ok(frame)
            except ProtocolError as exc:
                error = exc.code
                message = f"{action.label}: {exc.message}"
                self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                break
            if resp_action != action.action:
                error = "PROTOCOL_MISMATCH"
                message = f"{action.label}: 响应 action={resp_action}"
                self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                break
            if action.action == "GET":
                payload = ("GET", *rest)
                # Note: rest already starts with section name; ('GET', *rest)
                # matches compare_get_readback's expected payload layout.
                if action.args and action.args[0] == "STATUS":
                    try:
                        d = parse_get_status(rest)
                        final_status = CalibrationStatusInfo(**d)
                        self.calibration_status = final_status
                    except ProtocolError as exc:
                        error = exc.code
                        message = f"GET STATUS: {exc.message}"
                        self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                        break
                mism = compare_get_readback(cal, action.args, payload)
                for item in mism:
                    item = dict(item)
                    item["section"] = str(action.args[0]) if action.args else "GET"
                    mismatches.append(item)
            elif action.action == "CHECK":
                checked = True
                try:
                    check = parse_check_payload(("CHECK", *rest))
                except ProtocolError as exc:
                    error = exc.code
                    message = f"CHECK: {exc.message}"
                    self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                    break
                complete = check["complete"]
                calibrated = check["calibrated"]
                verified_mask = check["verified_mask"]
            elif action.action in (
                "RESET",
                "SET_VERSION",
                "SET_MAP",
                "SET_SIGNS",
                "SET_WHEEL",
                "SET_TURN",
                "SET_LIMITS",
            ):
                # SET_* responses end with 0 (success marker) in the 02 design.
                if rest and rest[-1] != "0":
                    error = "PROTOCOL_MISMATCH"
                    message = f"{action.label}: 响应末字段 {rest[-1]!r} != 0"
                    self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
                    break
        if error is None and run_check and mismatches:
            error = "READBACK_MISMATCH"
            message = f"GET 读回不一致字段数 {len(mismatches)}，已阻止 CHECK/执行"
            calibrated = 0
            self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
        elif error is None and run_check and checked:
            if complete != 1 or calibrated != 1:
                error = "NOT_CALIBRATED" if complete == 1 else "INCOMPLETE"
                message = f"CHECK complete={complete} calibrated={calibrated}"
                self._log("ERROR", f"[CALIBRATE.UPLOAD] {message}")
        if error is None and run_check and checked and calibrated == 1:
            # Calibration status comes from CHECK + readback GET STATUS; no
            # extra wire frame is sent after CHECK.
            self.calibration_status = CalibrationStatusInfo(
                cal_ver=cal.calibration_version,
                complete=complete,
                calibrated=calibrated,
                verified_mask=verified_mask,
                fault="NONE",
            )
            if save_flash:
                try:
                    save_frame = self._calibrate_send("SAVE", stage="CALIBRATE.SAVE")
                    save_action, save_rest = parse_calibrate_ok(save_frame)
                    if save_action != "SAVE" or len(save_rest) < 2:
                        raise ControllerError(
                            "PROTOCOL_MISMATCH",
                            f"SAVE 响应字段非法：{save_action} {save_rest}",
                            stage="CALIBRATE.SAVE",
                        )
                    flash_generation = parse_uint(
                        save_rest[0], "generation", 0, 0xFFFFFFFF
                    )
                    save_calibrated = parse_uint(
                        save_rest[1], "calibrated", 0, 1
                    )
                    flash_saved = True
                    self._log(
                        "INFO",
                        f"标定已通过 CALIBRATE SAVE 写入 Flash（generation={flash_generation} calibrated={save_calibrated}）",
                    )
                except ControllerError as exc:
                    flash_error = exc.code
                    self._log(
                        "WARN",
                        f"[CALIBRATE.SAVE] Flash 保存未成功：{exc.code}: {exc.message}",
                    )
            self._log(
                "INFO",
                f"标定上传、读回与 CHECK 完成：calibrated={calibrated} "
                f"complete={complete} verified_mask=0x{verified_mask:X}",
            )
        elif error is None and run_check and not checked:
            error = "INCOMPLETE"
            message = "未执行 CHECK"
        if error is None and not run_check:
            # Parameters were applied and read back without CHECK; refresh
            # status so callers see complete/calibrated/verified_mask.
            try:
                final_status = self.read_calibration_status()
            except ControllerError as exc:
                self._log("WARN", f"[CALIBRATE.UPLOAD] 刷新标定状态失败：{exc.code}")
        success = error is None and calibrated == 1 if run_check else error is None
        result = CalibrationUploadResult(
            success=success,
            calibrated=calibrated,
            complete=complete,
            verified_mask=verified_mask,
            mismatches=mismatches,
            error=error,
            message=message,
            flash_saved=flash_saved,
            flash_error=flash_error,
            checked=checked,
            status=self.calibration_status,
            flash_generation=flash_generation,
        )
        if not mismatches and error is None:
            for key in ("wheel_map", "encoder_sign", "motor_sign", "turn"):
                self.board_calibration[key] = dict(getattr(cal, key))
        self.last_calibration_upload = result
        self.upload_progress = ""
        self._notify(
            "calibration_upload",
            success=result.success,
            calibrated=result.calibrated,
            complete=result.complete,
            verified_mask=result.verified_mask,
            error=result.error,
            mismatches=len(result.mismatches),
            flash_saved=result.flash_saved,
            flash_error=result.flash_error,
        )
        return result

    def calibration_save(self) -> dict[str, Any]:
        self._bound_required()
        frame = self._calibrate_send("SAVE", stage="CALIBRATE.SAVE")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "SAVE":
            raise ControllerError(
                "PROTOCOL_MISMATCH", f"SAVE 响应 action={resp_action}", stage="CALIBRATE.SAVE"
            )
        if len(rest) < 2:
            raise ControllerError(
                "BAD_FRAME", f"SAVE 响应字段不足：{rest}", stage="CALIBRATE.SAVE"
            )
        try:
            generation = parse_uint(rest[0], "generation", 0, 0xFFFFFFFF)
            calibrated = parse_uint(rest[1], "calibrated", 0, 1)
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="CALIBRATE.SAVE") from exc
        self._log(
            "INFO",
            f"CALIBRATE SAVE：标定已写入 Flash（generation={generation} calibrated={calibrated}）",
        )
        self._notify("calibration_saved_flash", generation=generation, calibrated=calibrated)
        return {
            "action": resp_action,
            "payload": list(rest),
            "generation": generation,
            "calibrated": calibrated,
        }

    def calibration_load(self, *, auto: bool = False) -> CalibrationStatusInfo:
        self._bound_required()
        frame = self._calibrate_send("LOAD", stage="CALIBRATE.LOAD")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "LOAD":
            raise ControllerError(
                "PROTOCOL_MISMATCH", f"LOAD 响应 action={resp_action}", stage="CALIBRATE.LOAD"
            )
        generation: Optional[int] = None
        if len(rest) >= 2:
            try:
                generation = parse_uint(rest[0], "generation", 0, 0xFFFFFFFF)
                parse_uint(rest[1], "calibrated", 0, 1)
            except ProtocolError as exc:
                raise ControllerError(exc.code, exc.message, stage="CALIBRATE.LOAD") from exc
        try:
            info = self.read_calibration_status()
        except ControllerError:
            # Fall back to STATUS calibrated field.
            self.refresh_status()
            info = self.calibration_status
        if info.calibrated:
            self.board_calibration["turn"] = self.read_turn_parameters()
        if not auto:
            self._log(
                "INFO",
                f"CALIBRATE LOAD 完成：generation={generation} calibrated={info.calibrated} "
                f"verified_mask=0x{info.verified_mask:X}",
            )
        self._notify(
            "calibration_loaded_flash",
            status=info.to_dict(),
            generation=generation,
        )
        return info

    def calibration_defaults(self) -> CalibrationStatusInfo:
        self._bound_required()
        frame = self._calibrate_send("DEFAULTS", stage="CALIBRATE.DEFAULTS")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "DEFAULTS":
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"DEFAULTS 响应 action={resp_action}",
                stage="CALIBRATE.DEFAULTS",
            )
        info = self.read_calibration_status()
        self._log(
            "INFO",
            f"CALIBRATE DEFAULTS 完成（仅 RAM 默认，不擦除 Flash）：calibrated={info.calibrated} complete={info.complete}",
        )
        self._notify("calibration_defaults", status=info.to_dict())
        return info

    def calibration_check(self) -> dict[str, int]:
        self._bound_required()
        frame = self._calibrate_send("CHECK", stage="CALIBRATE.CHECK")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "CHECK":
            raise ControllerError(
                "PROTOCOL_MISMATCH", f"CHECK 响应 action={resp_action}", stage="CALIBRATE.CHECK"
            )
        try:
            check = parse_check_payload(("CHECK", *rest))
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="CALIBRATE.CHECK") from exc
        try:
            self.read_calibration_status()
        except ControllerError:
            pass
        self._log(
            "INFO",
            f"CALIBRATE CHECK：complete={check['complete']} "
            f"calibrated={check['calibrated']} verified_mask=0x{check['verified_mask']:X}",
        )
        self._notify("calibration_check", **check)
        return check

    def calibration_clear_fault(self) -> dict[str, Any]:
        self._bound_required()
        frame = self._calibrate_send("CLEAR_FAULT", stage="CALIBRATE.CLEAR_FAULT")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "CLEAR_FAULT":
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"CLEAR_FAULT 响应 action={resp_action}",
                stage="CALIBRATE.CLEAR_FAULT",
            )
        check = self.calibration_check()
        status = self.refresh_status()
        if status.faulted:
            raise ControllerError("FAULT", f"清除后仍有故障 {status.fault}", stage="CALIBRATE.CLEAR_FAULT")
        if not check["calibrated"] or not status.calibrated:
            raise ControllerError("NOT_CALIBRATED", "参数未通过 CHECK，请从 Flash 加载或重新标定", stage="CALIBRATE.CHECK")
        self._log("INFO", f"CLEAR_FAULT + CHECK 通过，state={status.state} calibrated=1")
        return {"action": resp_action, "payload": list(rest), "check": check}

    def calibration_start_test(
        self, action: str, args: Sequence[Union[str, int]]
    ) -> dict[str, Any]:
        if action not in (
            "RAW",
            "WHEEL",
            "STRAIGHT",
            "TURN",
            "STRAIGHT_DISTANCE",
            "TURN_ANGLE",
        ):
            raise ControllerError(
                "BAD_ACTION", f"未知标定测试动作 {action}", stage="CALIBRATE.TEST"
            )
        self._bound_required()
        frame = self._calibrate_send(action, args, stage=f"CALIBRATE.{action}")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != action:
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"{action} 响应 action={resp_action}",
                stage=f"CALIBRATE.{action}",
            )
        if len(rest) < 2 or rest[0] != "ACCEPTED":
            raise ControllerError(
                "BAD_FRAME",
                f"{action} 受理响应字段非法：{rest}",
                stage=f"CALIBRATE.{action}",
            )
        duration = parse_uint(rest[1], "duration_or_timeout", 0, 1000000)
        self._pending_test = (action, tuple(map(str, args)))
        self.turn_observation = None
        self._turn_samples.clear()
        self._log("INFO", f"CALIBRATE {action} 已受理，时长/超时={duration} ms args={list(args)}")
        self._notify("calibration_test_started", action=action, duration_ms=duration)
        return {"action": action, "accepted": True, "duration_ms": duration}

    def calibration_get_test(self) -> TestStatus:
        self._bound_required()
        frame = self._calibrate_send("GET", ["TEST"], stage="CALIBRATE.GET.TEST")
        resp_action, rest = parse_calibrate_ok(frame)
        if resp_action != "GET":
            raise ControllerError(
                "PROTOCOL_MISMATCH",
                f"GET TEST 响应 action={resp_action}",
                stage="CALIBRATE.GET.TEST",
            )
        try:
            test = TestStatus.from_payload(rest)
        except ProtocolError as exc:
            raise ControllerError(exc.code, exc.message, stage="CALIBRATE.GET.TEST") from exc
        self.last_test = test
        self._notify("calibration_test", test=test.to_dict())
        if self._pending_test and self._pending_test[0] == test.test_action == "TURN_ANGLE":
            if not self._turn_samples or self._turn_samples[-1][0] != test.elapsed_ms:
                self._turn_samples.append([test.elapsed_ms, test.heading_delta_mdeg,
                                           test.enc_fl, test.enc_fr, test.enc_rl, test.enc_rr])
        if test.state in ("COMPLETED", "ABORTED", "FAULT"):
            if self._pending_test:
                action, args = self._pending_test
                self._pending_test = None
                record = test.to_dict()
                record.update(command=action, args=args, mean_speed_mm_s=test.mean_speed_mm_s)
                if action == "WHEEL":
                    record["target_mm_s"] = int(args[1])
                elif action == "TURN_ANGLE":
                    track = self.board_calibration.get("turn", {}).get("effective_track_mm")
                    if (track and test.test_action == action and test.state == "COMPLETED"
                            and test.fault == "NONE" and int(args[0]) * test.heading_delta_mdeg > 0):
                        self.turn_observation = (track, test.heading_delta_mdeg)
                    record.update(target_deg=int(args[0]) / 1000, rate_deg_s=int(args[1]) / 1000,
                                  estimated_deg=test.heading_delta_mdeg / 1000,
                                  columns=["ms", "mdeg", "FL", "FR", "RL", "RR"],
                                  samples=self._turn_samples,
                                  turn=self.board_calibration.get("turn"))
                self._log("INFO", "TEST_RESULT " + json.dumps(record, ensure_ascii=False))
            # Terminal test updates verified_mask/fault on the board; refresh
            # calibration status even if the first GET TEST already sees the
            # terminal state.
            try:
                self.read_calibration_status()
            except ControllerError:
                pass
        return test

    def calibration_stop_test(self) -> dict[str, Any]:
        self._bound_required()
        frame = self._calibrate_send("STOP", stage="CALIBRATE.STOP")
        resp_action, rest = parse_calibrate_ok(frame)
        self._log("INFO", "CALIBRATE STOP：已请求停止标定测试")
        self._notify("calibration_test_stopped")
        return {"action": resp_action, "payload": list(rest)}

    # ------------------------------------------------------------------
    # Diagnostics
    # ------------------------------------------------------------------
    def _diagnostic_context(self) -> dict[str, Any]:
        logs = self.get_log_entries()
        return {
            "connected": self.connected,
            "bound": self.bound,
            "port": self.port_label,
            "session_token": self.session_token,
            "occupied_token": self.occupied_token,
            "disconnect_reason": self.disconnect_reason,
            "state_warning": self.state_warning,
            "status": self.status.to_dict() if self.status else None,
            "calibration": {
                **self.calibration_status.to_dict(),
                **(
                    {
                        "pwm_max": self.calibration.limits["pwm_max"],
                        "max_speed_mm_s": self.calibration.limits["max_speed_mm_s"],
                        "wheels": {
                            name: dict(self.calibration.wheels[name])
                            for name in self.calibration.wheels
                        },
                    }
                    if self.calibration is not None
                    else {}
                ),
                **self.board_calibration,
            },
            "flash_diag": dict(self.calibration_diag),
            "last_test": self.last_test.to_dict(),
            "session_log": str(self.session_log_path) if self.session_log_path else None,
            "run_state": {
                "request_counter": self.run_state.request_counter,
                "route_id": self.run_state.route_id,
                "run_id": self.run_state.run_id,
                "route_path": self.run_state.route_path,
                "calibration_path": self.run_state.calibration_path,
                "last_request": (
                    dict(self.run_state.last_request)
                    if isinstance(self.run_state.last_request, dict)
                    else None
                ),
                "last_response": (
                    dict(self.run_state.last_response)
                    if isinstance(self.run_state.last_response, dict)
                    else None
                ),
            },
            "last_result": self.last_result.to_dict() if self.last_result else None,
            "events": [list(frame.fields) for frame in list(self.events)[-10:]],
            "log_count": len(logs),
            "recent_logs": [entry.format() for entry in logs[-30:]],
        }

    def get_diagnostics(self) -> dict[str, Any]:
        if self.client is not None:
            serial_snapshot = self._snapshot_serial_diagnostics(self.client)
        else:
            serial_snapshot = dict(self._last_serial_diagnostics)
        if not serial_snapshot and self.last_connection_failure is not None:
            failure = self.last_connection_failure
            serial_snapshot = {
                "stats": dict(failure.get("serial") or {}),
                "trace": list(failure.get("serial_trace") or []),
                "recent_issues": list(failure.get("serial_issues") or []),
                "last_error": failure.get("last_error"),
                "last_disconnect_reason": None,
                "trace_limit": None,
                "trace_entry_bytes_limit": None,
                "trace_dropped": None,
            }
        stats = serial_snapshot.get("stats")
        if not isinstance(stats, dict):
            stats = {}
        trace = serial_snapshot.get("trace")
        if not isinstance(trace, list):
            trace = []
        issues = serial_snapshot.get("recent_issues")
        if not isinstance(issues, list):
            issues = []
        failure = self.last_connection_failure
        if not stats and failure is not None:
            stats = dict(failure.get("serial") or {})
        if not trace and failure is not None:
            trace = list(failure.get("serial_trace") or [])
        if not issues and failure is not None:
            issues = list(failure.get("serial_issues") or [])
        meta = {
            "trace_limit": serial_snapshot.get("trace_limit"),
            "trace_entry_bytes_limit": serial_snapshot.get(
                "trace_entry_bytes_limit"
            ),
            "trace_dropped": serial_snapshot.get(
                "trace_dropped", stats.get("trace_dropped", 0)
            ),
            "last_error": serial_snapshot.get("last_error")
            or (failure.get("last_error") if failure else None),
            "last_disconnect_reason": serial_snapshot.get(
                "last_disconnect_reason"
            ),
        }
        diag = self._diagnostic_context()
        diag.update(
            {
                "serial": stats,
                "serial_trace": trace,
                "serial_issues": issues,
                "serial_meta": meta,
                "last_connection_failure": failure,
                "last_diagnostics_path": self.last_diagnostics_path,
                "diagnostics_dir": str(self._resolve_diagnostics_dir()),
            }
        )
        return diag
