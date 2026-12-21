"""Shared helpers for the C-pipe / Python SerialClient integration tests."""
from __future__ import annotations

import json
import os
import sys
import tempfile
import time
from pathlib import Path
from typing import Any, Iterable, Optional

PROJECT_ROOT = Path(__file__).resolve().parents[2]
TOOLS_ROOT = PROJECT_ROOT / "tools"
for _p in (str(TOOLS_ROOT), str(Path(__file__).resolve().parent)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

from pipe_transport import PipeMcuTransport  # noqa: E402
from route_editor.calibration import (  # noqa: E402
    Calibration,
    build_upload_actions,
    default_wizard_dict,
    parse_calibrate_ok,
    parse_check_payload,
    parse_get_status,
)
from route_editor.protocol import ZERO_SESSION, parse_route_crc, parse_uint  # noqa: E402
from route_editor.route_model import Route, Waypoint  # noqa: E402
from route_editor.serial_client import SerialClient  # noqa: E402


def make_calibration(version: int = 7, counts_per_m: int = 6000) -> Calibration:
    data = default_wizard_dict("2026-12-22")
    data["calibration_version"] = version
    data["firmware_sha256"] = "a" * 64
    data["ground"] = "integration-host"
    data["load"] = "no-load"
    for wheel in data["wheels"].values():
        wheel["counts_per_m"] = counts_per_m
    return Calibration.from_dict(data)


def make_line_route(
    *,
    end_y: int = 120,
    speed: int = 100,
    sample_final: bool = True,
) -> Route:
    route = Route(
        name="integration-line",
        speed_mm_s=speed,
        turn_rate_mdeg_s=20000,
        sample_failure_policy="continue",
        waypoints=[
            Waypoint(0, 0, False, 0),
            Waypoint(0, end_y, sample_final, 0),
        ],
    )
    route.validate()
    return route


class McuSession:
    """One pipe_mcu child process plus a real Python SerialClient."""

    def __init__(
        self,
        flash_path: Path,
        env: Optional[dict[str, str]] = None,
        *,
        timeout: float = 1.5,
    ) -> None:
        self.flash_path = Path(flash_path)
        self.env = dict(env or {})
        self.env.setdefault("PIPE_MCU_FLASH", str(self.flash_path))
        self.timeout = timeout
        self.transport: Optional[PipeMcuTransport] = None
        self.client: Optional[SerialClient] = None
        self.token = ZERO_SESSION
        self.request_counter = 0

    # -- lifecycle -----------------------------------------------------
    def start(self, *, handshake: bool = True, token: Optional[str] = None) -> None:
        self.transport = PipeMcuTransport(self.env)
        self.client = SerialClient(
            transport=self.transport,
            timeout=self.timeout,
            max_retries=0,
        )
        self.client.open()
        self.request_counter = 0
        self.token = ZERO_SESSION
        if handshake:
            self.handshake(token=token)

    def close(self) -> None:
        if self.client is not None:
            try:
                self.client.close()
            except Exception:
                pass
            self.client = None
        if self.transport is not None:
            try:
                self.transport.close()
            except Exception:
                pass
            self.transport = None

    def restart(self, *, env: Optional[dict[str, str]] = None,
                handshake: bool = True, token: Optional[str] = None) -> None:
        self.close()
        if env:
            self.env.update(env)
        self.start(handshake=handshake, token=token)

    # -- request plumbing ---------------------------------------------
    def alloc_request(self) -> int:
        self.request_counter += 1
        return self.request_counter

    def call(
        self,
        verb: str,
        fields: Iterable[Any] = (),
        *,
        session: Optional[str] = None,
        expected_session: Any = "auto",
        request_id: Optional[int] = None,
        multi: bool = False,
        timeout: Optional[float] = None,
    ):
        assert self.client is not None
        rid = self.alloc_request() if request_id is None else request_id
        sess = self.token if session is None else session
        if expected_session == "auto":
            expected = None if sess == ZERO_SESSION else sess
        else:
            expected = expected_session
        return self.client.exchange(
            verb,
            list(fields),
            session=sess,
            expected_session=expected,
            request_id=rid,
            timeout=timeout if timeout is not None else self.timeout,
            max_retries=0,
            multi=multi,
        )

    def must_ok(self, verb: str, fields: Iterable[Any] = (), **kwargs):
        result = self.call(verb, fields, **kwargs)
        assert result.response is not None, (
            f"no response for {verb} {list(fields)}: {result!r}"
        )
        assert result.response.is_ok, (
            f"{verb} {list(fields)} failed: {result.response!r}"
        )
        return result

    def handshake(self, token: Optional[str] = None) -> None:
        assert self.client is not None
        zero = self.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        assert zero is not None and zero.is_ok, zero
        board_token = zero.session
        if board_token != ZERO_SESSION:
            raise AssertionError(
                f"expected fresh MCU token zero, got {board_token}"
            )
        if token is None:
            token = "1122334455667788"
        # Request ids are monotonic within the power cycle: zero-session
        # STATUS already consumed request 1, so OPEN uses request 2.
        opened = self.call(
            "OPEN", session=token, expected_session=token
        ).response
        assert opened is not None and opened.is_ok, opened
        self.token = token

    # -- convenience protocol flows -----------------------------------
    def upload_calibration(self, calibration: Calibration) -> None:
        for action in build_upload_actions(calibration):
            result = self.must_ok("CALIBRATE", action.fields)
            frame = result.response
            resp_action, rest = parse_calibrate_ok(frame)
            assert resp_action == action.action, (action, resp_action)
            if action.action == "GET":
                if action.args and action.args[0] == "STATUS":
                    parse_get_status(rest)
            elif action.action == "CHECK":
                parse_check_payload(("CHECK", *rest))

    def commit_route(
        self,
        route: Route,
        route_id: int,
        *,
        crc_text: Optional[str] = None,
    ) -> tuple[int, int]:
        crc = route.route_crc(route_id)
        crc_field = str(crc) if crc_text is None else crc_text
        self.must_ok(
            "BEGIN",
            [
                route_id,
                len(route.waypoints),
                route.speed_mm_s,
                route.turn_rate_mdeg_s,
                route.policy_protocol(),
            ],
        )
        for index, wp in enumerate(route.waypoints):
            self.must_ok(
                "POINT",
                [
                    route_id,
                    index,
                    wp.x_mm,
                    wp.y_mm,
                    1 if wp.sample else 0,
                    wp.dwell_ms,
                ],
            )
        result = self.must_ok("COMMIT", [route_id, crc_field])
        frame = result.response
        assert frame is not None
        # COMMIT is not CALIBRATE: fields = COMMIT|route_id|count|route_crc
        assert frame.fields[0] == "COMMIT"
        resp_crc = parse_route_crc(frame.fields[3])
        assert resp_crc == crc, (resp_crc, crc)
        return crc, crc

    def status(self):
        result = self.must_ok("STATUS")
        assert result.response is not None
        return result.response

    def wait_state(self, wanted: set[str], *, timeout: float = 6.0):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            last = self.status()
            state = last.fields[1]
            if state in wanted:
                return last
            time.sleep(0.03)
        raise AssertionError(f"timeout waiting {wanted}; last={last}")

    def result_frames(self, run_id: int, kind: str, offset: int = 0,
                      limit: int = 8):
        result = self.call(
            "RESULT", [run_id, kind, offset, limit], multi=True
        )
        assert result.response is not None, result
        frames = list(result.responses) if result.responses else [result.response]
        return frames

    def save_flash_snapshot(self) -> Optional[bytes]:
        if not self.flash_path.exists():
            return None
        return self.flash_path.read_bytes()


def write_run_state(path: Path, **fields: Any) -> None:
    state = {
        "state_version": 1,
        "session_token": ZERO_SESSION,
        "request_counter": 1,
        "route_id": 0,
        "run_id": 0,
        "last_request": None,
        "last_response": None,
        "route_path": None,
        "calibration_path": None,
        "updated_at": "",
    }
    state.update(fields)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(state, ensure_ascii=False, indent=2) + "\n",
                    encoding="utf-8")


def corrupt_both_flash_slots(flash_path: Path) -> None:
    data = bytearray(flash_path.read_bytes())
    assert len(data) == 4096
    data[0] ^= 0x01
    data[2048] ^= 0x01
    flash_path.write_bytes(data)
