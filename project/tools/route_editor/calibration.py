"""Calibration JSON schema, validation and CALIBRATE action sequence.

The schema follows ``02-calibrate-wheel-motion/design.md`` sections 6-7.
All numeric fields are integers; booleans are rejected as integers.
"""

from __future__ import annotations

from dataclasses import dataclass
from datetime import date as _date, datetime
import json
import os
from pathlib import Path
import re
from typing import Any, Mapping, Optional, Sequence, Union

from .file_store import FileStoreError, SaveResult, save_json_atomic
from .protocol import MAX_UINT32, Frame, ProtocolError, parse_int

FORMAT_VERSION = 1
WHEEL_NAMES = ("fl", "fr", "rl", "rr")
WHEEL_INDEX = {name: index for index, name in enumerate(WHEEL_NAMES)}
WHEEL_LABELS = {"fl": "FL 左前", "fr": "FR 右前", "rl": "RL 左后", "rr": "RR 右后"}

MAP_MIN, MAP_MAX = 1, 4
COUNTS_PER_M_MIN, COUNTS_PER_M_MAX = 100, 200000
PWM_START_MIN, PWM_START_MAX = 200, 4000
PWM_DEADZONE_MIN = 0
SPEED_DEADZONE_MIN, SPEED_DEADZONE_MAX = 0, 50
FORWARD_SCALE_MIN, FORWARD_SCALE_MAX = 800, 1200
TRACK_MIN, TRACK_MAX = 50, 1000
TURN_SCALE_MIN, TURN_SCALE_MAX = 500, 1500
MAX_SPEED_MIN, MAX_SPEED_MAX = 50, 200
PWM_MAX_MIN, PWM_MAX_MAX = 200, 4000
CAL_VERSION_MIN, CAL_VERSION_MAX = 1, MAX_UINT32

CALIBRATION_FIELDS = (
    "format_version",
    "calibration_version",
    "date",
    "ground",
    "load",
    "firmware_sha256",
    "wheel_map",
    "encoder_sign",
    "motor_sign",
    "wheels",
    "turn",
    "limits",
)
WHEEL_PARAM_FIELDS = (
    "counts_per_m",
    "pwm_start",
    "pwm_deadzone",
    "speed_deadzone_mm_s",
)
TURN_FIELDS = (
    "forward_scale_permille",
    "effective_track_mm",
    "scale_permille",
)
LIMIT_FIELDS = ("max_speed_mm_s", "pwm_max")
GET_SECTIONS = ("STATUS", "MAP", "SIGNS", "WHEEL", "TURN", "LIMITS", "TEST")

_SHA256_RE = re.compile(r"^[0-9a-fA-F]{64}$")
_DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


class CalibrationValidationError(ValueError):
    def __init__(self, code: str, path: str, message: str) -> None:
        self.code = code
        self.path = path
        self.message = message
        super().__init__(f"{code}: {path}: {message}")


def _fail(code: str, path: str, message: str) -> None:
    raise CalibrationValidationError(code, path, message)


def _int(value: Any, path: str, lo: int, hi: int) -> int:
    if isinstance(value, bool) or not isinstance(value, int):
        _fail("TYPE", path, f"必须为整数（范围 {lo}..{hi}）")
    if not lo <= value <= hi:
        _fail("RANGE", path, f"超出范围 {lo}..{hi}，收到 {value}")
    return value


def _str(value: Any, path: str, non_empty: bool = True) -> str:
    if not isinstance(value, str):
        _fail("TYPE", path, "必须为字符串")
    if non_empty and not value.strip():
        _fail("TYPE", path, "不能为空")
    return value


def _check_fields(data: Mapping[str, Any], fields: Sequence[str], path: str) -> None:
    if not isinstance(data, Mapping):
        _fail("TYPE", path or "$", "必须为 JSON 对象")
    for key in data:
        if key not in fields:
            _fail("BAD_FIELD", f"{path}.{key}" if path else key, "未知字段")
    for key in fields:
        if key not in data:
            _fail("BAD_FIELD", f"{path}.{key}" if path else key, "缺少必需字段")


