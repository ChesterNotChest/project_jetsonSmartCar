"""v1 ASCII line-frame protocol for the route_car serial service.

Frame layout (without the leading ``@`` and trailing newline)::

    1|<session>|<request>|<verb>[|<field>...]|<crc>

The CRC is CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, xorout 0, no
reflection) over the ASCII bytes from ``1`` through the last data field,
excluding ``@``, the separator ``|`` before the CRC, the CRC itself and the
newline.  The CRC is formatted as four uppercase hexadecimal digits.
"""

from __future__ import annotations

from dataclasses import dataclass
import re
import struct
from typing import Iterable, Optional, Sequence, Union

FRAME_VERSION = 1
MAX_FRAME_BYTES = 256
ZERO_SESSION = "0000000000000000"
MAX_UINT32 = 0xFFFFFFFF
MIN_REQUEST = 1

# Error codes used by ERR frames (the client also accepts unknown future codes
# from the MCU and displays them verbatim).
ERROR_CODES = (
    "BAD_FRAME",
    "BAD_CRC",
    "OVERFLOW",
    "RANGE",
    "BAD_VERSION",
    "SESSION_BUSY",
    "BAD_SESSION",
    "REQUEST_CONFLICT",
    "STALE_REQUEST",
    "STALE_ROUTE",
    "STALE_RUN",
    "BUSY",
    "NO_ROUTE",
    "INCOMPLETE",
    "ROUTE_CRC",
    "NOT_CALIBRATED",
    "NO_RESULT",
    "BAD_RUN",
    "RESULT_CHANGED",
    "INVALID_HEADING",
    "BAD_ACTION",
    "FAULT",
    "NO_SAVED",
    "FLASH_IO",
)

_SESSION_RE = re.compile(r"^[0-9A-F]{16}$")
_CRC_RE = re.compile(r"^[0-9A-F]{4}$")
_VERB_RE = re.compile(r"^[A-Z][A-Z0-9_]*$")
_UINT_RE = re.compile(r"^(0|[1-9][0-9]*)$")
_INT_RE = re.compile(r"^-?(0|[1-9][0-9]*)$")


class ProtocolError(Exception):
    """Protocol level error carrying a stable ASCII error code."""

    def __init__(self, code: str, message: str = "") -> None:
        self.code = code
        self.message = message or code
        super().__init__(f"{code}: {self.message}")


class DecodeIssue:
    """A rejected incoming line kept in the bounded decoder issue log."""

    __slots__ = ("code", "message", "raw")

    def __init__(self, code: str, message: str, raw: bytes = b"") -> None:
        self.code = code
        self.message = message
        self.raw = raw

    def __repr__(self) -> str:  # pragma: no cover - debugging helper
        return f"DecodeIssue({self.code!r}, {self.message!r})"


@dataclass(frozen=True)
class Frame:
    """A decoded ASCII line frame."""

    version: int
    session: str
    request: int
    verb: str
    fields: tuple[str, ...]
    crc: str
    raw: str = ""

    @property
    def is_ok(self) -> bool:
        return self.verb == "OK"

    @property
    def is_err(self) -> bool:
        return self.verb == "ERR"

    @property
    def is_event(self) -> bool:
        return self.verb == "EVENT"

    @property
    def action(self) -> str:
        """Original verb for OK/ERR responses, event type for EVENT."""
        if self.verb in ("OK", "ERR", "EVENT") and self.fields:
            return self.fields[0]
        return self.verb

    @property
    def payload(self) -> tuple[str, ...]:
        """Fields after the original verb (or event type)."""
        if self.verb in ("OK", "ERR", "EVENT") and self.fields:
            return self.fields[1:]
        return self.fields

    @property
    def error_code(self) -> Optional[str]:
        if self.verb == "ERR" and len(self.fields) >= 2:
            return self.fields[1]
        return None

    def encode(self) -> bytes:
        return encode_frame(
            self.session, self.request, self.verb, self.fields
        )


def crc16_ccitt_false(data: Union[bytes, bytearray, str]) -> int:
    """Return CRC-16/CCITT-FALSE over *data*.

    Reference vector: ``crc16_ccitt_false(b"123456789") == 0x29B1``.
    """
    if isinstance(data, str):
        data = data.encode("ascii")
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def format_crc(value: int) -> str:
    return f"{value & 0xFFFF:04X}"


