"""Route data model, unit conversions, validation and route_crc.

Local JSON files use lowercase policy names (``continue`` / ``stop``) and
integer millimetres / millidegrees.  Uploads use uppercase policy names
(``CONTINUE`` / ``STOP``) and a 0/1 policy byte inside ``route_crc``.
"""

from __future__ import annotations

from dataclasses import dataclass, field
import json
import math
from typing import Any, Iterable, Mapping, Optional

from .protocol import (
    ProtocolError,
    crc16_ccitt_false,
    format_crc,
    pack_route_header,
    pack_route_point,
)

FORMAT_VERSION = 1
START_HEADING_MDEG = 90000
X_MIN_MM = -2000
X_MAX_MM = 2000
Y_MIN_MM = -2000
Y_MAX_MM = 2000
MIN_POINTS = 2
MAX_POINTS = 32
MIN_SEGMENT_MM = 50
SPEED_MIN_MM_S = 50
SPEED_MAX_MM_S = 200
TURN_RATE_MIN_MDEG_S = 5000
TURN_RATE_MAX_MDEG_S = 30000
DWELL_MIN_MS = 0
DWELL_MAX_MS = 10000
VALID_POLICIES = ("continue", "stop")
POLICY_TO_PROTOCOL = {"continue": "CONTINUE", "stop": "STOP"}
POLICY_TO_BYTE = {"continue": 0, "stop": 1}

ROUTE_FIELDS = (
    "format_version",
    "name",
    "start_heading_mdeg",
    "speed_mm_s",
    "turn_rate_mdeg_s",
    "sample_failure_policy",
    "waypoints",
)
WAYPOINT_FIELDS = ("x_mm", "y_mm", "sample", "dwell_ms")


class RouteValidationError(ValueError):
    """Validation error with stable code, field path and Chinese reason."""

    def __init__(self, code: str, field_path: str, message: str) -> None:
        self.code = code
        self.field = field_path
        self.message = message
        super().__init__(f"{code}: {field_path}: {message}")


def _fail(code: str, path: str, message: str) -> None:
    raise RouteValidationError(code, path, message)