def _sign(value: Any, path: str) -> int:
    if isinstance(value, bool) or not isinstance(value, int) or value not in (-1, 1):
        _fail("RANGE", path, "符号必须为 +1 或 -1")
    return value


@dataclass
class Calibration:
    format_version: int
    calibration_version: int
    date: str
    ground: str
    load: str
    firmware_sha256: str
    wheel_map: dict[str, int]
    encoder_sign: dict[str, int]
    motor_sign: dict[str, int]
    wheels: dict[str, dict[str, int]]
    turn: dict[str, int]
    limits: dict[str, int]

    def validate(self) -> None:
        if isinstance(self.format_version, bool) or not isinstance(self.format_version, int):
            _fail("TYPE", "format_version", "必须为整数")
        if self.format_version != FORMAT_VERSION:
            _fail(
                "BAD_VERSION",
                "format_version",
                f"仅支持版本 {FORMAT_VERSION}，收到 {self.format_version}",
            )
        _int(
            self.calibration_version,
            "calibration_version",
            CAL_VERSION_MIN,
            CAL_VERSION_MAX,
        )
        date_s = _str(self.date, "date")
        if not _DATE_RE.match(date_s):
            _fail("TYPE", "date", "日期格式必须为 YYYY-MM-DD")
        try:
            datetime.strptime(date_s, "%Y-%m-%d")
        except ValueError as exc:
            _fail("RANGE", "date", f"无效日期：{exc}")
        _str(self.ground, "ground")
        _str(self.load, "load")
        sha = _str(self.firmware_sha256, "firmware_sha256")
        if not _SHA256_RE.match(sha):
            _fail("TYPE", "firmware_sha256", "必须为 64 位十六进制 SHA-256")

        _check_fields(self.wheel_map, WHEEL_NAMES, "wheel_map")
        maps = [
            _int(self.wheel_map[name], f"wheel_map.{name}", MAP_MIN, MAP_MAX)
            for name in WHEEL_NAMES
        ]
        if sorted(maps) != [1, 2, 3, 4]:
            _fail("RANGE", "wheel_map", "FL/FR/RL/RR 映射必须为 1..4 的排列")

        for name_key, sign_dict in (
            ("encoder_sign", self.encoder_sign),
            ("motor_sign", self.motor_sign),
        ):
            _check_fields(sign_dict, WHEEL_NAMES, name_key)
            for wheel in WHEEL_NAMES:
                _sign(sign_dict[wheel], f"{name_key}.{wheel}")

        _check_fields(self.wheels, WHEEL_NAMES, "wheels")
        pwm_starts: list[int] = []
        for wheel in WHEEL_NAMES:
            wheel_path = f"wheels.{wheel}"
            params = self.wheels[wheel]
            _check_fields(params, WHEEL_PARAM_FIELDS, wheel_path)
            counts = _int(
                params["counts_per_m"],
                f"{wheel_path}.counts_per_m",
                COUNTS_PER_M_MIN,
                COUNTS_PER_M_MAX,
            )
            pwm_start = _int(
                params["pwm_start"],
                f"{wheel_path}.pwm_start",
                PWM_START_MIN,
                PWM_START_MAX,
            )
            _int(
                params["pwm_deadzone"],
                f"{wheel_path}.pwm_deadzone",
                PWM_DEADZONE_MIN,
                pwm_start,
            )
            _int(
                params["speed_deadzone_mm_s"],
                f"{wheel_path}.speed_deadzone_mm_s",
                SPEED_DEADZONE_MIN,
                SPEED_DEADZONE_MAX,
            )
            pwm_starts.append(pwm_start)

        _check_fields(self.turn, TURN_FIELDS, "turn")
        _int(
            self.turn["forward_scale_permille"],
            "turn.forward_scale_permille",
            FORWARD_SCALE_MIN,
            FORWARD_SCALE_MAX,
        )
        _int(
            self.turn["effective_track_mm"],
            "turn.effective_track_mm",
            TRACK_MIN,
            TRACK_MAX,
        )
        _int(
            self.turn["scale_permille"],
            "turn.scale_permille",
            TURN_SCALE_MIN,
            TURN_SCALE_MAX,
        )

        _check_fields(self.limits, LIMIT_FIELDS, "limits")
        _int(
            self.limits["max_speed_mm_s"],
            "limits.max_speed_mm_s",
            MAX_SPEED_MIN,
            MAX_SPEED_MAX,
        )
        pwm_max = _int(
            self.limits["pwm_max"],
            "limits.pwm_max",
            PWM_MAX_MIN,
            PWM_MAX_MAX,
        )
        if pwm_max < max(pwm_starts):
            _fail(
                "RANGE",
                "limits.pwm_max",
                f"pwm_max={pwm_max} 小于最大 pwm_start={max(pwm_starts)}",
            )

    def to_dict(self) -> dict[str, Any]:
        self.validate()
        return {
            "format_version": FORMAT_VERSION,
            "calibration_version": int(self.calibration_version),
            "date": self.date,
            "ground": self.ground,
            "load": self.load,
            "firmware_sha256": self.firmware_sha256,
            "wheel_map": {name: int(self.wheel_map[name]) for name in WHEEL_NAMES},
            "encoder_sign": {
                name: int(self.encoder_sign[name]) for name in WHEEL_NAMES
            },
            "motor_sign": {
                name: int(self.motor_sign[name]) for name in WHEEL_NAMES
            },
            "wheels": {
                name: {key: int(self.wheels[name][key]) for key in WHEEL_PARAM_FIELDS}
                for name in WHEEL_NAMES
            },
            "turn": {key: int(self.turn[key]) for key in TURN_FIELDS},
            "limits": {key: int(self.limits[key]) for key in LIMIT_FIELDS},
        }

    def to_json_text(self) -> str:
        return json.dumps(self.to_dict(), ensure_ascii=False, indent=2) + "\n"

    @classmethod
    def from_dict(cls, data: Any) -> "Calibration":
        _check_fields(data, CALIBRATION_FIELDS, "")
        version = data["format_version"]
        if isinstance(version, bool) or not isinstance(version, int):
            _fail("TYPE", "format_version", "必须为整数")
        if version != FORMAT_VERSION:
            _fail(
                "BAD_VERSION",
                "format_version",
                f"仅支持版本 {FORMAT_VERSION}，收到 {version}",
            )
        cal = cls(
            format_version=version,
            calibration_version=data["calibration_version"],
            date=data["date"],
            ground=data["ground"],
            load=data["load"],
            firmware_sha256=data["firmware_sha256"],
            wheel_map=dict(data["wheel_map"]) if isinstance(data["wheel_map"], dict) else data["wheel_map"],
            encoder_sign=dict(data["encoder_sign"]) if isinstance(data["encoder_sign"], dict) else data["encoder_sign"],
            motor_sign=dict(data["motor_sign"]) if isinstance(data["motor_sign"], dict) else data["motor_sign"],
            wheels=(
                {k: dict(v) if isinstance(v, dict) else v for k, v in data["wheels"].items()}
                if isinstance(data["wheels"], dict)
                else data["wheels"]
            ),
            turn=dict(data["turn"]) if isinstance(data["turn"], dict) else data["turn"],
            limits=dict(data["limits"]) if isinstance(data["limits"], dict) else data["limits"],
        )
        cal.validate()
        return cal

    def copy(self) -> "Calibration":
        return Calibration.from_dict(self.to_dict())