def format_session(value: Union[int, str]) -> str:
    if isinstance(value, int):
        if value < 0 or value > 0xFFFFFFFFFFFFFFFF:
            raise ProtocolError("BAD_FRAME", "session 超出 64-bit 范围")
        return f"{value:016X}"
    text = str(value).strip().upper()
    if not _SESSION_RE.match(text):
        raise ProtocolError("BAD_FRAME", "session 必须为 16 位十六进制")
    return text


def is_zero_session(session: str) -> bool:
    return session.upper() == ZERO_SESSION


def _validate_field_text(field: str) -> str:
    if not isinstance(field, str):
        field = str(field)
    if not field:
        raise ProtocolError("BAD_FRAME", "字段不能为空")
    for ch in field:
        if ord(ch) < 0x20 or ch in "|\r\n@":
            raise ProtocolError("BAD_FRAME", "字段包含非法分隔或控制字符")
        if ord(ch) > 0x7E:
            raise ProtocolError("BAD_FRAME", "协议字段必须为 ASCII")
    return field


def encode_frame(
    session: Union[int, str],
    request: int,
    verb: str,
    fields: Iterable[Union[str, int]] = (),
) -> bytes:
    """Encode a v1 frame to bytes including the trailing ``\n``.

    ``request`` must be 0..UINT32_MAX (0 is reserved for EVENT frames).
    Command requests created by the client use 1..UINT32_MAX.
    """
    sess = format_session(session)
    if isinstance(request, bool) or not isinstance(request, int):
        raise ProtocolError("BAD_FRAME", "request 必须为整数")
    if request < 0 or request > MAX_UINT32:
        raise ProtocolError("BAD_FRAME", "request 超出 uint32 范围")
    if not isinstance(verb, str) or not _VERB_RE.match(verb):
        raise ProtocolError("BAD_FRAME", "verb 必须为大写 ASCII 标识符")
    if request == 0 and verb != "EVENT":
        raise ProtocolError("BAD_FRAME", "request=0 仅用于 EVENT 帧")
    text_fields = [_validate_field_text(f) for f in fields]
    inner = f"{FRAME_VERSION}|{sess}|{request}|{verb}"
    if text_fields:
        inner += "|" + "|".join(text_fields)
    crc = crc16_ccitt_false(inner.encode("ascii"))
    frame = f"@{inner}|{crc:04X}\n"
    raw = frame.encode("ascii")
    if len(raw) > MAX_FRAME_BYTES:
        raise ProtocolError(
            "OVERFLOW", f"完整帧 {len(raw)} 字节超过 {MAX_FRAME_BYTES} 字节上限"
        )
    return raw


def decode_frame(raw: Union[bytes, bytearray, str]) -> Frame:
    """Decode one complete frame line (with or without trailing newline)."""
    if isinstance(raw, (bytes, bytearray)):
        try:
            raw_bytes = bytes(raw)
            line = raw_bytes.decode("ascii")
        except UnicodeDecodeError as exc:
            raise ProtocolError("BAD_FRAME", "帧不是 ASCII") from exc
    else:
        if not isinstance(raw, str):
            raise ProtocolError("BAD_FRAME", "帧类型非法")
        line = raw
        try:
            raw_bytes = line.encode("ascii")
        except UnicodeEncodeError as exc:
            raise ProtocolError("BAD_FRAME", "帧不是 ASCII") from exc

    if len(raw_bytes) > MAX_FRAME_BYTES:
        raise ProtocolError("OVERFLOW", "完整帧超过 256 字节上限")
    if line.endswith("\n"):
        line = line[:-1]
    if line.endswith("\r"):
        line = line[:-1]
    if not line:
        raise ProtocolError("BAD_FRAME", "空帧")
    if not line.startswith("@"):
        raise ProtocolError("BAD_FRAME", "帧必须以 @ 开始")
    body = line[1:]
    parts = body.split("|")
    if len(parts) < 5:
        raise ProtocolError("BAD_FRAME", "帧字段不足")
    version_s, session_s, request_s, verb_s = parts[0:4]
    crc_s = parts[-1]
    fields = tuple(parts[4:-1])
    if version_s != str(FRAME_VERSION):
        raise ProtocolError("BAD_VERSION", f"不支持的帧版本 {version_s}")
    if not _SESSION_RE.match(session_s):
        raise ProtocolError("BAD_FRAME", "session 格式非法")
    if not _UINT_RE.match(request_s):
        raise ProtocolError("BAD_FRAME", "request 格式非法")
    request = int(request_s)
    if request > MAX_UINT32:
        raise ProtocolError("BAD_FRAME", "request 超出 uint32 范围")
    if not _VERB_RE.match(verb_s):
        raise ProtocolError("BAD_FRAME", "verb 格式非法")
    if request == 0 and verb_s != "EVENT":
        raise ProtocolError("BAD_FRAME", "request=0 仅用于 EVENT 帧")
    if not _CRC_RE.match(crc_s):
        raise ProtocolError("BAD_CRC", "CRC 必须为 4 位大写十六进制")
    for field in fields:
        if not field:
            raise ProtocolError("BAD_FRAME", "字段不能为空")
        try:
            _validate_field_text(field)
        except ProtocolError as exc:
            raise ProtocolError("BAD_FRAME", exc.message) from exc
    expected = crc16_ccitt_false("|".join(parts[:-1]).encode("ascii"))
    if f"{expected:04X}" != crc_s:
        raise ProtocolError("BAD_CRC", "CRC 校验失败")
    return Frame(
        version=FRAME_VERSION,
        session=session_s,
        request=request,
        verb=verb_s,
        fields=fields,
        crc=crc_s,
        raw=line,
    )