def _require_int(value: Any, path: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        _fail("TYPE", path, "必须为整数（不接受布尔或浮点）")
    return value


def _require_bool(value: Any, path: str) -> bool:
    if not isinstance(value, bool):
        _fail("TYPE", path, "必须为布尔值")
    return value


def _require_str(value: Any, path: str) -> str:
    if not isinstance(value, str):
        _fail("TYPE", path, "必须为字符串")
    return value


def round_half_away(value: float) -> int:
    """Round to nearest integer, halves away from zero."""
    if value >= 0:
        return int(math.floor(value + 0.5))
    return -int(math.floor(-value + 0.5))


def m_to_mm(value_m: float) -> int:
    return round_half_away(float(value_m) * 1000.0)


def mm_to_m(value_mm: int) -> float:
    return float(value_mm) / 1000.0


def mdeg_to_deg(value_mdeg: int) -> float:
    return float(value_mdeg) / 1000.0


def deg_to_mdeg(value_deg: float) -> int:
    return round_half_away(float(value_deg) * 1000.0)


@dataclass
class Waypoint:
    x_mm: int
    y_mm: int
    sample: bool = False
    dwell_ms: int = 0

    def validate(self, path: str = "waypoints[]") -> None:
        x = _require_int(self.x_mm, f"{path}.x_mm")
        y = _require_int(self.y_mm, f"{path}.y_mm")
        if not X_MIN_MM <= x <= X_MAX_MM:
            _fail("RANGE", f"{path}.x_mm", f"x 超出 {X_MIN_MM}..{X_MAX_MM} mm")
        if not Y_MIN_MM <= y <= Y_MAX_MM:
            _fail("RANGE", f"{path}.y_mm", f"y 超出 {Y_MIN_MM}..{Y_MAX_MM} mm")
        _require_bool(self.sample, f"{path}.sample")
        dwell = _require_int(self.dwell_ms, f"{path}.dwell_ms")
        if not DWELL_MIN_MS <= dwell <= DWELL_MAX_MS:
            _fail(
                "RANGE",
                f"{path}.dwell_ms",
                f"dwell_ms 超出 {DWELL_MIN_MS}..{DWELL_MAX_MS}",
            )

    def to_dict(self) -> dict[str, Any]:
        return {
            "x_mm": int(self.x_mm),
            "y_mm": int(self.y_mm),
            "sample": bool(self.sample),
            "dwell_ms": int(self.dwell_ms),
        }

    @classmethod
    def from_dict(
        cls, data: Any, path: str = "waypoints[]"
    ) -> "Waypoint":
        if not isinstance(data, dict):
            _fail("TYPE", path, "路点必须为 JSON 对象")
        unknown = [key for key in data if key not in WAYPOINT_FIELDS]
        if unknown:
            _fail("BAD_FIELD", f"{path}.{unknown[0]}", "未知字段")
        for key in WAYPOINT_FIELDS:
            if key not in data:
                _fail("BAD_FIELD", f"{path}.{key}", "缺少必需字段")
        x = _require_int(data["x_mm"], f"{path}.x_mm")
        y = _require_int(data["y_mm"], f"{path}.y_mm")
        sample = _require_bool(data["sample"], f"{path}.sample")
        dwell = _require_int(data["dwell_ms"], f"{path}.dwell_ms")
        waypoint = cls(x_mm=x, y_mm=y, sample=sample, dwell_ms=dwell)
        waypoint.validate(path)
        return waypoint

    def copy(self) -> "Waypoint":
        return Waypoint(self.x_mm, self.y_mm, self.sample, self.dwell_ms)


@dataclass
class Route:
    name: str = "route"
    speed_mm_s: int = 100
    turn_rate_mdeg_s: int = 20000
    sample_failure_policy: str = "continue"
    waypoints: list[Waypoint] = field(
        default_factory=lambda: [Waypoint(0, 0, False, 0)]
    )
    format_version: int = FORMAT_VERSION
    start_heading_mdeg: int = START_HEADING_MDEG

    # ------------------------------------------------------------------
    # Validation
    # ------------------------------------------------------------------
    def validate(self) -> None:
        version = _require_int(self.format_version, "format_version")
        if version != FORMAT_VERSION:
            _fail(
                "BAD_VERSION",
                "format_version",
                f"仅支持版本 {FORMAT_VERSION}，收到 {version}",
            )
        name = _require_str(self.name, "name")
        if len(name) == 0:
            _fail("TYPE", "name", "名称不能为空")
        heading = _require_int(self.start_heading_mdeg, "start_heading_mdeg")
        if heading != START_HEADING_MDEG:
            _fail(
                "INVALID_HEADING",
                "start_heading_mdeg",
                f"起点朝向固定为 {START_HEADING_MDEG} mdeg",
            )
        speed = _require_int(self.speed_mm_s, "speed_mm_s")
        if not SPEED_MIN_MM_S <= speed <= SPEED_MAX_MM_S:
            _fail(
                "RANGE",
                "speed_mm_s",
                f"速度超出 {SPEED_MIN_MM_S}..{SPEED_MAX_MM_S} mm/s",
            )
        turn_rate = _require_int(self.turn_rate_mdeg_s, "turn_rate_mdeg_s")
        if not TURN_RATE_MIN_MDEG_S <= turn_rate <= TURN_RATE_MAX_MDEG_S:
            _fail(
                "RANGE",
                "turn_rate_mdeg_s",
                f"转向速率超出 {TURN_RATE_MIN_MDEG_S}..{TURN_RATE_MAX_MDEG_S} mdeg/s",
            )
        policy = _require_str(self.sample_failure_policy, "sample_failure_policy")
        if policy not in VALID_POLICIES:
            _fail(
                "TYPE",
                "sample_failure_policy",
                "必须为小写 continue 或 stop",
            )
        points = self.waypoints
        if not isinstance(points, list):
            _fail("TYPE", "waypoints", "必须为数组")
        if not MIN_POINTS <= len(points) <= MAX_POINTS:
            _fail(
                "POINT_COUNT",
                "waypoints",
                f"点数必须为 {MIN_POINTS}..{MAX_POINTS}，收到 {len(points)}",
            )
        for index, waypoint in enumerate(points):
            if not isinstance(waypoint, Waypoint):
                _fail("TYPE", f"waypoints[{index}]", "必须为 Waypoint")
            waypoint.validate(f"waypoints[{index}]")
        first = points[0]
        if first.x_mm != 0 or first.y_mm != 0:
            _fail("START_POINT", "waypoints[0]", "起点必须固定为 (0,0)")
        for index in range(1, len(points)):
            prev = points[index - 1]
            cur = points[index]
            dx = cur.x_mm - prev.x_mm
            dy = cur.y_mm - prev.y_mm
            if dx * dx + dy * dy < MIN_SEGMENT_MM * MIN_SEGMENT_MM:
                _fail(
                    "SEGMENT_TOO_SHORT",
                    f"waypoints[{index}]",
                    f"与上一点距离小于 {MIN_SEGMENT_MM} mm",
                )

    # ------------------------------------------------------------------
    # Editing helpers (all-or-nothing, keep the existing route on error)
    # ------------------------------------------------------------------
    def waypoint_count(self) -> int:
        return len(self.waypoints)

    def sample_indices(self) -> list[int]:
        return [i for i, wp in enumerate(self.waypoints) if wp.sample]

    def add_waypoint(
        self, x_mm: int, y_mm: int, sample: bool = False, dwell_ms: int = 0
    ) -> int:
        index = len(self.waypoints)
        if index >= MAX_POINTS:
            _fail(
                "POINT_COUNT",
                "waypoints",
                f"点数已达上限 {MAX_POINTS}",
            )
        if (
            isinstance(x_mm, bool)
            or not isinstance(x_mm, int)
            or isinstance(y_mm, bool)
            or not isinstance(y_mm, int)
        ):
            _fail("TYPE", "waypoints[]", "坐标必须为整数毫米")
        if not (X_MIN_MM <= x_mm <= X_MAX_MM and Y_MIN_MM <= y_mm <= Y_MAX_MM):
            _fail(
                "RANGE",
                "waypoints[]",
                f"坐标超出 [{X_MIN_MM},{X_MAX_MM}] mm 范围",
            )
        if index == 0:
            if x_mm != 0 or y_mm != 0:
                _fail("START_POINT", "waypoints[0]", "起点必须固定为 (0,0)")
        else:
            prev = self.waypoints[-1]
            dx = x_mm - prev.x_mm
            dy = y_mm - prev.y_mm
            if dx * dx + dy * dy < MIN_SEGMENT_MM * MIN_SEGMENT_MM:
                _fail(
                    "SEGMENT_TOO_SHORT",
                    f"waypoints[{index}]",
                    f"与上一点距离小于 {MIN_SEGMENT_MM} mm",
                )
        new_wp = Waypoint(x_mm, y_mm, bool(sample), int(dwell_ms))
        new_wp.validate(f"waypoints[{index}]")
        self.waypoints.append(new_wp)
        return index

    def remove_waypoint(self, index: int) -> Waypoint:
        if not isinstance(index, int) or isinstance(index, bool):
            _fail("TYPE", "waypoints", "索引必须为整数")
        if index == 0:
            _fail("BAD_FIELD", "waypoints[0]", "固定起点不可删除")
        if index < 0 or index >= len(self.waypoints):
            _fail("RANGE", "waypoints", "索引超出范围")
        candidate = self.waypoints[:index] + self.waypoints[index + 1 :]
        for i in range(1, len(candidate)):
            dx = candidate[i].x_mm - candidate[i - 1].x_mm
            dy = candidate[i].y_mm - candidate[i - 1].y_mm
            if dx * dx + dy * dy < MIN_SEGMENT_MM * MIN_SEGMENT_MM:
                _fail(
                    "SEGMENT_TOO_SHORT",
                    f"waypoints[{i}]",
                    f"删除后与上一点距离小于 {MIN_SEGMENT_MM} mm",
                )
        removed = self.waypoints.pop(index)
        return removed

    # ------------------------------------------------------------------
    # Serialization
    # ------------------------------------------------------------------
    def to_dict(self) -> dict[str, Any]:
        self.validate()
        return {
            "format_version": FORMAT_VERSION,
            "name": self.name,
            "start_heading_mdeg": START_HEADING_MDEG,
            "speed_mm_s": int(self.speed_mm_s),
            "turn_rate_mdeg_s": int(self.turn_rate_mdeg_s),
            "sample_failure_policy": self.sample_failure_policy,
            "waypoints": [wp.to_dict() for wp in self.waypoints],
        }

    def to_json_text(self) -> str:
        return json.dumps(self.to_dict(), ensure_ascii=False, indent=2) + "\n"

    @classmethod
    def from_dict(cls, data: Any) -> "Route":
        if not isinstance(data, dict):
            _fail("TYPE", "$", "路线文件顶层必须为 JSON 对象")
        unknown = [key for key in data if key not in ROUTE_FIELDS]
        if unknown:
            _fail("BAD_FIELD", unknown[0], "未知字段")
        for key in ROUTE_FIELDS:
            if key not in data:
                _fail("BAD_FIELD", key, "缺少必需字段")
        version = _require_int(data["format_version"], "format_version")
        if version != FORMAT_VERSION:
            _fail(
                "BAD_VERSION",
                "format_version",
                f"仅支持版本 {FORMAT_VERSION}，收到 {version}",
            )
        name = _require_str(data["name"], "name")
        heading = _require_int(data["start_heading_mdeg"], "start_heading_mdeg")
        if heading != START_HEADING_MDEG:
            _fail(
                "INVALID_HEADING",
                "start_heading_mdeg",
                f"起点朝向固定为 {START_HEADING_MDEG} mdeg",
            )
        speed = _require_int(data["speed_mm_s"], "speed_mm_s")
        turn_rate = _require_int(data["turn_rate_mdeg_s"], "turn_rate_mdeg_s")
        policy = _require_str(
            data["sample_failure_policy"], "sample_failure_policy"
        )
        raw_points = data["waypoints"]
        if not isinstance(raw_points, list):
            _fail("TYPE", "waypoints", "必须为数组")
        points = [
            Waypoint.from_dict(item, f"waypoints[{i}]")
            for i, item in enumerate(raw_points)
        ]
        route = cls(
            name=name,
            speed_mm_s=speed,
            turn_rate_mdeg_s=turn_rate,
            sample_failure_policy=policy,
            waypoints=points,
            format_version=version,
            start_heading_mdeg=heading,
        )
        route.validate()
        return route

    @classmethod
    def from_json_text(cls, text: str) -> "Route":
        try:
            data = json.loads(text)
        except json.JSONDecodeError as exc:
            raise RouteValidationError(
                "BAD_JSON", "$", f"JSON 解析失败：{exc.msg}"
            ) from exc
        return cls.from_dict(data)

    def copy(self) -> "Route":
        route = Route(
            name=self.name,
            speed_mm_s=self.speed_mm_s,
            turn_rate_mdeg_s=self.turn_rate_mdeg_s,
            sample_failure_policy=self.sample_failure_policy,
            waypoints=[wp.copy() for wp in self.waypoints],
            format_version=self.format_version,
            start_heading_mdeg=self.start_heading_mdeg,
        )
        return route

    # ------------------------------------------------------------------
    # Protocol encoding
    # ------------------------------------------------------------------
    def policy_protocol(self) -> str:
        if self.sample_failure_policy not in POLICY_TO_PROTOCOL:
            _fail(
                "TYPE",
                "sample_failure_policy",
                "必须为小写 continue 或 stop",
            )
        return POLICY_TO_PROTOCOL[self.sample_failure_policy]

    def policy_byte(self) -> int:
        if self.sample_failure_policy not in POLICY_TO_BYTE:
            _fail(
                "TYPE",
                "sample_failure_policy",
                "必须为小写 continue 或 stop",
            )
        return POLICY_TO_BYTE[self.sample_failure_policy]

    def route_crc_bytes(self, route_id: int) -> bytes:
        """Canonical unpadded little-endian byte sequence for route_crc."""
        self.validate()
        parts = [
            pack_route_header(
                route_id,
                len(self.waypoints),
                self.speed_mm_s,
                self.turn_rate_mdeg_s,
                self.policy_byte(),
            )
        ]
        for wp in self.waypoints:
            parts.append(
                pack_route_point(wp.x_mm, wp.y_mm, wp.sample, wp.dwell_ms)
            )
        return b"".join(parts)

    def route_crc(self, route_id: int) -> int:
        return crc16_ccitt_false(self.route_crc_bytes(route_id))

    def route_crc_hex(self, route_id: int) -> str:
        return format_crc(self.route_crc(route_id))

    def route_crc_field(self, route_id: int) -> str:
        """Decimal COMMIT wire field per contracts section 3."""
        return str(self.route_crc(route_id))


def compute_route_crc(route_id: int, route: Route) -> int:
    return route.route_crc(route_id)


def canonical_route_crc_bytes(route_id: int, route: Route) -> bytes:
    return route.route_crc_bytes(route_id)


def policy_from_protocol(token: str) -> str:
    mapping = {"CONTINUE": "continue", "STOP": "stop"}
    if token not in mapping:
        _fail("TYPE", "sample_failure_policy", "协议策略必须为 CONTINUE 或 STOP")
    return mapping[token]


def segment_length_mm(a: Waypoint, b: Waypoint) -> float:
    return math.hypot(b.x_mm - a.x_mm, b.y_mm - a.y_mm)