class CalibrationFileError(FileStoreError):
    pass


def load_calibration(path: os.PathLike[str] | str) -> Calibration:
    target = Path(path)
    try:
        raw = target.read_bytes()
    except OSError as exc:
        raise FileStoreError("READ_FAILED", f"读取标定文件失败：{exc}", path) from exc
    try:
        text = raw.decode("utf-8")
    except UnicodeDecodeError as exc:
        raise CalibrationValidationError(
            "BAD_JSON", "$", f"文件不是有效 UTF-8：{exc}"
        ) from exc
    try:
        data = json.loads(text)
    except json.JSONDecodeError as exc:
        raise CalibrationValidationError(
            "BAD_JSON", "$", f"JSON 解析失败：{exc.msg}"
        ) from exc
    return Calibration.from_dict(data)


def save_calibration_atomic(
    path: os.PathLike[str] | str, calibration: Calibration
) -> SaveResult:
    data = calibration.to_dict()
    return save_json_atomic(path, data)


@dataclass(frozen=True)
class CalibrationAction:
    action: str
    args: tuple[Union[int, str], ...] = ()

    @property
    def fields(self) -> list[Union[int, str]]:
        return [self.action, *self.args]

    @property
    def label(self) -> str:
        if self.args:
            return f"{self.action} {' '.join(str(a) for a in self.args)}"
        return self.action