def parse_int(
    token: Union[str, int],
    name: str = "value",
    minimum: Optional[int] = None,
    maximum: Optional[int] = None,
) -> int:
    """Parse a strict decimal protocol integer with optional bounds."""
    if isinstance(token, bool):
        raise ProtocolError("BAD_FRAME", f"{name} 必须为十进制整数")
    if isinstance(token, int):
        value = token
    else:
        if not isinstance(token, str) or not _INT_RE.match(token):
            raise ProtocolError("BAD_FRAME", f"{name} 必须为十进制整数")
        value = int(token, 10)
    if minimum is not None and value < minimum:
        raise ProtocolError("RANGE", f"{name} 小于下限 {minimum}")
    if maximum is not None and value > maximum:
        raise ProtocolError("RANGE", f"{name} 超过上限 {maximum}")
    return value


def parse_uint(
    token: Union[str, int],
    name: str = "value",
    minimum: int = 0,
    maximum: int = MAX_UINT32,
) -> int:
    value = parse_int(token, name)
    if value < 0 or not _UINT_RE.match(str(value)):
        raise ProtocolError("BAD_FRAME", f"{name} 必须为非负十进制整数")
    if value < minimum or value > maximum:
        raise ProtocolError("RANGE", f"{name} 超出范围 {minimum}..{maximum}")
    return value


def format_route_crc_field(value: int) -> str:
    """Wire representation of route_crc in COMMIT/COMMIT responses.

    Contracts section 3 specifies decimal numbers for fields; the C firmware
    parses route_crc with ``protocol_parse_u32`` (decimal) and prints it with
    ``%lu``.  The 4-digit uppercase hex form is kept only for display/tests.
    """
    if not 0 <= int(value) <= 0xFFFF:
        raise ProtocolError("RANGE", "route_crc 超出 16-bit 范围")
    return str(int(value))


def parse_route_crc(token: Union[str, int]) -> int:
    """Parse a route_crc field (decimal per contract, hex display accepted)."""
    if isinstance(token, bool):
        raise ProtocolError("BAD_FRAME", "route_crc 格式非法")
    if isinstance(token, int):
        value = token
    else:
        text = str(token).strip()
        if re.match(r"^[0-9]+$", text):
            # Contract fields use decimal; a 4-digit decimal must not be
            # mistaken for hex (for example 4660 is 0x1234 in hex).
            value = int(text, 10)
        elif re.match(r"^[0-9A-Fa-f]{4}$", text) and re.search(r"[A-Fa-f]", text):
            value = int(text, 16)
        else:
            raise ProtocolError("BAD_FRAME", "route_crc 格式非法")
    if value < 0 or value > 0xFFFF:
        raise ProtocolError("RANGE", "route_crc 超出 16-bit 范围")
    return value


