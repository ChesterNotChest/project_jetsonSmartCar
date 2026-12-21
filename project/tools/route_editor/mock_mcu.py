"""Virtual-clock protocol simulator for hardware-free end-to-end tests.

The simulator implements the v1 serial frame protocol, session binding,
request de-duplication, route transactions, 2000 ms countdown, mission
execution, result pagination, calibration actions (including SAVE/LOAD/
DEFAULTS Flash persistence) and fault injection.
"""

from __future__ import annotations

from collections import OrderedDict
from dataclasses import dataclass, field, asdict
import copy
import json
import math
import threading
import zlib
from typing import Any, Callable, Optional, Sequence, Union

from .calibration import (
    Calibration,
    WHEEL_NAMES,
    default_wizard_dict,
    CalibrationValidationError,
)
from .protocol import (
    Frame,
    FrameDecoder,
    MAX_UINT32,
    ProtocolError,
    ZERO_SESSION,
    build_err,
    build_event,
    build_ok,
    crc16_ccitt_false,
    encode_frame,
    format_crc,
    format_session,
    parse_int,
    parse_route_crc,
    parse_uint,
    pack_route_header,
    pack_route_point,
)
from .serial_client import BaseTransport, TransportError

DEFAULT_CAL_DICT = default_wizard_dict("2024-01-01")


@dataclass
class MockFaults:
    drop_response_verbs: dict[str, int] = field(default_factory=dict)
    corrupt_crc_responses: int = 0
    result_changed_on_next_result: int = 0
    test_fault_mode: Optional[str] = None
    fail_next_execute_ack: bool = False
    emit_telemetry: bool = False
    flash_save_error: Optional[str] = None
    flash_load_error: Optional[str] = None


@dataclass
class _Staging:
    route_id: int
    count: int
    speed_mm_s: int
    turn_rate_mdeg_s: int
    policy: int
    points: dict[int, tuple[int, int, int, int]] = field(default_factory=dict)


@dataclass
class _TestState:
    state: str = "IDLE"
    test_action: str = "NONE"
    wheel: int = -1
    duration_ms: int = 0
    elapsed_ms: int = 0
    enc: list[int] = field(default_factory=lambda: [0, 0, 0, 0])
    distance_mm: int = 0
    heading_delta_mdeg: int = 0
    fault: str = "NONE"
    started_at: int = 0
    target_time_ms: int = 0
    timeout_ms: int = 0
    speed_mm_s: int = 0
    distance_target_mm: int = 0
    turn_rate_mdeg_s: int = 0
    angle_target_mdeg: int = 0
    raw_pulse: int = 0
    fault_mode: Optional[str] = None


@dataclass
class _Run:
    route_id: int
    run_id: int
    ack_tick_ms: int
    deadline_ms: int
    points: list[dict[str, Any]]
    speed_mm_s: int
    turn_rate_mdeg_s: int
    policy: int
    timeline: list[dict[str, Any]]
    total_duration_ms: int
    trace_template: list[dict[str, Any]]
    samples_template: list[dict[str, Any]]
    start_pose: tuple[int, int, int] = (0, 0, 90000)