def build_upload_actions(
    calibration: Calibration,
    *,
    include_reset: bool = True,
    include_set: bool = True,
) -> list[CalibrationAction]:
    """Return the RESET/SET_*/GET/CHECK upload sequence.

    ``include_reset=False`` keeps the firmware's most recent calibration test
    record in RAM (SET_* does not clear the test record, RESET does) while
    still explicitly writing every parameter section.  ``include_set=False``
    emits only the per-section GET readback plus CHECK.
    """
    calibration.validate()
    actions: list[CalibrationAction] = []
    if include_reset:
        actions.append(CalibrationAction("RESET"))
    if include_set:
        actions.append(
            CalibrationAction("SET_VERSION", (calibration.calibration_version,))
        )
        actions.append(
            CalibrationAction(
                "SET_MAP",
                tuple(calibration.wheel_map[name] for name in WHEEL_NAMES),
            )
        )
        actions.append(
            CalibrationAction(
                "SET_SIGNS",
                tuple(
                    calibration.encoder_sign[name] for name in WHEEL_NAMES
                )
                + tuple(calibration.motor_sign[name] for name in WHEEL_NAMES),
            )
        )
        for index, name in enumerate(WHEEL_NAMES):
            wheel = calibration.wheels[name]
            actions.append(
                CalibrationAction(
                    "SET_WHEEL",
                    (
                        index,
                        wheel["counts_per_m"],
                        wheel["pwm_start"],
                        wheel["pwm_deadzone"],
                        wheel["speed_deadzone_mm_s"],
                    ),
                )
            )
        actions.append(
            CalibrationAction(
                "SET_TURN",
                (
                    calibration.turn["forward_scale_permille"],
                    calibration.turn["effective_track_mm"],
                    calibration.turn["scale_permille"],
                ),
            )
        )
        actions.append(
            CalibrationAction(
                "SET_LIMITS",
                (
                    calibration.limits["max_speed_mm_s"],
                    calibration.limits["pwm_max"],
                ),
            )
        )
    actions.append(CalibrationAction("GET", ("STATUS",)))
    actions.append(CalibrationAction("GET", ("MAP",)))
    actions.append(CalibrationAction("GET", ("SIGNS",)))
    for index in range(4):
        actions.append(CalibrationAction("GET", ("WHEEL", index)))
    actions.append(CalibrationAction("GET", ("TURN",)))
    actions.append(CalibrationAction("GET", ("LIMITS",)))
    actions.append(CalibrationAction("CHECK"))
    return actions