class FrameDecoder:
    """Incremental line-frame reassembler with bounded statistics."""

    def __init__(self, max_frame_bytes: int = MAX_FRAME_BYTES, issue_limit: int = 64) -> None:
        self.max_frame_bytes = max_frame_bytes
        self.issue_limit = issue_limit
        self._buffer = bytearray()
        self._discarding = False
        self.stats = {
            "rx_bytes": 0,
            "frames": 0,
            "bad_crc": 0,
            "bad_frame": 0,
            "overflow": 0,
        }
        self.issues: list[DecodeIssue] = []

    def reset(self) -> None:
        self._buffer.clear()
        self._discarding = False

    def _add_issue(self, code: str, message: str, raw: bytes = b"") -> None:
        if len(self.issues) >= self.issue_limit:
            del self.issues[0 : len(self.issues) - self.issue_limit + 1]
        self.issues.append(DecodeIssue(code, message, raw))

    def feed(self, data: Union[bytes, bytearray]) -> list[Frame]:
        """Feed arbitrary byte chunks; return all newly completed valid frames."""
        frames: list[Frame] = []
        if not data:
            return frames
        if isinstance(data, str):
            data = data.encode("utf-8")
        self.stats["rx_bytes"] += len(data)
        for byte in bytes(data):
            if self._discarding:
                if byte == 0x0A:  # '\n'
                    self._discarding = False
                continue
            if byte == 0x0A:
                line = bytes(self._buffer)
                self._buffer.clear()
                if len(line) + 1 > self.max_frame_bytes:
                    self.stats["overflow"] += 1
                    self._add_issue(
                        "OVERFLOW",
                        f"完整帧 {len(line) + 1} 字节超过 {self.max_frame_bytes} 字节上限",
                        line,
                    )
                    continue
                try:
                    frame = decode_frame(line + b"\n")
                except ProtocolError as exc:
                    if exc.code == "OVERFLOW":
                        self.stats["overflow"] += 1
                    elif exc.code == "BAD_CRC":
                        self.stats["bad_crc"] += 1
                    else:
                        self.stats["bad_frame"] += 1
                    self._add_issue(exc.code, exc.message, line)
                    continue
                self.stats["frames"] += 1
                frames.append(frame)
                continue

            self._buffer.append(byte)
            # A valid frame including '\n' is at most max_frame_bytes.  Once
            # the buffered content reaches that size without a newline, no
            # valid frame can be completed.
            if len(self._buffer) >= self.max_frame_bytes:
                raw = bytes(self._buffer)
                self._buffer.clear()
                self._discarding = True
                self.stats["overflow"] += 1
                self._add_issue(
                    "OVERFLOW",
                    f"帧超过 {self.max_frame_bytes} 字节上限，丢弃至下一换行",
                    raw,
                )
        return frames


def build_event(session: Union[int, str], event_type: str, fields: Sequence[Union[str, int]] = ()) -> bytes:
    return encode_frame(session, 0, "EVENT", [event_type, *fields])


def build_ok(session: Union[int, str], request: int, action: str, fields: Sequence[Union[str, int]] = ()) -> bytes:
    return encode_frame(session, request, "OK", [action, *fields])


def build_err(session: Union[int, str], request: int, action: str, code: str) -> bytes:
    return encode_frame(session, request, "ERR", [action, code])


def pack_route_header(
    route_id: int,
    count: int,
    speed_mm_s: int,
    turn_rate_mdeg_s: int,
    policy_byte: int,
) -> bytes:
    """Little-endian header used in route_crc (no padding)."""
    if not 0 <= route_id <= MAX_UINT32:
        raise ProtocolError("RANGE", "route_id 超出 uint32 范围")
    if not 0 <= count <= 0xFFFF:
        raise ProtocolError("RANGE", "count 超出 uint16 范围")
    if not 0 <= speed_mm_s <= 0xFFFF:
        raise ProtocolError("RANGE", "speed 超出 uint16 范围")
    if not 0 <= turn_rate_mdeg_s <= MAX_UINT32:
        raise ProtocolError("RANGE", "turn_rate 超出 uint32 范围")
    if policy_byte not in (0, 1):
        raise ProtocolError("RANGE", "policy 字节必须为 0 或 1")
    return struct.pack(
        "<IHHIB", route_id, count, speed_mm_s, turn_rate_mdeg_s, policy_byte
    )


def pack_route_point(x_mm: int, y_mm: int, sample: bool, dwell_ms: int) -> bytes:
    if not -0x80000000 <= x_mm <= 0x7FFFFFFF:
        raise ProtocolError("RANGE", "x_mm 超出 int32 范围")
    if not -0x80000000 <= y_mm <= 0x7FFFFFFF:
        raise ProtocolError("RANGE", "y_mm 超出 int32 范围")
    if not 0 <= dwell_ms <= 0xFFFF:
        raise ProtocolError("RANGE", "dwell_ms 超出 uint16 范围")
    return struct.pack("<iiBH", x_mm, y_mm, 1 if sample else 0, dwell_ms)