class MockMCU:
    """Protocol simulator with an explicit virtual millisecond clock."""

    def __init__(
        self,
        *,
        auto_load_flash: bool = True,
        telemetry: bool = False,
    ) -> None:
        self.lock = threading.RLock()
        self.now_ms = 0
        self.auto_load_flash = auto_load_flash
        self.faults = MockFaults(emit_telemetry=telemetry)
        self.flash: Optional[dict[str, Any]] = None
        self._flash_slots: list[Optional[dict[str, Any]]] = [None, None]
        self._outbox = bytearray()
        self._rx_decoder = FrameDecoder()
        self.rx_overflow = 0
        self.rx_bad_frames = 0
        self.tx_dropped = 0
        self.max_control_interval_us = 9600
        self.rx_overflow = 0
        self.last_telemetry_ms = -1000
        self._reset_runtime(keep_flash=True, initial=True)

    # ------------------------------------------------------------------
    # Transport-facing methods
    # ------------------------------------------------------------------
    def _reset_runtime(self, *, keep_flash: bool, initial: bool = False) -> None:
        self.session_token: Optional[str] = None
        self._request_high_water = 0
        self._history: OrderedDict[int, tuple[str, Optional[bytes]]] = OrderedDict()
        self._side_effect_cache: OrderedDict[int, bytes] = OrderedDict()
        self._rx_buffer_frames: list[Frame] = []
        self.staging: Optional[_Staging] = None
        self.active_route: Optional[dict[str, Any]] = None
        self.active_route_id = 0
        self.active_route_crc = 0
        self.route_high_water = 0
        self.run_high_water = 0
        self.current_run: Optional[_Run] = None
        self.current_run_id = 0
        self.mission_state = "idle"
        self.mission_fault = "NONE"
        self.point_index = -1
        self.countdown_ms = 0
        self.result: Optional[dict[str, Any]] = None
        self.result_version = 0
        self.records_truncated = 0
        self._pagination_snapshot: Optional[tuple[int, int]] = None
        self.test = _TestState()
        self.cal = copy.deepcopy(DEFAULT_CAL_DICT)
        self.cal["calibration_version"] = 0
        self.cal_flags: set[str] = set()
        self.cal_complete = False
        self.cal_calibrated = 0
        self.cal_verified_mask = 0
        self.cal_fault = "NONE"
        self.sample_overrides: dict[int, dict[str, Any]] = {}
        self._outbox.clear()
        self._rx_decoder.reset()
        # Clear stale pagination state.
        self._pagination_snapshot = None
        if not initial:
            pass
        if self.auto_load_flash and self.flash is not None:
            self._load_flash_internal()

    # public alias used by tests
    def reset(self) -> None:
        with self.lock:
            self._reset_runtime(keep_flash=True)

    def hardware_reset(self) -> None:
        self.reset()

    def receive_bytes(self, data: bytes) -> None:
        """Feed host-to-MCU bytes (may contain partial or glued frames)."""
        frames: list[Frame] = []
        with self.lock:
            frames = self._rx_decoder.feed(data)
            self.rx_overflow = self._rx_decoder.stats["overflow"]
            self.rx_bad_frames = self._rx_decoder.stats["bad_frame"] + self._rx_decoder.stats["bad_crc"]
            for frame in frames:
                self._handle_frame(frame)

    def _read_host(self, fragment_size: Optional[int]) -> bytes:
        with self.lock:
            if not self._outbox:
                return b""
            if fragment_size and fragment_size > 0:
                n = min(fragment_size, len(self._outbox))
            else:
                n = len(self._outbox)
            chunk = bytes(self._outbox[:n])
            del self._outbox[:n]
            return chunk

    def _drop_host_outbox(self) -> None:
        with self.lock:
            self._outbox.clear()

    def inject_host_bytes(self, data: bytes) -> None:
        """Inject raw bytes as if they came from the host (test helper)."""
        self.receive_bytes(data)

    # ------------------------------------------------------------------
    # Virtual clock
    # ------------------------------------------------------------------
    def advance(self, delta_ms: int) -> None:
        if delta_ms < 0:
            raise ValueError("delta_ms 不能为负")
        with self.lock:
            self.now_ms += int(delta_ms)
            self._update_timers()
            if self.faults.emit_telemetry:
                if self.now_ms - self.last_telemetry_ms >= 200:
                    self.last_telemetry_ms = self.now_ms
                    self._emit_telemetry()

    def advance_until(
        self, predicate: Callable[["MockMCU"], bool], max_ms: int = 120000, step: int = 50
    ) -> bool:
        elapsed = 0
        while elapsed < max_ms:
            if predicate(self):
                return True
            self.advance(step)
            elapsed += step
        return bool(predicate(self))

    def _update_timers(self) -> None:
        run = self.current_run
        if run is not None:
            elapsed = self.now_ms - run.ack_tick_ms
            if self.mission_state == "countdown":
                remaining = run.deadline_ms - self.now_ms
                if remaining <= 0:
                    self.mission_state = "running"
                    self._update_running_pose(elapsed)
                else:
                    self.countdown_ms = remaining
            if self.mission_state == "running":
                if elapsed >= run.total_duration_ms:
                    self._finish_run("completed")
                else:
                    self._update_running_pose(elapsed)
        if self.test.state == "RUNNING":
            self._update_test()
        self._maybe_emit_telemetry()

    def _maybe_emit_telemetry(self) -> None:
        # Kept for callers that enable telemetry after construction.
        if not self.faults.emit_telemetry:
            return
        if self.now_ms - self.last_telemetry_ms >= 200 and (
            self.mission_state in ("countdown", "running")
        ):
            self.last_telemetry_ms = self.now_ms
            self._emit_telemetry()

    def _emit_telemetry(self) -> None:
        if self.session_token is None:
            return
        enc = self.test.enc if self.test.state == "RUNNING" else [0, 0, 0, 0]
        fields = [
            "TELEM",
            self.mission_state,
            self.active_route_id,
            self.current_run_id,
            self.point_index,
            self.countdown_ms,
            self._status_fault(),
            self.cal_calibrated,
            enc[0],
            enc[1],
            enc[2],
            enc[3],
        ]
        try:
            frame = build_event(self.session_token, "TELEM", fields)
        except ProtocolError:
            return
        self._outbox.extend(frame)

    # ------------------------------------------------------------------
    # Frame processing
    # ------------------------------------------------------------------
    def _handle_frame(self, frame: Frame) -> None:
        request = frame.request
        if request == 0:
            return
        response_session, session_error = self._check_session(frame)
        if session_error is not None:
            self._emit_raw(
                build_err(frame.session, request, frame.verb, session_error),
                drop_key=frame.verb,
            )
            return
        # Request history / de-duplication / conflict / stale handling.
        signature = frame.verb + "|" + "|".join(frame.fields)
        side_effect = frame.verb not in ("STATUS", "RESULT")
        with self.lock:
            if request < self._request_high_water or request in self._history:
                entry = self._history.get(request)
                if entry is not None:
                    stored_sig, _cached = entry
                    if stored_sig != signature:
                        self._emit_raw(
                            build_err(response_session, request, frame.verb, "REQUEST_CONFLICT"),
                            drop_key=frame.verb,
                        )
                        return
                    if side_effect:
                        cached = self._side_effect_cache.get(request)
                        if cached is not None:
                            self._emit_raw(cached, drop_key=frame.verb)
                            return
                        # Side-effect cache only retains the most recent 8
                        # requests; older retries return STALE_REQUEST.
                        self._emit_raw(
                            build_err(response_session, request, frame.verb, "STALE_REQUEST"),
                            drop_key=frame.verb,
                        )
                        return
                    # Query retry: fall through and return a fresh snapshot.
                else:
                    self._emit_raw(
                        build_err(response_session, request, frame.verb, "STALE_REQUEST"),
                        drop_key=frame.verb,
                    )
                    return
            else:
                if request > self._request_high_water:
                    self._request_high_water = request
            # Process command.
            response_frames = self._process_command(frame, response_session)
            if side_effect and len(response_frames) == 1:
                self._history[request] = (signature, response_frames[0])
                self._side_effect_cache[request] = response_frames[0]
                while len(self._side_effect_cache) > 8:
                    self._side_effect_cache.popitem(last=False)
            elif not side_effect:
                self._history[request] = (signature, None)
            while len(self._history) > 96:
                self._history.popitem(last=False)
            for raw in response_frames:
                self._emit_raw(raw, drop_key=frame.verb)

    def _check_session(self, frame: Frame) -> tuple[str, Optional[str]]:
        token = self.session_token or ZERO_SESSION
        if frame.verb == "STATUS" and frame.session == ZERO_SESSION:
            return token, None
        if frame.verb == "OPEN":
            if frame.session == ZERO_SESSION:
                return frame.session, "BAD_SESSION"
            if self.session_token is None:
                return frame.session, None
            if self.session_token == frame.session:
                return self.session_token, None
            return frame.session, "SESSION_BUSY"
        if self.session_token is None:
            return frame.session, "BAD_SESSION"
        if frame.session != self.session_token:
            return frame.session, "BAD_SESSION"
        return self.session_token, None

    def _emit_raw(self, raw: bytes, *, drop_key: Optional[str] = None) -> None:
        if drop_key is not None:
            remaining = self.faults.drop_response_verbs.get(drop_key, 0)
            if remaining > 0:
                self.faults.drop_response_verbs[drop_key] = remaining - 1
                self.tx_dropped += 1
                return
        if self.faults.corrupt_crc_responses > 0 and raw.startswith(b"@") and b"|EVENT|" not in raw:
            self.faults.corrupt_crc_responses -= 1
            raw = self._corrupt_frame_crc(raw)
        self._outbox.extend(raw)

    @staticmethod
    def _corrupt_frame_crc(raw: bytes) -> bytes:
        text = raw.decode("ascii")
        if not text.endswith("\n"):
            return raw
        body = text[:-1]
        idx = body.rfind("|")
        if idx < 0:
            return raw
        crc = body[idx + 1 :]
        bad = "0000" if crc != "0000" else "0001"
        return (body[: idx + 1] + bad + "\n").encode("ascii")

    # ------------------------------------------------------------------
    # Command dispatch
    # ------------------------------------------------------------------
    def _process_command(self, frame: Frame, response_session: str) -> list[bytes]:
        verb = frame.verb
        request = frame.request
        try:
            if verb == "OPEN":
                return [self._cmd_open(frame, response_session)]
            if verb == "STATUS":
                return [self._cmd_status(frame, response_session)]
            if verb == "BEGIN":
                return [self._cmd_begin(frame, response_session)]
            if verb == "POINT":
                return [self._cmd_point(frame, response_session)]
            if verb == "COMMIT":
                return [self._cmd_commit(frame, response_session)]
            if verb == "EXECUTE":
                return [self._cmd_execute(frame, response_session)]
            if verb == "STOP":
                return [self._cmd_stop(frame, response_session)]
            if verb == "RESULT":
                return self._cmd_result(frame, response_session)
            if verb == "CALIBRATE":
                return [self._cmd_calibrate(frame, response_session)]
            return [build_err(response_session, request, verb, "BAD_FRAME")]
        except ProtocolError as exc:
            return [
                build_err(
                    response_session,
                    request,
                    verb,
                    exc.code if exc.code else "BAD_FRAME",
                )
            ]

    def _status_fault(self) -> str:
        if self.mission_fault != "NONE":
            return self.mission_fault
        if self.cal_fault != "NONE":
            return self.cal_fault
        return "NONE"

    def _status_calibrated(self) -> int:
        if self.cal_fault != "NONE":
            return 0
        return int(self.cal_calibrated)

    def _cmd_open(self, frame: Frame, response_session: str) -> bytes:
        if frame.session == ZERO_SESSION:
            return build_err(response_session, frame.request, "OPEN", "BAD_SESSION")
        if self.session_token is None:
            self.session_token = frame.session
        elif self.session_token != frame.session:
            return build_err(response_session, frame.request, "OPEN", "SESSION_BUSY")
        return build_ok(
            response_session,
            frame.request,
            "OPEN",
            [
                self.mission_state,
                self.active_route_id,
                self.current_run_id,
                self._status_calibrated(),
            ],
        )

    def _cmd_status(self, frame: Frame, response_session: str) -> bytes:
        countdown = 0
        if self.mission_state == "countdown" and self.current_run is not None:
            countdown = max(0, self.current_run.deadline_ms - self.now_ms)
        else:
            countdown = 0
        return build_ok(
            response_session,
            frame.request,
            "STATUS",
            [
                self.mission_state,
                self.active_route_id,
                self.current_run_id,
                self.point_index,
                countdown,
                self._status_fault(),
                self._status_calibrated(),
            ],
        )

    # -------------------------- route transaction ---------------------
    def _route_busy(self) -> bool:
        return self.mission_state in ("countdown", "running") or self.test.state == "RUNNING"

    def _cmd_begin(self, frame: Frame, response_session: str) -> bytes:
        if len(frame.fields) != 5:
            return build_err(response_session, frame.request, "BEGIN", "BAD_FRAME")
        route_id = parse_uint(frame.fields[0], "route_id", 1, MAX_UINT32)
        count = parse_uint(frame.fields[1], "count", 2, 32)
        speed = parse_uint(frame.fields[2], "speed_mm_s", 50, 200)
        turn_rate = parse_uint(frame.fields[3], "turn_rate_mdeg_s", 5000, 30000)
        policy_token = frame.fields[4]
        if policy_token not in ("CONTINUE", "STOP"):
            raise ProtocolError("BAD_FRAME", "policy 必须为 CONTINUE 或 STOP")
        policy = 0 if policy_token == "CONTINUE" else 1
        if self._route_busy():
            return build_err(response_session, frame.request, "BEGIN", "BUSY")
        if route_id <= self.route_high_water:
            return build_err(response_session, frame.request, "BEGIN", "STALE_ROUTE")
        self.route_high_water = route_id
        self.staging = _Staging(route_id, count, speed, turn_rate, policy)
        return build_ok(
            response_session, frame.request, "BEGIN", [route_id, count]
        )

    def _cmd_point(self, frame: Frame, response_session: str) -> bytes:
        if len(frame.fields) != 6:
            return build_err(response_session, frame.request, "POINT", "BAD_FRAME")
        route_id = parse_uint(frame.fields[0], "route_id", 1, MAX_UINT32)
        index = parse_uint(frame.fields[1], "index", 0, 31)
        x_mm = parse_int(frame.fields[2], "x_mm", -2000, 2000)
        y_mm = parse_int(frame.fields[3], "y_mm", -2000, 2000)
        sample = parse_uint(frame.fields[4], "sample", 0, 1)
        dwell_ms = parse_uint(frame.fields[5], "dwell_ms", 0, 10000)
        if self._route_busy():
            return build_err(response_session, frame.request, "POINT", "BUSY")
        if self.staging is None:
            return build_err(response_session, frame.request, "POINT", "STALE_ROUTE")
        if route_id != self.staging.route_id:
            return build_err(response_session, frame.request, "POINT", "STALE_ROUTE")
        if index >= self.staging.count:
            return build_err(response_session, frame.request, "POINT", "RANGE")
        if index == 0 and (x_mm != 0 or y_mm != 0):
            return build_err(response_session, frame.request, "POINT", "RANGE")
        point = (x_mm, y_mm, sample, dwell_ms)
        existing = self.staging.points.get(index)
        if existing is not None and existing != point:
            return build_err(response_session, frame.request, "POINT", "RANGE")
        self.staging.points[index] = point
        return build_ok(
            response_session, frame.request, "POINT", [route_id, index]
        )

    def _cmd_commit(self, frame: Frame, response_session: str) -> bytes:
        if len(frame.fields) != 2:
            return build_err(response_session, frame.request, "COMMIT", "BAD_FRAME")
        route_id = parse_uint(frame.fields[0], "route_id", 1, MAX_UINT32)
        try:
            requested_crc = parse_route_crc(frame.fields[1])
        except ProtocolError:
            return build_err(response_session, frame.request, "COMMIT", "ROUTE_CRC")
        if self._route_busy():
            return build_err(response_session, frame.request, "COMMIT", "BUSY")
        staging = self.staging
        if staging is None or staging.route_id != route_id:
            if staging is None:
                return build_err(response_session, frame.request, "COMMIT", "INCOMPLETE")
            return build_err(response_session, frame.request, "COMMIT", "STALE_ROUTE")
        if len(staging.points) != staging.count:
            return build_err(response_session, frame.request, "COMMIT", "INCOMPLETE")
        points: list[dict[str, Any]] = []
        for index in range(staging.count):
            if index not in staging.points:
                return build_err(response_session, frame.request, "COMMIT", "INCOMPLETE")
            x, y, sample, dwell = staging.points[index]
            points.append(
                {"x_mm": x, "y_mm": y, "sample": bool(sample), "dwell_ms": dwell}
            )
        # Geometry validation aligned with the host model.
        if points[0]["x_mm"] != 0 or points[0]["y_mm"] != 0:
            return build_err(response_session, frame.request, "COMMIT", "RANGE")
        for i in range(1, len(points)):
            dx = points[i]["x_mm"] - points[i - 1]["x_mm"]
            dy = points[i]["y_mm"] - points[i - 1]["y_mm"]
            if dx * dx + dy * dy < 2500:
                return build_err(response_session, frame.request, "COMMIT", "RANGE")
        parts = [
            pack_route_header(
                route_id,
                staging.count,
                staging.speed_mm_s,
                staging.turn_rate_mdeg_s,
                staging.policy,
            )
        ]
        for point in points:
            parts.append(
                pack_route_point(
                    point["x_mm"],
                    point["y_mm"],
                    point["sample"],
                    point["dwell_ms"],
                )
            )
        computed_crc = crc16_ccitt_false(b"".join(parts))
        if computed_crc != requested_crc:
            return build_err(response_session, frame.request, "COMMIT", "ROUTE_CRC")
        self.active_route = {
            "route_id": route_id,
            "count": staging.count,
            "speed_mm_s": staging.speed_mm_s,
            "turn_rate_mdeg_s": staging.turn_rate_mdeg_s,
            "policy": staging.policy,
            "points": copy.deepcopy(points),
            "route_crc": computed_crc,
        }
        self.active_route_id = route_id
        self.active_route_crc = computed_crc
        self.staging = None
        self._clear_result()
        if self.mission_fault == "NONE":
            self.mission_state = "ready"
        else:
            self.mission_state = "fault"
        self.point_index = -1
        self.countdown_ms = 0
        return build_ok(
            response_session,
            frame.request,
            "COMMIT",
            [route_id, staging.count, str(computed_crc)],
        )

    def _clear_result(self) -> None:
        self.result = None
        # Keep _pagination_snapshot so an in-flight page read of the replaced
        # result returns RESULT_CHANGED as required by the contract.
        self.result_version += 1

    def _cmd_execute(self, frame: Frame, response_session: str) -> bytes:
        if len(frame.fields) != 2:
            return build_err(response_session, frame.request, "EXECUTE", "BAD_FRAME")
        route_id = parse_uint(frame.fields[0], "route_id", 1, MAX_UINT32)
        run_id = parse_uint(frame.fields[1], "run_id", 1, MAX_UINT32)
        if self.test.state == "RUNNING":
            return build_err(response_session, frame.request, "EXECUTE", "BUSY")
        if self.active_route is None:
            return build_err(response_session, frame.request, "EXECUTE", "NO_ROUTE")
        if route_id != self.active_route_id:
            if route_id < self.active_route_id:
                return build_err(response_session, frame.request, "EXECUTE", "STALE_ROUTE")
            return build_err(response_session, frame.request, "EXECUTE", "NO_ROUTE")
        # Same current run (retry/duplicate EXECUTE) is idempotent.
        if self.current_run is not None and run_id == self.current_run_id:
            if self.current_run.route_id != route_id:
                return build_err(response_session, frame.request, "EXECUTE", "STALE_RUN")
            state = self.mission_state
            countdown = 0
            if state == "countdown":
                countdown = max(0, self.current_run.deadline_ms - self.now_ms)
            return build_ok(
                response_session,
                frame.request,
                "EXECUTE",
                [route_id, run_id, state, countdown],
            )
        if self.mission_state in ("countdown", "running"):
            return build_err(response_session, frame.request, "EXECUTE", "BUSY")
        if run_id <= self.run_high_water:
            return build_err(response_session, frame.request, "EXECUTE", "STALE_RUN")
        if self.mission_fault != "NONE":
            return build_err(response_session, frame.request, "EXECUTE", "FAULT")
        if self.cal_fault != "NONE":
            return build_err(response_session, frame.request, "EXECUTE", "FAULT")
        if not self.cal_calibrated:
            return build_err(response_session, frame.request, "EXECUTE", "NOT_CALIBRATED")
        if self.mission_state == "fault":
            return build_err(response_session, frame.request, "EXECUTE", "FAULT")
        self._clear_result()
        run = self._build_run_plan(self.active_route, run_id)
        run.ack_tick_ms = self.now_ms
        run.deadline_ms = self.now_ms + 2000
        self.current_run = run
        self.current_run_id = run_id
        self.run_high_water = run_id
        self.mission_state = "countdown"
        self.countdown_ms = 2000
        self.point_index = 0
        return build_ok(
            response_session,
            frame.request,
            "EXECUTE",
            [route_id, run_id, "countdown", 2000],
        )

    def _cmd_stop(self, frame: Frame, response_session: str) -> bytes:
        if len(frame.fields) != 1:
            return build_err(response_session, frame.request, "STOP", "BAD_FRAME")
        run_id = parse_uint(frame.fields[0], "run_id", 1, MAX_UINT32)
        if self.current_run is None or self.current_run_id == 0:
            return build_err(response_session, frame.request, "STOP", "BAD_RUN")
        if run_id < self.current_run_id:
            return build_err(response_session, frame.request, "STOP", "STALE_RUN")
        if run_id > self.current_run_id:
            return build_err(response_session, frame.request, "STOP", "BAD_RUN")
        if self.mission_state in ("countdown", "running"):
            self._finish_run("cancelled")
            state = "cancelled"
        else:
            state = self.mission_state
        return build_ok(
            response_session, frame.request, "STOP", [run_id, state]
        )

    # ------------------------------ RESULT ----------------------------
    def _cmd_result(self, frame: Frame, response_session: str) -> list[bytes]:
        if len(frame.fields) != 4:
            return [build_err(response_session, frame.request, "RESULT", "BAD_FRAME")]
        try:
            run_id = parse_uint(frame.fields[0], "run_id", 1, MAX_UINT32)
            kind = frame.fields[1]
            offset = parse_uint(frame.fields[2], "offset", 0, 100000)
            limit = parse_uint(frame.fields[3], "limit", 1, 8)
        except ProtocolError as exc:
            return [build_err(response_session, frame.request, "RESULT", exc.code)]
        if kind not in ("SUMMARY", "SAMPLES", "TRACE"):
            return [build_err(response_session, frame.request, "RESULT", "BAD_FRAME")]
        if self.mission_state in ("countdown", "running"):
            return [build_err(response_session, frame.request, "RESULT", "BUSY")]
        if self.faults.result_changed_on_next_result > 0:
            self.faults.result_changed_on_next_result -= 1
            self._pagination_snapshot = None
            return [build_err(response_session, frame.request, "RESULT", "RESULT_CHANGED")]
        snapshot = (self.result_version, run_id)
        if self._pagination_snapshot is not None and self._pagination_snapshot != snapshot:
            self._pagination_snapshot = None
            return [build_err(response_session, frame.request, "RESULT", "RESULT_CHANGED")]
        if self.current_run_id == 0 or self.result is None:
            return [build_err(response_session, frame.request, "RESULT", "NO_RESULT")]
        if run_id < self.current_run_id:
            return [build_err(response_session, frame.request, "RESULT", "STALE_RUN")]
        if run_id > self.current_run_id:
            return [build_err(response_session, frame.request, "RESULT", "BAD_RUN")]
        if self.result.get("run_id") != run_id:
            return [build_err(response_session, frame.request, "RESULT", "NO_RESULT")]
        if offset == 0:
            self._pagination_snapshot = snapshot
        elif self._pagination_snapshot is None:
            self._pagination_snapshot = snapshot
        records = self.result[kind.lower()]
        total = len(records)
        if offset > total:
            offset = total
        end = min(offset + limit, total)
        frames: list[bytes] = []
        for idx in range(offset, end):
            frames.append(
                build_ok(
                    response_session,
                    frame.request,
                    "RESULT",
                    [
                        run_id,
                        kind,
                        "ITEM",
                        idx,
                        *records[idx],
                    ],
                )
            )
        frames.append(
            build_ok(
                response_session,
                frame.request,
                "RESULT",
                [run_id, kind, "END", end, total],
            )
        )
        if end >= total:
            self._pagination_snapshot = None
        return frames

    # ------------------------- mission simulation ---------------------
    def _build_run_plan(self, route: dict[str, Any], run_id: int) -> _Run:
        points = route["points"]
        speed = int(route["speed_mm_s"])
        turn_rate = int(route["turn_rate_mdeg_s"])
        # Build timeline segments relative to countdown start (t=0).
        timeline: list[dict[str, Any]] = []
        t = 2000  # countdown completes
        # Point 0 settle + dwell + sample.
        pose_x, pose_y, pose_h = 0, 0, 90000
        waypoint_times: list[dict[str, Any]] = []
        for index, wp in enumerate(points):
            entry = t
            timeline.append(
                {
                    "kind": "settle",
                    "start": t,
                    "end": t + 200,
                    "point_index": index,
                }
            )
            t += 200
            dwell = int(wp["dwell_ms"])
            if dwell > 0:
                timeline.append(
                    {
                        "kind": "dwell",
                        "start": t,
                        "end": t + dwell,
                        "point_index": index,
                    }
                )
                t += dwell
            if wp["sample"]:
                timeline.append(
                    {
                        "kind": "sample",
                        "start": t,
                        "end": t + 50,
                        "point_index": index,
                    }
                )
                t += 50
            pose_x, pose_y = int(wp["x_mm"]), int(wp["y_mm"])
            waypoint_times.append(
                {
                    "index": index,
                    "end": t,
                    "x_mm": pose_x,
                    "y_mm": pose_y,
                    "heading_mdeg": pose_h,
                    "sample": bool(wp["sample"]),
                }
            )
            if index + 1 < len(points):
                nxt = points[index + 1]
                dx = int(nxt["x_mm"]) - pose_x
                dy = int(nxt["y_mm"]) - pose_y
                target_h = int(round(math.degrees(math.atan2(dy, dx)) * 1000)) % 360000
                if index == 0 and dx == 0 and dy == 0:
                    target_h = pose_h
                delta = (target_h - pose_h + 180000) % 360000 - 180000
                turn_dur = int(math.ceil(abs(delta) * 1000 / max(1, turn_rate))) if delta else 0
                if turn_dur > 0:
                    timeline.append(
                        {
                            "kind": "turn",
                            "start": t,
                            "end": t + turn_dur,
                            "point_index": index,
                            "from_heading": pose_h,
                            "to_heading": pose_h + delta,
                            "x_mm": pose_x,
                            "y_mm": pose_y,
                        }
                    )
                    t += turn_dur
                    pose_h = target_h
                else:
                    pose_h = target_h
                dist = int(round(math.hypot(dx, dy)))
                drive_dur = int(math.ceil(dist * 1000 / max(1, speed)))
                timeline.append(
                    {
                        "kind": "drive",
                        "start": t,
                        "end": t + drive_dur,
                        "point_index": index,
                        "from": (pose_x, pose_y),
                        "to": (int(nxt["x_mm"]), int(nxt["y_mm"])),
                        "heading": pose_h,
                    }
                )
                t += drive_dur
                pose_x, pose_y = int(nxt["x_mm"]), int(nxt["y_mm"])
        total_duration = t
        # Final pose.
        final = (pose_x, pose_y, pose_h)
        samples_template: list[dict[str, Any]] = []
        for index, wp in enumerate(points):
            if not wp["sample"]:
                continue
            wt = waypoint_times[index]
            ts = max(0, int(wt["end"]) - 50) if index < len(points) - 1 else max(0, int(wt["end"]))
            gas_adc = 2048
            gas_permille = (gas_adc * 1000 + 2047) // 4095
            pm_adc = 100 + 20 * index
            pm_course_milli = 170 * pm_adc - 100
            gas_quality = "OK"
            pm_quality = "OK"
            override = self.sample_overrides.get(index)
            if override:
                if "gas_adc" in override:
                    gas_adc = int(override["gas_adc"])
                    if gas_adc < 0:
                        gas_permille = -1
                    else:
                        gas_permille = (gas_adc * 1000 + 2047) // 4095
                if "gas_permille" in override:
                    gas_permille = int(override["gas_permille"])
                if "pm_adc" in override:
                    pm_adc = int(override["pm_adc"])
                    pm_course_milli = 170 * pm_adc - 100 if pm_adc >= 0 else -1
                if "pm_course_milli" in override:
                    pm_course_milli = int(override["pm_course_milli"])
                if "gas_quality" in override:
                    gas_quality = str(override["gas_quality"])
                if "pm_quality" in override:
                    pm_quality = str(override["pm_quality"])
            samples_template.append(
                {
                    "timestamp_ms": ts,
                    "x_mm": wt["x_mm"],
                    "y_mm": wt["y_mm"],
                    "heading_mdeg": wt["heading_mdeg"],
                    "point_index": index,
                    "gas_adc": gas_adc,
                    "gas_permille": gas_permille,
                    "gas_quality": gas_quality,
                    "pm_adc": pm_adc,
                    "pm_course_milli": pm_course_milli,
                    "pm_quality": pm_quality,
                }
            )
        trace_template = self._build_trace(timeline, total_duration, final)
        return _Run(
            route_id=int(route["route_id"]),
            run_id=run_id,
            ack_tick_ms=self.now_ms,
            deadline_ms=self.now_ms + 2000,
            points=copy.deepcopy(points),
            speed_mm_s=speed,
            turn_rate_mdeg_s=turn_rate,
            policy=int(route["policy"]),
            timeline=timeline,
            total_duration_ms=total_duration,
            trace_template=trace_template,
            samples_template=samples_template,
            start_pose=(0, 0, 90000),
        )

    def _pose_at(self, timeline: list[dict[str, Any]], t: int) -> tuple[int, int, int]:
        x, y, heading = 0, 0, 90000
        for seg in timeline:
            if seg["start"] > t:
                break
            kind = seg["kind"]
            if t >= seg["end"]:
                if kind == "settle" or kind == "dwell" or kind == "sample":
                    x, y = int(seg.get("x_mm", x)), int(seg.get("y_mm", y))
                elif kind == "turn":
                    x, y = seg["x_mm"], seg["y_mm"]
                    heading = seg["to_heading"] % 360000
                elif kind == "drive":
                    x, y = seg["to"]
                    heading = seg["heading"]
                continue
            span = max(1, seg["end"] - seg["start"])
            frac = max(0.0, min(1.0, (t - seg["start"]) / span))
            if kind == "turn":
                x, y = seg["x_mm"], seg["y_mm"]
                heading = int(round(seg["from_heading"] + (seg["to_heading"] - seg["from_heading"]) * frac)) % 360000
            elif kind == "drive":
                fx, fy = seg["from"]
                tx, ty = seg["to"]
                x = int(round(fx + (tx - fx) * frac))
                y = int(round(fy + (ty - fy) * frac))
                heading = seg["heading"]
            else:
                x, y = int(seg.get("x_mm", x)), int(seg.get("y_mm", y))
            break
        return x, y, heading

    def _build_trace(
        self,
        timeline: list[dict[str, Any]],
        total_duration: int,
        final: tuple[int, int, int],
    ) -> list[dict[str, Any]]:
        interval = 100
        points: list[dict[str, Any]] = []
        t = 0
        while t < total_duration:
            x, y, h = self._pose_at(timeline, t)
            points.append(
                {"timestamp_ms": t, "x_mm": x, "y_mm": y, "heading_mdeg": h}
            )
            t += interval
        points.append(
            {
                "timestamp_ms": total_duration,
                "x_mm": final[0],
                "y_mm": final[1],
                "heading_mdeg": final[2],
            }
        )
        # Compress to <=256 points, preserving start and latest point.
        while len(points) > 256:
            interval *= 2
            compressed = [points[0]]
            for i in range(2, len(points), 2):
                compressed.append(points[i])
            if compressed[-1] is not points[-1]:
                compressed.append(points[-1])
            points = compressed
        return points

    def _update_running_pose(self, elapsed: int) -> None:
        run = self.current_run
        if run is None:
            return
        # Current point index based on completed settle/dwell/sample timeline.
        current_point = 0
        for seg in run.timeline:
            if seg["start"] <= elapsed and seg["kind"] in ("settle", "dwell", "sample"):
                current_point = max(current_point, seg["point_index"])
            elif seg["start"] > elapsed:
                break
        self.point_index = min(current_point, len(run.points) - 1)

    def _finish_run(self, terminal_state: str) -> None:
        run = self.current_run
        if run is None:
            return
        elapsed = max(0, self.now_ms - run.ack_tick_ms)
        if terminal_state == "completed":
            elapsed = run.total_duration_ms
        reached = 0
        for seg in run.timeline:
            if seg["kind"] == "sample" and seg["end"] <= elapsed:
                reached = max(reached, seg["point_index"] + 1)
            elif seg["kind"] == "settle" and seg["end"] <= elapsed:
                # A point with no dwell/sample is reached at settle end.
                idx = seg["point_index"]
                if idx == len(run.points) - 1:
                    reached = max(reached, idx + 1)
            elif seg["kind"] == "drive" and seg["end"] <= elapsed:
                reached = max(reached, seg["point_index"] + 1)
        # For completed, all points processed.
        if terminal_state == "completed":
            reached = len(run.points)
        # Build samples whose timestamp+50 <= elapsed.
        samples: list[list[str]] = []
        for sample in run.samples_template:
            if terminal_state == "completed" or sample["timestamp_ms"] + 50 <= elapsed:
                samples.append(self._format_sample(sample))
        # Build trace up to elapsed.
        if terminal_state == "completed":
            trace_points = run.trace_template
            trace_interval = 100
            if len(trace_points) > 0:
                # Recompute interval from sample spacing roughly.
                if len(trace_points) > 1:
                    dt = trace_points[1]["timestamp_ms"] - trace_points[0]["timestamp_ms"]
                    trace_interval = dt if dt > 0 else 100
        else:
            pts: list[dict[str, Any]] = []
            t = 0
            while t < elapsed:
                x, y, h = self._pose_at(run.timeline, min(t, run.total_duration_ms))
                pts.append({"timestamp_ms": t, "x_mm": x, "y_mm": y, "heading_mdeg": h})
                t += 100
            x, y, h = self._pose_at(run.timeline, min(elapsed, run.total_duration_ms))
            pts.append({"timestamp_ms": elapsed, "x_mm": x, "y_mm": y, "heading_mdeg": h})
            trace_points = pts
            trace_interval = 100
        trace = [self._format_trace(p) for p in trace_points]
        fault = self.mission_fault if terminal_state == "fault" else "NONE"
        summary = [
            terminal_state,
            fault,
            str(reached),
            str(len(samples)),
            str(len(trace)),
            str(1 if self.records_truncated else 0),
            str(trace_interval),
            str(self.rx_overflow),
            str(self.tx_dropped),
            str(self.max_control_interval_us),
            str(self.cal.get("calibration_version", 0)),
        ]
        self.result = {
            "run_id": run.run_id,
            "summary": [summary],
            "samples": samples,
            "trace": trace,
        }
        self.result_version += 1
        self.mission_state = terminal_state
        self.point_index = max(0, len(run.points) - 1) if terminal_state == "completed" else self.point_index
        self.countdown_ms = 0

    @staticmethod
    def _format_sample(sample: dict[str, Any]) -> list[str]:
        order = [
            "point_index",
            "timestamp_ms",
            "x_mm",
            "y_mm",
            "heading_mdeg",
            "gas_adc",
            "gas_permille",
            "gas_quality",
            "pm_adc",
            "pm_course_milli",
            "pm_quality",
        ]
        return [str(sample[key]) for key in order]

    @staticmethod
    def _format_trace(point: dict[str, Any]) -> list[str]:
        order = ["timestamp_ms", "x_mm", "y_mm", "heading_mdeg"]
        return [str(point[key]) for key in order]

    # ----------------------------- CALIBRATE ---------------------------
    def _cal_busy(self, include_route: bool = True) -> bool:
        if self.test.state == "RUNNING":
            return True
        if include_route and self.mission_state in ("countdown", "running"):
            return True
        return False

    def _recompute_complete(self) -> None:
        needed = {"version", "map", "signs", "turn", "limits"} | {
            f"wheel{i}" for i in range(4)
        }
        if not needed.issubset(self.cal_flags):
            self.cal_complete = False
            return
        try:
            pwm_max = int(self.cal["limits"]["pwm_max"])
            max_start = max(
                int(self.cal["wheels"][w]["pwm_start"]) for w in WHEEL_NAMES
            )
            self.cal_complete = pwm_max >= max_start
        except Exception:
            self.cal_complete = False

    def _default_cal_state(self) -> None:
        self.cal = copy.deepcopy(DEFAULT_CAL_DICT)
        self.cal["calibration_version"] = 0
        self.cal_flags = set()
        self.cal_complete = False
        self.cal_calibrated = 0
        self.cal_verified_mask = 0
        self.cal_fault = "NONE"
        self.test = _TestState()

    def _clear_cal_validation(self) -> None:
        self.cal_verified_mask = 0
        self.cal_calibrated = 0

    def _flash_snapshot(self) -> dict[str, Any]:
        return {
            "cal": copy.deepcopy(self.cal),
            "flags": sorted(self.cal_flags),
            "complete": self.cal_complete,
            "verified_mask": self.cal_verified_mask,
            "calibrated": self.cal_calibrated,
            "fault": self.cal_fault,
            "test": asdict(self.test),
            "calibration_version": self.cal.get("calibration_version", 0),
        }

    def _flash_content_key(self) -> str:
        return json.dumps(
            {
                "cal": self.cal,
                "flags": sorted(self.cal_flags),
                "verified_mask": self.cal_verified_mask,
                "calibrated": self.cal_calibrated,
                "fault": self.cal_fault,
                "test": asdict(self.test),
            },
            sort_keys=True,
            separators=(",", ":"),
        )

    def _flash_diag_fields(self) -> tuple[int, int, int, int, str, int, int]:
        rec = self.flash
        if (
            not isinstance(rec, dict)
            or not isinstance(rec.get("cal"), dict)
            or not rec.get("complete", False)
        ):
            return (1, 0, 0, -1, "00000000", 0, 0)
        generation = int(rec.get("generation", 1))
        slot = int(rec.get("slot", 0))
        crc32 = str(rec.get("crc32", "00000000"))
        length = int(rec.get("length", 126))
        slot0_valid = 1 if (
            self._flash_slots[0] is not None or slot == 0
        ) else 0
        slot1_valid = 1 if (
            self._flash_slots[1] is not None or slot == 1
        ) else 0
        return (1, length, generation, slot, crc32, slot0_valid, slot1_valid)

    def _load_flash_internal(self) -> bool:
        if not self.flash:
            return False
        try:
            data = copy.deepcopy(self.flash)
            cal = data.get("cal")
            if not isinstance(cal, dict):
                return False
            self.cal = cal
            self.cal_flags = set(data.get("flags", []))
            self.cal_verified_mask = int(data.get("verified_mask", 0))
            self.cal_calibrated = 0
            self.cal_fault = str(data.get("fault", "NONE"))
            raw_test = data.get("test")
            restored_test = _TestState()
            if isinstance(raw_test, dict):
                allowed = set(_TestState.__dataclass_fields__)
                kwargs = {k: v for k, v in raw_test.items() if k in allowed}
                try:
                    restored_test = _TestState(**kwargs)
                except Exception:
                    restored_test = _TestState()
            # Importing a snapshot normalizes an interrupted RUNNING test to IDLE
            # just like the real firmware calibration_import_state.
            if restored_test.state == "RUNNING":
                restored_test = _TestState()
            self.test = restored_test
            self._recompute_complete()
            if not self.cal_complete:
                return False
            saved_calibrated = data.get("calibrated")
            if saved_calibrated is None:
                self.cal_calibrated = 1 if self.cal_fault == "NONE" else 0
            else:
                self.cal_calibrated = (
                    1
                    if int(saved_calibrated) == 1 and self.cal_fault == "NONE"
                    else 0
                )
            return True
        except Exception:
            return False

    def _cmd_calibrate(self, frame: Frame, response_session: str) -> bytes:
        request = frame.request
        fields = frame.fields
        if len(fields) < 1:
            return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
        action = fields[0]
        args = fields[1:]

        # Actions allowed during an active route are limited to queries/STOP.
        route_active = self.mission_state in ("countdown", "running")

        if action in ("RESET", "SET_VERSION", "SET_MAP", "SET_SIGNS", "SET_WHEEL",
                      "SET_TURN", "SET_LIMITS", "SAVE", "LOAD", "DEFAULTS"):
            if self._cal_busy(include_route=True):
                return build_err(response_session, request, "CALIBRATE", "BUSY")
        if action in ("RESET", "SET_VERSION", "SET_MAP", "SET_SIGNS", "SET_WHEEL",
                      "SET_TURN", "SET_LIMITS"):
            pass

        if action == "RESET":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            self._default_cal_state()
            return build_ok(response_session, request, "CALIBRATE", ["RESET", 0])

        if action == "SET_VERSION":
            if len(args) != 1:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            version = parse_uint(args[0], "cal_ver", 1, MAX_UINT32)
            self.cal["calibration_version"] = version
            self.cal_flags.add("version")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_VERSION", version, 0],
            )

        if action == "SET_MAP":
            if len(args) != 4:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            values = [parse_uint(a, "map", 1, 4) for a in args]
            if sorted(values) != [1, 2, 3, 4]:
                return build_err(response_session, request, "CALIBRATE", "RANGE")
            self.cal["wheel_map"] = dict(zip(WHEEL_NAMES, values))
            self.cal_flags.add("map")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_MAP", *values, 0],
            )

        if action == "SET_SIGNS":
            if len(args) != 8:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            values: list[int] = []
            for token in args:
                value = parse_int(token, "sign", -1, 1)
                if value not in (-1, 1):
                    return build_err(response_session, request, "CALIBRATE", "RANGE")
                values.append(value)
            self.cal["encoder_sign"] = dict(zip(WHEEL_NAMES, values[:4]))
            self.cal["motor_sign"] = dict(zip(WHEEL_NAMES, values[4:]))
            self.cal_flags.add("signs")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_SIGNS", *values, 0],
            )

        if action == "SET_WHEEL":
            if len(args) != 5:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            wheel = parse_uint(args[0], "wheel", 0, 3)
            counts = parse_uint(args[1], "counts_per_m", 100, 200000)
            pwm_start = parse_uint(args[2], "pwm_start", 200, 4000)
            pwm_deadzone = parse_uint(args[3], "pwm_deadzone", 0, pwm_start)
            speed_dead = parse_uint(args[4], "speed_deadzone_mm_s", 0, 50)
            if "limits" in self.cal_flags:
                pwm_max = int(self.cal["limits"]["pwm_max"])
                if pwm_start > pwm_max:
                    return build_err(response_session, request, "CALIBRATE", "RANGE")
            name = WHEEL_NAMES[wheel]
            self.cal["wheels"][name] = {
                "counts_per_m": counts,
                "pwm_start": pwm_start,
                "pwm_deadzone": pwm_deadzone,
                "speed_deadzone_mm_s": speed_dead,
            }
            self.cal_flags.add(f"wheel{wheel}")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_WHEEL", wheel, counts, pwm_start, pwm_deadzone, speed_dead, 0],
            )

        if action == "SET_TURN":
            if len(args) != 3:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            forward = parse_uint(args[0], "forward_scale_permille", 800, 1200)
            track = parse_uint(args[1], "turn_effective_track_mm", 50, 1000)
            scale = parse_uint(args[2], "turn_scale_permille", 500, 1500)
            self.cal["turn"] = {
                "forward_scale_permille": forward,
                "effective_track_mm": track,
                "scale_permille": scale,
            }
            self.cal_flags.add("turn")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_TURN", forward, track, scale, 0],
            )

        if action == "SET_LIMITS":
            if len(args) != 2:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            max_speed = parse_uint(args[0], "max_speed_mm_s", 50, 200)
            pwm_max = parse_uint(args[1], "pwm_max", 200, 4000)
            max_start = max(
                int(self.cal["wheels"][w]["pwm_start"]) for w in WHEEL_NAMES
            )
            if pwm_max < max_start:
                return build_err(response_session, request, "CALIBRATE", "RANGE")
            self.cal["limits"] = {
                "max_speed_mm_s": max_speed,
                "pwm_max": pwm_max,
            }
            self.cal_flags.add("limits")
            self._clear_cal_validation()
            self._recompute_complete()
            return build_ok(
                response_session, request, "CALIBRATE",
                ["SET_LIMITS", max_speed, pwm_max, 0],
            )

        if action == "GET":
            if not args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            section = args[0]
            try:
                payload = self._cal_get_payload(section, args[1:])
            except ProtocolError as exc:
                code = exc.code if exc.code in ("BAD_ACTION", "RANGE", "BAD_FRAME") else "BAD_ACTION"
                return build_err(response_session, request, "CALIBRATE", code)
            return build_ok(
                response_session, request, "CALIBRATE", ["GET", *payload]
            )

        if action == "CHECK":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            complete = 1 if self.cal_complete else 0
            calibrated = 0
            if self.cal_complete and self.cal_fault == "NONE":
                calibrated = 1
            self.cal_calibrated = calibrated
            return build_ok(
                response_session,
                request,
                "CALIBRATE",
                ["CHECK", complete, calibrated, self.cal_verified_mask],
            )

        if action == "DIAG":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            schema, length, generation, slot, crc32, slot0_valid, slot1_valid = (
                self._flash_diag_fields()
            )
            return build_ok(
                response_session,
                request,
                "CALIBRATE",
                [
                    "DIAG",
                    schema,
                    length,
                    generation,
                    slot,
                    crc32,
                    slot0_valid,
                    slot1_valid,
                    int(self.cal.get("calibration_version", 0)),
                    1 if self.cal_complete else 0,
                    self._status_calibrated(),
                    int(self.cal_verified_mask),
                    self.cal_fault if self.cal_fault != "NONE" else "NONE",
                ],
            )

        if action == "CLEAR_FAULT":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            if self.test.state == "RUNNING":
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            self.cal_fault = "NONE"
            self.cal_calibrated = 0
            if self.mission_fault != "NONE":
                self.mission_fault = "NONE"
            if self.mission_state == "fault":
                self.mission_state = "ready" if self.active_route is not None else "idle"
            return build_ok(
                response_session,
                request,
                "CALIBRATE",
                ["CLEAR_FAULT", self.cal_calibrated],
            )

        if action == "SAVE":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            if self.mission_state == "fault" or self.mission_fault != "NONE":
                return build_err(response_session, request, "CALIBRATE", "FAULT")
            if self.cal_fault != "NONE":
                return build_err(response_session, request, "CALIBRATE", "FAULT")
            if self.mission_state not in ("idle", "ready"):
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            if self.test.state == "RUNNING":
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            if not self.cal_complete or not self.cal_calibrated:
                return build_err(response_session, request, "CALIBRATE", "INCOMPLETE")
            if self.faults.flash_save_error:
                return build_err(
                    response_session,
                    request,
                    "CALIBRATE",
                    self.faults.flash_save_error,
                )
            content_key = self._flash_content_key()
            if (
                self.flash is not None
                and self.flash.get("content_key") == content_key
                and self.flash.get("complete")
            ):
                generation = int(self.flash.get("generation", 1))
                slot = int(self.flash.get("slot", 0))
                crc32 = str(self.flash.get("crc32", "00000000"))
            else:
                old = self.flash
                generation = (
                    int(old.get("generation", 0)) + 1 if old else 1
                )
                old_slot = int(old.get("slot", 1)) if old else 1
                slot = 0 if old is None or old_slot == 1 else 1
                crc32 = f"{zlib.crc32((str(generation) + '|' + str(slot) + '|' + content_key).encode('utf-8')) & 0xFFFFFFFF:08X}"
                snapshot = self._flash_snapshot()
                snapshot.update(
                    {
                        "generation": generation,
                        "slot": slot,
                        "crc32": crc32,
                        "length": 126,
                        "content_key": content_key,
                    }
                )
                self.flash = snapshot
                self._flash_slots[slot] = snapshot
            return build_ok(
                response_session,
                request,
                "CALIBRATE",
                ["SAVE", generation, self.cal_calibrated],
            )

        if action == "LOAD":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            if self.mission_state == "fault" or self.mission_fault != "NONE":
                return build_err(response_session, request, "CALIBRATE", "FAULT")
            if self.cal_fault != "NONE":
                return build_err(response_session, request, "CALIBRATE", "FAULT")
            if self.mission_state not in ("idle", "ready"):
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            if self.test.state == "RUNNING":
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            if self.faults.flash_load_error:
                return build_err(
                    response_session,
                    request,
                    "CALIBRATE",
                    self.faults.flash_load_error,
                )
            if self.flash is None:
                return build_err(response_session, request, "CALIBRATE", "NO_SAVED")
            if not self._load_flash_internal():
                return build_err(response_session, request, "CALIBRATE", "FLASH_IO")
            generation = int(self.flash.get("generation", 1))
            return build_ok(
                response_session,
                request,
                "CALIBRATE",
                ["LOAD", generation, self.cal_calibrated],
            )

        if action == "DEFAULTS":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            if self.mission_state in ("countdown", "running") or self.test.state == "RUNNING":
                return build_err(response_session, request, "CALIBRATE", "BUSY")
            self._default_cal_state()
            # DEFAULTS resets RAM only and never erases a saved Flash page.
            return build_ok(
                response_session, request, "CALIBRATE", ["DEFAULTS", 0]
            )

        if action in (
            "RAW",
            "WHEEL",
            "STRAIGHT",
            "TURN",
            "STRAIGHT_DISTANCE",
            "TURN_ANGLE",
        ):
            return self._start_cal_test(
                response_session, request, action, args
            )

        if action == "STOP":
            if args:
                return build_err(response_session, request, "CALIBRATE", "BAD_FRAME")
            if self.test.state == "RUNNING":
                self._stop_test_outputs()
                self.test.state = "ABORTED"
                self.test.fault = "STOPPED"
            return build_ok(
                response_session, request, "CALIBRATE", ["STOP", 1]
            )

        return build_err(response_session, request, "CALIBRATE", "BAD_ACTION")

    def _cal_get_payload(self, section: str, rest: Sequence[str]) -> list[Any]:
        if section == "STATUS":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET STATUS 无额外参数")
            return [
                "STATUS",
                int(self.cal.get("calibration_version", 0)),
                1 if self.cal_complete else 0,
                self._status_calibrated(),
                int(self.cal_verified_mask),
                self.cal_fault if self.cal_fault != "NONE" else "NONE",
            ]
        if section == "MAP":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET MAP 无额外参数")
            return ["MAP", *[int(self.cal["wheel_map"][w]) for w in WHEEL_NAMES]]
        if section == "SIGNS":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET SIGNS 无额外参数")
            return [
                "SIGNS",
                *[int(self.cal["encoder_sign"][w]) for w in WHEEL_NAMES],
                *[int(self.cal["motor_sign"][w]) for w in WHEEL_NAMES],
            ]
        if section == "WHEEL":
            if len(rest) != 1:
                raise ProtocolError("BAD_FRAME", "GET WHEEL 需要轮位 0..3")
            wheel = parse_int(rest[0], "wheel", 0, 3)
            name = WHEEL_NAMES[wheel]
            params = self.cal["wheels"][name]
            return [
                "WHEEL",
                wheel,
                int(params["counts_per_m"]),
                int(params["pwm_start"]),
                int(params["pwm_deadzone"]),
                int(params["speed_deadzone_mm_s"]),
            ]
        if section == "TURN":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET TURN 无额外参数")
            t = self.cal["turn"]
            return [
                "TURN",
                int(t["forward_scale_permille"]),
                int(t["effective_track_mm"]),
                int(t["scale_permille"]),
            ]
        if section == "LIMITS":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET LIMITS 无额外参数")
            lim = self.cal["limits"]
            return [
                "LIMITS",
                int(lim["max_speed_mm_s"]),
                int(lim["pwm_max"]),
            ]
        if section == "TEST":
            if rest:
                raise ProtocolError("BAD_FRAME", "GET TEST 无额外参数")
            t = self.test
            return [
                "TEST",
                t.state,
                t.test_action,
                t.wheel,
                t.duration_ms,
                t.elapsed_ms,
                t.enc[0],
                t.enc[1],
                t.enc[2],
                t.enc[3],
                t.distance_mm,
                t.heading_delta_mdeg,
                t.fault,
            ]
        raise ProtocolError("BAD_ACTION", f"未知 GET 分节 {section}")

    # -------------------------- calibration tests ---------------------
    def _start_cal_test(
        self, response_session: str, request: int, action: str, args: Sequence[str]
    ) -> bytes:
        if self._cal_busy(include_route=True):
            return build_err(response_session, request, "CALIBRATE", "BUSY")
        if not self.cal_complete:
            return build_err(response_session, request, "CALIBRATE", "INCOMPLETE")
        if self.cal_fault != "NONE":
            return build_err(response_session, request, "CALIBRATE", "FAULT")
        max_speed = int(self.cal["limits"]["max_speed_mm_s"])
        pwm_max = int(self.cal["limits"]["pwm_max"])
        test = _TestState()
        test.started_at = self.now_ms
        test.fault_mode = self.faults.test_fault_mode
        try:
            if action == "RAW":
                if len(args) != 3:
                    raise ProtocolError("BAD_FRAME", "RAW 字段数量错误")
                wheel = parse_uint(args[0], "wheel", 0, 3)
                pulse = parse_int(args[1], "pulse", -pwm_max, pwm_max)
                if pulse != 0 and abs(pulse) < 200:
                    raise ProtocolError("RANGE", "pulse 幅值必须为 0 或 200..pwm_max")
                duration = parse_uint(args[2], "duration_ms", 50, 2000)
                test.test_action = "RAW"
                test.wheel = wheel
                test.duration_ms = duration
                test.timeout_ms = duration
                test.target_time_ms = duration
                test.raw_pulse = pulse
                test.turn_rate_mdeg_s = 0
            elif action == "WHEEL":
                if len(args) != 3:
                    raise ProtocolError("BAD_FRAME", "WHEEL 字段数量错误")
                wheel = parse_uint(args[0], "wheel", 0, 3)
                speed = parse_int(args[1], "speed_mm_s", -max_speed, max_speed)
                if speed == 0 or abs(speed) < 50:
                    raise ProtocolError("RANGE", "speed 绝对幅值必须为 50..max_speed")
                duration = parse_uint(args[2], "duration_ms", 50, 2000)
                test.test_action = "WHEEL"
                test.wheel = wheel
                test.speed_mm_s = speed
                test.duration_ms = duration
                test.timeout_ms = duration
                test.target_time_ms = duration
            elif action == "STRAIGHT":
                if len(args) != 2:
                    raise ProtocolError("BAD_FRAME", "STRAIGHT 字段数量错误")
                speed = parse_uint(args[0], "speed_mm_s", 50, max_speed)
                duration = parse_uint(args[1], "duration_ms", 50, 2000)
                test.test_action = "STRAIGHT"
                test.speed_mm_s = speed
                test.duration_ms = duration
                test.timeout_ms = duration
                test.target_time_ms = duration
            elif action == "TURN":
                if len(args) != 2:
                    raise ProtocolError("BAD_FRAME", "TURN 字段数量错误")
                rate = parse_int(args[0], "turn_rate_mdeg_s", -30000, 30000)
                if rate == 0 or abs(rate) < 5000:
                    raise ProtocolError("RANGE", "turn_rate 绝对幅值必须为 5000..30000")
                duration = parse_uint(args[1], "duration_ms", 50, 2000)
                test.test_action = "TURN"
                test.turn_rate_mdeg_s = rate
                test.duration_ms = duration
                test.timeout_ms = duration
                test.target_time_ms = duration
            elif action == "STRAIGHT_DISTANCE":
                if len(args) != 2:
                    raise ProtocolError("BAD_FRAME", "STRAIGHT_DISTANCE 字段数量错误")
                distance = parse_uint(args[0], "distance_mm", 50, 1000)
                speed = parse_uint(args[1], "speed_mm_s", 50, max_speed)
                timeout = max(3000, 3 * int(math.ceil(distance * 1000 / speed)))
                test.test_action = "STRAIGHT_DISTANCE"
                test.distance_target_mm = distance
                test.speed_mm_s = speed
                test.duration_ms = timeout
                test.timeout_ms = timeout
                test.target_time_ms = int(math.ceil(distance * 1000 / speed))
            elif action == "TURN_ANGLE":
                if len(args) != 2:
                    raise ProtocolError("BAD_FRAME", "TURN_ANGLE 字段数量错误")
                angle = parse_int(args[0], "angle_mdeg", -180000, 180000)
                if angle == 0 or abs(angle) < 3000:
                    raise ProtocolError("RANGE", "angle_mdeg 必须为 ±3000..±180000")
                rate = parse_uint(args[1], "turn_rate_mdeg_s", 5000, 30000)
                timeout = max(3000, 3 * int(math.ceil(abs(angle) * 1000 / rate)))
                test.test_action = "TURN_ANGLE"
                test.angle_target_mdeg = angle
                test.turn_rate_mdeg_s = rate
                test.duration_ms = timeout
                test.timeout_ms = timeout
                test.target_time_ms = int(math.ceil(abs(angle) * 1000 / rate))
        except ProtocolError as exc:
            return build_err(response_session, request, "CALIBRATE", exc.code)
        test.state = "RUNNING"
        test.elapsed_ms = 0
        test.fault = "NONE"
        self.test = test
        self.point_index = -1
        return build_ok(
            response_session,
            request,
            "CALIBRATE",
            [action, "ACCEPTED", test.duration_ms],
        )

    def _stop_test_outputs(self) -> None:
        # No physical outputs in the simulator.
        pass

    def _update_test(self) -> None:
        test = self.test
        if test.state != "RUNNING":
            return
        elapsed = min(max(0, self.now_ms - test.started_at), test.timeout_ms)
        test.elapsed_ms = elapsed
        mode = test.fault_mode
        if mode == "WHEEL_NO_COUNT" and elapsed >= 500:
            self._test_fault("WHEEL_NO_COUNT", latch=True)
            return
        if mode == "TEST_TIMEOUT" and elapsed >= test.timeout_ms:
            self._test_fault("TEST_TIMEOUT", latch=False)
            return
        complete = elapsed >= test.target_time_ms
        if mode == "TEST_TIMEOUT":
            complete = False
        if test.test_action in ("STRAIGHT_DISTANCE", "TURN_ANGLE"):
            complete = elapsed >= test.target_time_ms
            if mode == "TEST_TIMEOUT":
                complete = False
        self._compute_test_values(test, min(elapsed, test.target_time_ms))
        if complete:
            test.elapsed_ms = test.target_time_ms
            test.state = "COMPLETED"
            test.fault = "NONE"
            self._apply_test_verified(test)
        elif elapsed >= test.timeout_ms:
            self._test_fault("TEST_TIMEOUT", latch=False)

    def _compute_test_values(self, test: _TestState, elapsed: int) -> None:
        enc = [0, 0, 0, 0]
        distance = 0
        heading = 0
        if test.test_action == "RAW":
            wheel = test.wheel
            if test.raw_pulse != 0:
                sign = 1 if test.raw_pulse > 0 else -1
                count = max(1, int(round(abs(test.raw_pulse) * elapsed / 1000)))
                enc[wheel] = sign * count
                distance = int(round(count * 1000 / max(1, int(self.cal["wheels"][WHEEL_NAMES[wheel]]["counts_per_m"]))))
        elif test.test_action == "WHEEL":
            wheel = test.wheel
            if test.speed_mm_s != 0:
                sign = 1 if test.speed_mm_s > 0 else -1
                distance = int(round(abs(test.speed_mm_s) * elapsed / 1000))
                cpm = int(self.cal["wheels"][WHEEL_NAMES[wheel]]["counts_per_m"])
                count = max(1, int(round(distance * cpm / 1000)))
                enc[wheel] = sign * count
                if sign < 0:
                    distance = -distance
        elif test.test_action == "STRAIGHT":
            distance = int(round(test.speed_mm_s * elapsed / 1000))
            for i, name in enumerate(WHEEL_NAMES):
                cpm = int(self.cal["wheels"][name]["counts_per_m"])
                enc[i] = max(1, int(round(distance * cpm / 1000))) if elapsed > 0 else 0
        elif test.test_action == "TURN":
            heading = int(round(test.turn_rate_mdeg_s * elapsed / 1000))
            base = max(1, int(round(abs(heading) / 100))) if elapsed > 0 else 0
            if test.turn_rate_mdeg_s > 0:
                enc = [-base, base, -base, base]
            elif test.turn_rate_mdeg_s < 0:
                enc = [base, -base, base, -base]
        elif test.test_action == "STRAIGHT_DISTANCE":
            distance = min(
                test.distance_target_mm,
                int(round(test.speed_mm_s * elapsed / 1000)),
            )
            for i, name in enumerate(WHEEL_NAMES):
                cpm = int(self.cal["wheels"][name]["counts_per_m"])
                enc[i] = max(1, int(round(distance * cpm / 1000))) if elapsed > 0 else 0
        elif test.test_action == "TURN_ANGLE":
            angle = test.angle_target_mdeg
            sign = 1 if angle > 0 else -1
            magnitude = min(
                abs(angle),
                int(round(test.turn_rate_mdeg_s * elapsed / 1000)),
            )
            heading = sign * magnitude
            base = max(1, int(round(magnitude / 100))) if elapsed > 0 else 0
            if sign > 0:
                enc = [-base, base, -base, base]
            else:
                enc = [base, -base, base, -base]
        test.enc = enc
        test.distance_mm = distance
        test.heading_delta_mdeg = heading

    def _test_fault(self, fault: str, *, latch: bool) -> None:
        test = self.test
        test.state = "FAULT"
        test.fault = fault
        self._stop_test_outputs()
        if latch:
            self.cal_fault = fault
            self.cal_calibrated = 0
            self.cal_verified_mask = 0
            if self.mission_state in ("countdown", "running"):
                self.mission_fault = fault
                self._finish_run("fault")

    def _apply_test_verified(self, test: _TestState) -> None:
        enc = test.enc
        if test.test_action == "RAW" or test.test_action == "WHEEL":
            wheel = test.wheel
            if 0 <= wheel < 4 and enc[wheel] != 0:
                self.cal_verified_mask |= 1 << wheel
        elif test.test_action in ("STRAIGHT", "STRAIGHT_DISTANCE"):
            if all(v > 0 for v in enc):
                self.cal_verified_mask |= 0x0F
        elif test.test_action in ("TURN", "TURN_ANGLE"):
            positive = (
                test.turn_rate_mdeg_s > 0
                if test.test_action == "TURN"
                else test.angle_target_mdeg > 0
            )
            if positive:
                ok = enc[0] < 0 and enc[2] < 0 and enc[1] > 0 and enc[3] > 0
            else:
                ok = enc[0] > 0 and enc[2] > 0 and enc[1] < 0 and enc[3] < 0
            if ok:
                self.cal_verified_mask |= 0x0F


class MockMcuTransport(BaseTransport):
    """Host-side transport connected to a :class:`MockMCU`."""

    def __init__(
        self,
        mcu: MockMCU,
        *,
        fragment_size: Optional[int] = None,
        auto_open: bool = True,
    ) -> None:
        self.mcu = mcu
        self.fragment_size = fragment_size
        self._connected = bool(auto_open)
        self.open_count = 0
        self.close_count = 0
        self.tx_writes: list[bytes] = []
        self._lock = threading.Lock()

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

    def disconnect(self) -> None:
        with self._lock:
            self._connected = False
        self.mcu._drop_host_outbox()

    def reconnect(self) -> None:
        with self._lock:
            self._connected = True

    def read(self) -> bytes:
        with self._lock:
            if not self._connected:
                raise TransportError("DISCONNECTED", "模拟 USB 已拔出")
        return self.mcu._read_host(self.fragment_size)

    def write(self, data: bytes) -> None:
        with self._lock:
            if not self._connected:
                raise TransportError("DISCONNECTED", "模拟 USB 已拔出")
            self.tx_writes.append(bytes(data))
        self.mcu.receive_bytes(bytes(data))


# Convenience aliases used in tests/README.
MockSerialTransport = MockMcuTransport