def expected_get_values(
    calibration: Calibration, args: Sequence[Union[int, str]]
) -> tuple[str, list[tuple[str, str]]]:
    """Return ``(section, [(field_path, expected_token), ...])`` for a GET."""
    if not args:
        raise CalibrationValidationError("BAD_ACTION", "GET", "缺少节名")
    section = str(args[0])
    if section == "STATUS":
        return section, [
            ("calibration_version", str(calibration.calibration_version)),
            ("complete", "1"),
            ("fault", "NONE"),
        ]
    if section == "MAP":
        return section, [
            (f"wheel_map.{name}", str(calibration.wheel_map[name]))
            for name in WHEEL_NAMES
        ]
    if section == "SIGNS":
        values = [
            (f"encoder_sign.{name}", str(calibration.encoder_sign[name]))
            for name in WHEEL_NAMES
        ] + [
            (f"motor_sign.{name}", str(calibration.motor_sign[name]))
            for name in WHEEL_NAMES
        ]
        return section, values
    if section == "WHEEL":
        if len(args) < 2:
            raise CalibrationValidationError("BAD_ACTION", "GET.WHEEL", "缺少轮位 0..3")
        wheel = int(args[1])
        if wheel not in range(4):
            raise CalibrationValidationError("RANGE", "GET.WHEEL", "轮位必须为 0..3")
        name = WHEEL_NAMES[wheel]
        return section, [
            ("wheel", str(wheel)),
            (
                f"wheels.{name}.counts_per_m",
                str(calibration.wheels[name]["counts_per_m"]),
            ),
            (
                f"wheels.{name}.pwm_start",
                str(calibration.wheels[name]["pwm_start"]),
            ),
            (
                f"wheels.{name}.pwm_deadzone",
                str(calibration.wheels[name]["pwm_deadzone"]),
            ),
            (
                f"wheels.{name}.speed_deadzone_mm_s",
                str(calibration.wheels[name]["speed_deadzone_mm_s"]),
            ),
        ]
    if section == "TURN":
        return section, [
            (
                "turn.forward_scale_permille",
                str(calibration.turn["forward_scale_permille"]),
            ),
            (
                "turn.effective_track_mm",
                str(calibration.turn["effective_track_mm"]),
            ),
            (
                "turn.scale_permille",
                str(calibration.turn["scale_permille"]),
            ),
        ]
    if section == "LIMITS":
        return section, [
            ("limits.max_speed_mm_s", str(calibration.limits["max_speed_mm_s"])),
            ("limits.pwm_max", str(calibration.limits["pwm_max"])),
        ]
    raise CalibrationValidationError("BAD_ACTION", "GET", f"未知分节 {section}")


def compare_get_readback(
    calibration: Calibration,
    args: Sequence[Union[int, str]],
    payload: Sequence[str],
) -> list[dict[str, str]]:
    """Compare one GET response payload (after OK|CALIBRATE) with JSON.

    ``payload`` starts with ``GET`` followed by section and response fields,
    matching ``OK|CALIBRATE|GET|...``.
    """
    if len(payload) < 2 or payload[0] != "GET":
        return [
            {
                "path": "GET",
                "expected": "GET|<section>|...",
                "actual": "|".join(payload),
                "reason": "响应格式不符合 GET",
            }
        ]
    section = payload[1]
    actual = list(payload[2:])
    try:
        expected_section, expected = expected_get_values(calibration, args)
    except CalibrationValidationError as exc:
        return [
            {
                "path": "GET",
                "expected": str(args),
                "actual": section,
                "reason": exc.message,
            }
        ]
    mismatches: list[dict[str, str]] = []
    if section != expected_section:
        mismatches.append(
            {
                "path": "GET.section",
                "expected": expected_section,
                "actual": section,
                "reason": "读回分节不一致",
            }
        )
        return mismatches
    # Expected list includes only fields present in response.  For STATUS the
    # response is [STATUS, cal_ver, complete, calibrated, verified_mask, fault]
    # and the skip-calibrated field is intentionally not compared.
    if section == "STATUS":
        mapping: list[tuple[str, str, int]] = [
            ("calibration_version", str(calibration.calibration_version), 0),
            ("complete", "1", 1),
            ("fault", "NONE", 4),
        ]
        for field_name, exp, idx in mapping:
            got = actual[idx] if idx < len(actual) else "<缺少>"
            if got != exp:
                mismatches.append(
                    {
                        "path": field_name,
                        "expected": exp,
                        "actual": got,
                        "reason": "读回不一致",
                    }
                )
        return mismatches
    for index, (field_path, exp) in enumerate(expected):
        got = actual[index] if index < len(actual) else "<缺少>"
        if got != exp:
            mismatches.append(
                {
                    "path": field_path,
                    "expected": exp,
                    "actual": got,
                    "reason": "读回不一致",
                }
            )
    return mismatches


