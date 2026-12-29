"""Background serial client with v1 framing, retries and STATUS fallback."""

from __future__ import annotations

from collections import deque
from dataclasses import dataclass, field
from datetime import datetime, timezone
import threading
import time
from typing import Any, Callable, Deque, Iterable, Optional, Sequence, Union

from .protocol import (
    Frame,
    FrameDecoder,
    MAX_UINT32,
    ProtocolError,
    ZERO_SESSION,
    encode_frame,
    format_session,
    is_zero_session,
)

Pyserial = None
try:  # pyserial is required for physical ports, not for --mock mode
    import serial as _serial_module  # type: ignore

    Pyserial = _serial_module
except Exception:  # pragma: no cover - exercised on machines without pyserial
    _serial_module = None

MAX_TRACE_ENTRIES = 200
MAX_TRACE_ENTRY_BYTES = 256
MAX_RECENT_ISSUES = 64


def _trace_timestamp() -> str:
    return (
        datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%S.%f")[:-3] + "Z"
    )


def _readable_bytes(data: bytes) -> str:
    """Render raw bytes as bounded, single-line readable text."""
    text = bytes(data).decode("utf-8", errors="backslashreplace")
    chars: list[str] = []
    for ch in text:
        if ch == "\n":
            chars.append("\\n")
        elif ch == "\r":
            chars.append("\\r")
        elif ch == "\t":
            chars.append("\\t")
        elif ch.isprintable():
            chars.append(ch)
        else:
            code = ord(ch)
            if code <= 0xFF:
                chars.append(f"\\x{code:02x}")
            elif code <= 0xFFFF:
                chars.append(f"\\u{code:04x}")
            else:
                chars.append(f"\\U{code:08x}")
    return "".join(chars)


class TransportError(Exception):
    def __init__(self, code: str = "DISCONNECTED", message: str = "") -> None:
        self.code = code
        self.message = message or code
        super().__init__(f"{code}: {self.message}")


class SerialClientError(Exception):
    def __init__(self, code: str, message: str = "") -> None:
        self.code = code
        self.message = message or code
        super().__init__(f"{code}: {self.message}")


class BaseTransport:
    def open(self) -> None:
        raise NotImplementedError

    def close(self) -> None:
        raise NotImplementedError

    def read(self) -> bytes:
        raise NotImplementedError

    def write(self, data: bytes) -> None:
        raise NotImplementedError

    @property
    def is_open(self) -> bool:
        raise NotImplementedError


class PyserialTransport(BaseTransport):
    """pyserial transport using the two-phase no-DTR/RTS open sequence."""

    def __init__(
        self,
        port: str,
        *,
        baudrate: int = 115200,
        read_timeout: float = 0.02,
        write_timeout: float = 0.5,
        serial_factory: Optional[Callable[..., object]] = None,
        serial_module: object = None,
    ) -> None:
        self.port = port
        self.baudrate = baudrate
        self.read_timeout = read_timeout
        self.write_timeout = write_timeout
        self._serial_factory = serial_factory
        self._serial_module = serial_module if serial_module is not None else _serial_module
        self._serial = None
        self._is_open = False
        self.opened_with: Optional[dict[str, object]] = None

    def open(self) -> None:
        if self._is_open:
            return
        factory = self._serial_factory
        if factory is None:
            if self._serial_module is None:
                raise TransportError(
                    "NO_PYSERIAL",
                    "未安装 pyserial，请执行 python -m pip install pyserial",
                )
            factory = self._serial_module.Serial
        kwargs = {
            "port": None,
            "baudrate": self.baudrate,
            "bytesize": 8,
            "parity": "N",
            "stopbits": 1,
            "timeout": self.read_timeout,
            "write_timeout": self.write_timeout,
            "xonxoff": False,
            "rtscts": False,
            "dsrdtr": False,
        }
        handle = None
        try:
            # Phase 1: create an unbound Serial instance and force DTR/RTS low
            # before attaching the port so no open-time reset pulse is emitted.
            handle = factory(**kwargs)
            handle.dtr = False
            handle.rts = False
            # Phase 2: bind the port and open.
            handle.port = self.port
            handle.open()
            self._serial = handle
            self.opened_with = dict(kwargs)
            self._is_open = True
        except TransportError:
            raise
        except Exception as exc:  # noqa: BLE001 - pyserial raises many types
            if handle is not None:
                try:
                    handle.close()
                except Exception:
                    pass
            raise TransportError(
                "OPEN_FAILED",
                f"打开串口 {self.port} 失败（请确认 VS Code 监视器与烧录工具已释放端口）：{exc}",
            ) from exc

    def close(self) -> None:
        handle = self._serial
        self._serial = None
        self._is_open = False
        if handle is not None:
            try:
                if getattr(handle, "is_open", True):
                    handle.close()
            except Exception:
                pass

    @property
    def is_open(self) -> bool:
        return self._is_open

    def read(self) -> bytes:
        handle = self._serial
        if not self._is_open or handle is None:
            raise TransportError("DISCONNECTED", "串口未打开")
        try:
            waiting = int(getattr(handle, "in_waiting", 0) or 0)
            if waiting > 0:
                data = handle.read(waiting)
            else:
                data = handle.read(1)
            if data is None:
                return b""
            return bytes(data)
        except Exception as exc:  # noqa: BLE001
            self.close()
            raise TransportError("DISCONNECTED", f"串口读取失败：{exc}") from exc

    def write(self, data: bytes) -> None:
        handle = self._serial
        if not self._is_open or handle is None:
            raise TransportError("DISCONNECTED", "串口未打开")
        try:
            handle.write(data)
            flush = getattr(handle, "flush", None)
            if flush is not None:
                flush()
        except Exception as exc:  # noqa: BLE001
            self.close()
            raise TransportError("DISCONNECTED", f"串口写入失败：{exc}") from exc