# ---------------------------------------------------------------------------
# CALIBRATE response parsing
# ---------------------------------------------------------------------------


def parse_calibrate_ok(frame: Frame) -> tuple[str, tuple[str, ...]]:
    """Parse an OK frame for CALIBRATE and return (action, rest)."""
    if not frame.is_ok:
        raise ProtocolError("BAD_FRAME", "不是 OK 响应")
    if len(frame.fields) < 2 or frame.fields[0] != "CALIBRATE":
        raise ProtocolError("BAD_FRAME", "不是 CALIBRATE 响应")
    return frame.fields[1], tuple(frame.fields[2:])


def parse_get_status(payload: Sequence[str]) -> dict[str, Any]:
    # payload = ("STATUS", cal_ver, complete, calibrated, verified_mask, fault)
    if len(payload) < 6 or payload[0] != "STATUS":
        raise ProtocolError("BAD_FRAME", "CALIBRATE GET STATUS 响应字段不足")
    return {
        "cal_ver": parse_int(payload[1], "cal_ver", 0, MAX_UINT32),
        "complete": parse_int(payload[2], "complete", 0, 1),
        "calibrated": parse_int(payload[3], "calibrated", 0, 1),
        "verified_mask": parse_int(payload[4], "verified_mask", 0, 15),
        "fault": payload[5],
    }


def parse_get_test(payload: Sequence[str]) -> dict[str, Any]:
    # payload = (TEST, state, action, wheel, duration, elapsed,
    #            enc_fl, enc_fr, enc_rl, enc_rr, distance, heading, fault)
    if len(payload) < 13 or payload[0] != "TEST":
        raise ProtocolError("BAD_FRAME", "CALIBRATE GET TEST 响应字段不足")
    return {
        "state": payload[1],
        "test_action": payload[2],
        "wheel": parse_int(payload[3], "wheel", -1, 3),
        "duration_ms": parse_int(payload[4], "duration_ms", 0, MAX_UINT32),
        "elapsed_ms": parse_int(payload[5], "elapsed_ms", 0, MAX_UINT32),
        "enc_fl": parse_int(payload[6], "enc_fl", -0x80000000, 0x7FFFFFFF),
        "enc_fr": parse_int(payload[7], "enc_fr", -0x80000000, 0x7FFFFFFF),
        "enc_rl": parse_int(payload[8], "enc_rl", -0x80000000, 0x7FFFFFFF),
        "enc_rr": parse_int(payload[9], "enc_rr", -0x80000000, 0x7FFFFFFF),
        "distance_mm": parse_int(payload[10], "distance_mm", -100000, 100000),
        "heading_delta_mdeg": parse_int(
            payload[11], "heading_delta_mdeg", -1000000, 1000000
        ),
        "fault": payload[12],
    }


def parse_diag_payload(payload: Sequence[str]) -> dict[str, Any]:
    """Parse CALIBRATE DIAG payload after OK|CALIBRATE|DIAG."""
    # rest = (schema, length, generation, slot, crc32, slot0_valid,
    #         slot1_valid, cal_ver, complete, calibrated, verified_mask, fault)
    if len(payload) < 12:
        raise ProtocolError("BAD_FRAME", "CALIBRATE DIAG 响应字段不足")
    return {
        "schema": parse_int(payload[0], "schema", 0, 0xFFFFFFFF),
        "length": parse_int(payload[1], "length", 0, 512),
        "generation": parse_int(payload[2], "generation", 0, 0xFFFFFFFF),
        "slot": parse_int(payload[3], "slot", -1, 1),
        "crc32": payload[4],
        "slot0_valid": parse_int(payload[5], "slot0_valid", 0, 1),
        "slot1_valid": parse_int(payload[6], "slot1_valid", 0, 1),
        "cal_ver": parse_int(payload[7], "cal_ver", 0, 0xFFFFFFFF),
        "complete": parse_int(payload[8], "complete", 0, 1),
        "calibrated": parse_int(payload[9], "calibrated", 0, 1),
        "verified_mask": parse_int(payload[10], "verified_mask", 0, 15),
        "fault": payload[11],
    }


def parse_check_payload(payload: Sequence[str]) -> dict[str, int]:
    # payload = (CHECK, complete, calibrated, verified_mask)
    if len(payload) < 4 or payload[0] != "CHECK":
        raise ProtocolError("BAD_FRAME", "CALIBRATE CHECK 响应字段不足")
    return {
        "complete": parse_int(payload[1], "complete", 0, 1),
        "calibrated": parse_int(payload[2], "calibrated", 0, 1),
        "verified_mask": parse_int(payload[3], "verified_mask", 0, 15),
    }


# ---------------------------------------------------------------------------
# First-time calibration wizard helper model
# ---------------------------------------------------------------------------


def icar_profile(swap_axles: bool = False) -> dict[str, dict[str, int]]:
    # Route PWM and encoder polarity relative to iCar, indexed by physical M1..M4.
    channels = (2, 4, 1, 3) if swap_axles else (1, 3, 2, 4)
    def logical(values: tuple[int, ...]) -> dict[str, int]:
        return {name: values[m - 1] for name, m in zip(WHEEL_NAMES, channels)}

    return {
        "wheel_map": dict(zip(WHEEL_NAMES, channels)),
        "encoder_sign": logical((-1, 1, 1, 1)),
        "motor_sign": logical((-1, 1, -1, -1)),
    }


def default_wizard_dict(today: Optional[str] = None) -> dict[str, Any]:
    if today is None:
        today = _date.today().isoformat()
    return {
        "format_version": 1,
        "calibration_version": 1,
        "date": today,
        "ground": "地面与场地描述",
        "load": "负载与电池状态描述",
        "firmware_sha256": "0" * 64,
        **icar_profile(),
        "wheels": {
            name: {
                "counts_per_m": 5000,
                "pwm_start": 200,
                "pwm_deadzone": 0,
                "speed_deadzone_mm_s": 0,
            }
            for name in WHEEL_NAMES
        },
        "turn": {
            "forward_scale_permille": 1000,
            "effective_track_mm": 200,
            "scale_permille": 1000,
        },
        "limits": {"max_speed_mm_s": 200, "pwm_max": 4000},
    }


def suggest_counts_per_m(
    current_counts_per_m: int, estimated_mm: int, measured_mm: int
) -> int:
    if estimated_mm <= 0 or measured_mm <= 0:
        raise ValueError("estimated_mm 与 measured_mm 必须为正数")
    value = int(round(current_counts_per_m * estimated_mm / measured_mm))
    return max(COUNTS_PER_M_MIN, min(COUNTS_PER_M_MAX, value))