class MockTransport(BaseTransport):
    """In-memory transport used by unit tests and the protocol simulator."""

    def __init__(
        self,
        *,
        fragment_size: Optional[int] = None,
        on_write: Optional[Callable[[bytes], None]] = None,
    ) -> None:
        self.fragment_size = fragment_size
        self.on_write = on_write
        self._rx = bytearray()
        self.tx_writes: list[bytes] = []
        self._connected = False
        self._lock = threading.Lock()
        self.open_count = 0
        self.close_count = 0

    def open(self) -> None:
        with self._lock:
            self._connected = True
            self.open_count += 1

    def close(self) -> None:
        with self._lock:
            self._connected = False
            self.close_count += 1

    @property
    def is_open(self) -> bool:
        with self._lock:
            return self._connected

    def inject(self, data: bytes) -> None:
        with self._lock:
            self._rx.extend(data)

    def disconnect(self) -> None:
        with self._lock:
            self._connected = False

    def reconnect(self) -> None:
        with self._lock:
            self._connected = True

    def clear_rx(self) -> None:
        with self._lock:
            self._rx.clear()

    def read(self) -> bytes:
        with self._lock:
            if not self._connected:
                raise TransportError("DISCONNECTED", "模拟串口已断开")
            if not self._rx:
                return b""
            if self.fragment_size and self.fragment_size > 0:
                n = min(self.fragment_size, len(self._rx))
            else:
                n = len(self._rx)
            chunk = bytes(self._rx[:n])
            del self._rx[:n]
            return chunk

    def write(self, data: bytes) -> None:
        with self._lock:
            if not self._connected:
                raise TransportError("DISCONNECTED", "模拟串口已断开")
            payload = bytes(data)
            self.tx_writes.append(payload)
        callback = self.on_write
        if callback is not None:
            callback(payload)


@dataclass
class RequestResult:
    request_id: int
    verb: str
    session: str
    response: Optional[Frame] = None
    responses: tuple[Frame, ...] = ()
    attempts: int = 1
    timed_out: bool = False
    fallback_status: Optional[Frame] = None
    error: Optional[str] = None

    @property
    def ok(self) -> bool:
        return self.response is not None and self.response.is_ok

    @property
    def err(self) -> bool:
        return self.response is not None and self.response.is_err

    @property
    def error_code(self) -> Optional[str]:
        if self.response is not None:
            return self.response.error_code
        return self.error


class _Pending:
    __slots__ = ("request_id", "expected_session", "multi", "responses")

    def __init__(
        self, request_id: int, expected_session: Optional[str], multi: bool
    ) -> None:
        self.request_id = request_id
        self.expected_session = expected_session
        self.multi = multi
        self.responses: list[Frame] = []