def suggest_turn_scale(
    current_scale_permille: int, estimated_mdeg: int, measured_mdeg: int
) -> int:
    if estimated_mdeg == 0 or measured_mdeg == 0:
        raise ValueError("estimated_mdeg 与 measured_mdeg 不能为 0")
    if (estimated_mdeg > 0) != (measured_mdeg > 0):
        raise ValueError("估计角与实测角方向不一致")
    # Firmware fills turn wheel speeds proportional to effective_track *
    # turn_scale; physical rotation for a given estimated/requested angle is
    # therefore proportional to turn_scale.  Underturn (measured < estimated)
    # needs a larger scale: new = old * estimated / measured.
    value = int(
        round(current_scale_permille * abs(estimated_mdeg) / abs(measured_mdeg))
    )
    return max(TURN_SCALE_MIN, min(TURN_SCALE_MAX, value))


class CalibrationWizard:
    """Mutable draft used by the first-time calibration wizard."""

    def __init__(self, data: Optional[Mapping[str, Any]] = None) -> None:
        if data is None:
            self.data = default_wizard_dict()
        else:
            self.data = json.loads(json.dumps(data))
        self.completed_tests: dict[str, str] = {}
        # First-run measurement history kept outside the strict calibration
        # JSON schema for audit/logging even after parameters are re-applied.
        self.measurement_records: list[dict[str, Any]] = []

    def validate(self) -> Calibration:
        return Calibration.from_dict(self.data)

    def set_value(self, path: str, value: Any) -> None:
        parts = path.split(".")
        target = self.data
        for part in parts[:-1]:
            if not isinstance(target, dict) or part not in target:
                raise CalibrationValidationError(
                    "BAD_FIELD", path, "未知字段路径"
                )
            target = target[part]
        if not isinstance(target, dict) or parts[-1] not in target:
            raise CalibrationValidationError("BAD_FIELD", path, "未知字段路径")
        target[parts[-1]] = value

    def to_dict(self) -> dict[str, Any]:
        return json.loads(json.dumps(self.data))

    def mark_test(self, name: str, result: str) -> None:
        self.completed_tests[name] = result

    def apply_distance_suggestion(self, estimated_mm: int, measured_mm: int) -> int:
        # Update all four wheel counts using the same straight-line estimate.
        old_counts: dict[str, int] = {}
        new_counts: dict[str, int] = {}
        for name in WHEEL_NAMES:
            old = int(self.data["wheels"][name]["counts_per_m"])
            old_counts[name] = old
            new_counts[name] = suggest_counts_per_m(old, estimated_mm, measured_mm)
            self.data["wheels"][name]["counts_per_m"] = new_counts[name]
        self.measurement_records.append(
            {
                "kind": "straight_distance",
                "estimated_mm": int(estimated_mm),
                "measured_mm": int(measured_mm),
                "old_counts_per_m": old_counts,
                "new_counts_per_m": new_counts,
            }
        )
        self.mark_test(
            "STRAIGHT_DISTANCE",
            f"estimated_mm={estimated_mm}, measured_mm={measured_mm}, "
            f"counts_per_m={new_counts['fl']}",
        )
        return new_counts["fl"]

    def apply_turn_suggestion(
        self, estimated_mdeg: int, measured_mdeg: int
    ) -> int:
        old = int(self.data["turn"]["scale_permille"])
        new = suggest_turn_scale(old, estimated_mdeg, measured_mdeg)
        self.data["turn"]["scale_permille"] = new
        self.measurement_records.append(
            {
                "kind": "turn_angle",
                "estimated_mdeg": int(estimated_mdeg),
                "measured_mdeg": int(measured_mdeg),
                "old_scale_permille": old,
                "new_scale_permille": new,
            }
        )
        self.mark_test(
            "TURN_ANGLE",
            f"estimated_mdeg={estimated_mdeg}, measured_mdeg={measured_mdeg}, "
            f"turn_scale={new}",
        )
        return new

    def build_calibration(self) -> Calibration:
        return self.validate()