class SerialClient:
    """Threaded serial protocol client.

    One reader thread consumes bytes, decodes line frames and dispatches them
    to pending requests.  Callers (normally a background worker) block in
    :meth:`exchange`; the Tk main thread never performs serial I/O.
    """

    def __init__(
        self,
        transport: Optional[BaseTransport] = None,
        *,
        port: Optional[str] = None,
        timeout: float = 1.0,
        max_retries: int = 3,
        request_id_provider: Optional[Callable[[], int]] = None,
        on_event: Optional[Callable[[Frame], None]] = None,
        on_disconnect: Optional[Callable[[str], None]] = None,
        serial_factory: Optional[Callable[..., object]] = None,
        fragment_size: Optional[int] = None,
        trace_limit: Optional[int] = None,
        trace_entry_bytes: Optional[int] = None,
    ) -> None:
        self.transport = transport
        self.port = port
        self.timeout = float(timeout)
        self.max_retries = int(max_retries)
        self._request_id_provider = request_id_provider
        self._internal_request_id = 1
        self._on_event = on_event
        self._on_disconnect = on_disconnect
        self._serial_factory = serial_factory
        self._fragment_size = fragment_size
        trace_limit_value = (
            MAX_TRACE_ENTRIES if trace_limit is None else int(trace_limit)
        )
        if trace_limit_value < 1:
            trace_limit_value = 1
        trace_entry_bytes_value = (
            MAX_TRACE_ENTRY_BYTES
            if trace_entry_bytes is None
            else int(trace_entry_bytes)
        )
        if trace_entry_bytes_value < 1:
            trace_entry_bytes_value = 1

        self._lock = threading.RLock()
        self._condition = threading.Condition(self._lock)
        self._pending: dict[int, _Pending] = {}
        self._reader: Optional[threading.Thread] = None
        self._stop_event = threading.Event()
        self._connected = False
        self._closing = False
        self._decoder = FrameDecoder()
        self._events: Deque[Frame] = deque(maxlen=200)
        self._write_lock = threading.Lock()
        self._trace: Deque[dict[str, Any]] = deque(maxlen=trace_limit_value)
        self._trace_entry_bytes = trace_entry_bytes_value
        self._trace_dropped = 0
        self._recent_issues: Deque[dict[str, Any]] = deque(
            maxlen=MAX_RECENT_ISSUES
        )
        self._last_error: Optional[str] = None
        self._last_disconnect_reason: Optional[str] = None
        self._stats = {
            "connects": 0,
            "disconnects": 0,
            "tx_frames": 0,
            "tx_bytes": 0,
            "rx_frames": 0,
            "rx_events": 0,
            "bad_crc": 0,
            "bad_frame": 0,
            "overflow": 0,
            "bad_session": 0,
            "unsolicited": 0,
            "retries": 0,
            "timeouts": 0,
            "fallbacks": 0,
            "rx_ok_frames": 0,
            "rx_err_frames": 0,
            "decode_errors": 0,
            "io_errors": 0,
            "trace_dropped": 0,
        }

    # ------------------------------------------------------------------
    # Lifecycle
    # ------------------------------------------------------------------
    def _make_transport(self) -> BaseTransport:
        if self.transport is not None:
            return self.transport
        if not self.port:
            raise SerialClientError("NO_PORT", "未指定串口")
        transport = PyserialTransport(
            self.port, serial_factory=self._serial_factory
        )
        self.transport = transport
        return transport

    @property
    def is_connected(self) -> bool:
        with self._lock:
            return self._connected

    def open(self) -> None:
        with self._lock:
            if self._connected:
                return
            self._closing = False
            self._stop_event.clear()
        transport = self._make_transport()
        try:
            transport.open()
        except TransportError:
            raise
        except Exception as exc:  # noqa: BLE001
            raise SerialClientError("OPEN_FAILED", str(exc)) from exc
        with self._lock:
            self._connected = True
            self._decoder.reset()
            self._stats["connects"] += 1
            reader = threading.Thread(
                target=self._reader_loop,
                name="route-editor-serial-reader",
                daemon=True,
            )
            self._reader = reader
            reader.start()

    def close(self, *, release_transport: bool = True) -> None:
        with self._lock:
            self._closing = True
            self._connected = False
            self._stop_event.set()
            pending = list(self._pending.values())
            self._pending.clear()
            for p in pending:
                p.responses.clear()
            self._condition.notify_all()
        transport = self.transport
        if transport is not None and release_transport:
            try:
                transport.close()
            except Exception:
                pass
        reader = self._reader
        if reader is not None and reader is not threading.current_thread():
            reader.join(timeout=1.5)
        self._reader = None
        # Resolve waiters that woke after close.
        for p in pending:
            pass

    # ------------------------------------------------------------------
    # Bounded raw trace / decode issue diagnostics
    # ------------------------------------------------------------------
    def _record_trace(self, direction: str, data: bytes) -> None:
        if not data:
            return
        raw = bytes(data)
        preview = raw[: self._trace_entry_bytes]
        entry = {
            "time": _trace_timestamp(),
            "direction": direction,
            "length": len(raw),
            "hex": preview.hex(),
            "text": _readable_bytes(preview),
            "truncated": len(raw) > len(preview),
        }
        with self._lock:
            if (
                self._trace.maxlen is not None
                and len(self._trace) >= self._trace.maxlen
            ):
                self._trace_dropped += 1
                self._stats["trace_dropped"] = self._trace_dropped
            self._trace.append(entry)

    def _make_issue_entry(
        self, code: str, message: str, raw: bytes = b""
    ) -> dict[str, Any]:
        raw_bytes = bytes(raw) if raw else b""
        preview = raw_bytes[: self._trace_entry_bytes]
        return {
            "time": _trace_timestamp(),
            "code": str(code),
            "message": str(message),
            "length": len(raw_bytes),
            "hex": preview.hex(),
            "text": _readable_bytes(preview),
            "truncated": len(raw_bytes) > len(preview),
        }

    def _record_decoder_issues(self, previous_ids: set[int]) -> None:
        new_entries: list[dict[str, Any]] = []
        for issue in self._decoder.issues:
            if id(issue) in previous_ids:
                continue
            raw = getattr(issue, "raw", b"") or b""
            new_entries.append(
                self._make_issue_entry(issue.code, issue.message, raw)
            )
        if not new_entries:
            return
        with self._lock:
            for entry in new_entries:
                self._recent_issues.append(entry)

    # ------------------------------------------------------------------
    # Reader thread
    # ------------------------------------------------------------------
    def _reader_loop(self) -> None:
        transport = self.transport
        while not self._stop_event.is_set():
            try:
                data = transport.read() if transport is not None else b""
            except TransportError as exc:
                self._handle_disconnect(exc.message)
                return
            except Exception as exc:  # noqa: BLE001
                self._handle_disconnect(f"串口读取线程异常：{exc}")
                return
            if not data:
                # Avoid busy-spin when transport returns immediately; a serial
                # read timeout is an ordinary empty read.
                time.sleep(0.002)
                continue
            self._record_trace("RX", data)
            with self._lock:
                previous_ids = {
                    id(issue) for issue in self._decoder.issues
                }
            try:
                frames = self._decoder.feed(data)
            except Exception as exc:  # noqa: BLE001 - keep reader alive
                entry = self._make_issue_entry(
                    "DECODE_EXCEPTION",
                    f"解码异常：{type(exc).__name__}: {exc}",
                    data,
                )
                with self._lock:
                    self._stats["decode_errors"] += 1
                    self._last_error = entry["message"]
                    self._recent_issues.append(entry)
                try:
                    self._decoder.reset()
                except Exception:
                    pass
                continue
            self._record_decoder_issues(previous_ids)
            with self._lock:
                self._stats["bad_crc"] = self._decoder.stats["bad_crc"]
                self._stats["bad_frame"] = self._decoder.stats["bad_frame"]
                self._stats["overflow"] = self._decoder.stats["overflow"]
            for frame in frames:
                self._dispatch(frame)
        # Normal stop via close(); waiters are released by close().

    def _handle_disconnect(self, message: str, *, io_error: bool = True) -> None:
        callback = None
        with self._lock:
            if self._closing or not self._connected:
                return
            self._connected = False
            self._stats["disconnects"] += 1
            if io_error:
                self._stats["io_errors"] += 1
                self._last_error = message
            self._last_disconnect_reason = message
            for p in self._pending.values():
                p.responses.clear()
            self._condition.notify_all()
            callback = self._on_disconnect
        if callback is not None:
            try:
                callback(message)
            except Exception:
                pass

    def _dispatch(self, frame: Frame) -> None:
        event_callback = None
        with self._lock:
            if frame.is_event:
                self._events.append(frame)
                self._stats["rx_events"] += 1
                event_callback = self._on_event
            else:
                self._stats["rx_frames"] += 1
                if frame.is_err:
                    self._stats["rx_err_frames"] += 1
                elif frame.is_ok:
                    self._stats["rx_ok_frames"] += 1
                pending = self._pending.get(frame.request)
                if pending is None:
                    self._stats["unsolicited"] += 1
                    return
                if pending.expected_session is not None:
                    if frame.session != pending.expected_session:
                        self._stats["bad_session"] += 1
                        return
                if frame.verb not in ("OK", "ERR"):
                    self._stats["unsolicited"] += 1
                    return
                pending.responses.append(frame)
                self._condition.notify_all()
        if event_callback is not None:
            try:
                event_callback(frame)
            except Exception:
                pass

    # ------------------------------------------------------------------
    # Request handling
    # ------------------------------------------------------------------
    def _next_request_id(self) -> int:
        if self._request_id_provider is not None:
            value = self._request_id_provider()
        else:
            with self._lock:
                value = self._internal_request_id
                if value > MAX_UINT32:
                    raise SerialClientError(
                        "ID_EXHAUSTED", "请求号已用尽，需要复位并重新绑定会话"
                    )
                self._internal_request_id += 1
        if isinstance(value, bool) or not isinstance(value, int):
            raise SerialClientError("BAD_FRAME", "request_id_provider 返回非整数")
        if not 1 <= value <= MAX_UINT32:
            raise SerialClientError("BAD_FRAME", "request 号必须在 1..UINT32_MAX")
        return value

    @staticmethod
    def _is_multi_complete(responses: list[Frame], multi: bool) -> bool:
        if not responses:
            return False
        if not multi:
            return True
        for frame in responses:
            if frame.is_err:
                return True
            if (
                frame.is_ok
                and len(frame.fields) >= 4
                and frame.fields[0] == "RESULT"
                and frame.fields[3] == "END"
            ):
                return True
        return False

    def exchange(
        self,
        verb: str,
        fields: Sequence[Union[str, int]] = (),
        session: Union[int, str] = ZERO_SESSION,
        *,
        expected_session: Optional[str] = "auto",  # type: ignore[assignment]
        timeout: Optional[float] = None,
        max_retries: Optional[int] = None,
        allow_status_fallback: bool = True,
        request_id: Optional[int] = None,
        multi: Optional[bool] = None,
        on_attempt: Optional[Callable[[int, int], None]] = None,
    ) -> RequestResult:
        """Send one request and wait for its response(s).

        ``expected_session="auto"`` requires the response session to match the
        request session, except for a zero-session STATUS query which accepts
        any returned session token.  Pass ``expected_session=None`` explicitly
        to accept any response session.
        """
        sess = format_session(session)
        if expected_session == "auto":
            exp_sess = None if (is_zero_session(sess) and verb == "STATUS") else sess
        else:
            exp_sess = (
                format_session(expected_session)
                if expected_session is not None
                else None
            )
        with self._lock:
            if not self._connected:
                raise SerialClientError("NOT_CONNECTED", "串口未连接")
        if request_id is None:
            request_id = self._next_request_id()
        if not 1 <= request_id <= MAX_UINT32:
            raise SerialClientError("BAD_FRAME", "request 号必须在 1..UINT32_MAX")
        try:
            frame_bytes = encode_frame(sess, request_id, verb, fields)
        except ProtocolError as exc:
            raise SerialClientError(exc.code, exc.message) from exc
        frame_text = frame_bytes.decode("ascii").rstrip("\n")
        retries = self.max_retries if max_retries is None else int(max_retries)
        if retries < 0:
            retries = 0
        attempts_total = retries + 1
        per_attempt_timeout = self.timeout if timeout is None else float(timeout)
        is_multi = (verb == "RESULT") if multi is None else bool(multi)

        pending = _Pending(request_id, exp_sess, is_multi)
        with self._lock:
            if request_id in self._pending:
                raise SerialClientError("REQUEST_IN_USE", f"请求号 {request_id} 正在等待响应")
            self._pending[request_id] = pending

        attempts = 0
        try:
            for attempt in range(1, attempts_total + 1):
                attempts = attempt
                with self._lock:
                    if not self._connected:
                        raise SerialClientError("DISCONNECTED", "串口连接已断开")
                    pending.responses.clear()
                if on_attempt is not None:
                    try:
                        on_attempt(attempt, attempts_total)
                    except Exception:
                        pass
                try:
                    with self._write_lock:
                        self._record_trace("TX", frame_bytes)
                        self.transport.write(frame_bytes)  # type: ignore[union-attr]
                except TransportError as exc:
                    self._handle_disconnect(exc.message)
                    raise SerialClientError("DISCONNECTED", exc.message) from exc
                with self._lock:
                    self._stats["tx_frames"] += 1
                    self._stats["tx_bytes"] += len(frame_bytes)
                deadline = time.monotonic() + per_attempt_timeout
                completed = False
                with self._lock:
                    while True:
                        if self._is_multi_complete(pending.responses, is_multi):
                            completed = True
                            break
                        if not self._connected:
                            raise SerialClientError("DISCONNECTED", "等待响应期间串口断开")
                        remaining = deadline - time.monotonic()
                        if remaining <= 0:
                            break
                        self._condition.wait(remaining)
                if completed:
                    responses = tuple(pending.responses)
                    with self._lock:
                        self._pending.pop(request_id, None)
                    if is_multi:
                        response = responses[-1]
                    else:
                        response = responses[0]
                    return RequestResult(
                        request_id=request_id,
                        verb=verb,
                        session=sess,
                        response=response,
                        responses=responses,
                        attempts=attempts,
                    )
                with self._lock:
                    self._stats["timeouts"] += 1
                if attempt < attempts_total:
                    with self._lock:
                        self._stats["retries"] += 1
                    continue
            with self._lock:
                self._pending.pop(request_id, None)
            # All identical-frame retries timed out.
            fallback: Optional[RequestResult] = None
            if allow_status_fallback and verb != "STATUS":
                with self._lock:
                    self._stats["fallbacks"] += 1
                try:
                    fallback = self.exchange(
                        "STATUS",
                        (),
                        ZERO_SESSION,
                        expected_session=None,
                        timeout=per_attempt_timeout,
                        max_retries=retries,
                        allow_status_fallback=False,
                    )
                except SerialClientError:
                    fallback = None
            return RequestResult(
                request_id=request_id,
                verb=verb,
                session=sess,
                response=None,
                attempts=attempts,
                timed_out=True,
                fallback_status=(
                    fallback.response
                    if fallback is not None and not fallback.timed_out
                    else None
                ),
                error="TIMEOUT",
            )
        except SerialClientError:
            with self._lock:
                self._pending.pop(request_id, None)
            raise
        except Exception:
            with self._lock:
                self._pending.pop(request_id, None)
            raise

    # ------------------------------------------------------------------
    # Convenience helpers / diagnostics
    # ------------------------------------------------------------------
    def drain_events(self) -> list[Frame]:
        with self._lock:
            items = list(self._events)
            self._events.clear()
            return items

    def get_stats(self) -> dict[str, int | bool]:
        with self._lock:
            stats = dict(self._stats)
            stats.update(self._decoder.stats)
            stats["connected"] = self._connected
            stats["pending"] = len(self._pending)
            stats["trace_dropped"] = self._trace_dropped
        return stats

    def get_trace(self) -> list[dict[str, Any]]:
        with self._lock:
            return [dict(entry) for entry in self._trace]

    def get_recent_issues(self) -> list[dict[str, Any]]:
        with self._lock:
            return [dict(entry) for entry in self._recent_issues]

    def get_diagnostics(self) -> dict[str, Any]:
        """Return a bounded, JSON-serializable serial diagnostics snapshot."""
        stats = self.get_stats()
        with self._lock:
            trace = [dict(entry) for entry in self._trace]
            issues = [dict(entry) for entry in self._recent_issues]
            metadata = {
                "trace_limit": self._trace.maxlen,
                "trace_entry_bytes_limit": self._trace_entry_bytes,
                "trace_dropped": self._trace_dropped,
                "last_error": self._last_error,
                "last_disconnect_reason": self._last_disconnect_reason,
            }
        return {
            "connected": bool(stats.get("connected", False)),
            "stats": stats,
            "trace": trace,
            "recent_issues": issues,
            **metadata,
        }

    def get_issues(self) -> list:
        with self._lock:
            return list(self._decoder.issues)

    def clear_issue_log(self) -> None:
        with self._lock:
            self._decoder.issues.clear()
            self._recent_issues.clear()
