"""Real C process-pipe regression tests for EditorController and SerialClient.

These tests link/run the real C route_service core through
``tests/integration/pipe_transport.py`` (WSL/POSIX + prebuilt harness).
They are skipped on native Windows where ``select`` cannot poll pipe handles,
or when the harness binary is not available.  Build the harness with the C
sources from ``tests/integration/run_tests.sh`` (or point
``ROUTE_CAR_PIPE_HARNESS`` at a prebuilt ``build_pipe_mcu``).
"""

from __future__ import annotations

import os
from pathlib import Path
import sys
import tempfile
import time
import unittest

PROJECT_ROOT = Path(__file__).resolve().parents[2]
TOOLS_ROOT = PROJECT_ROOT / "tools"
INTEGRATION_DIR = PROJECT_ROOT / "tests" / "integration"
for _p in (str(TOOLS_ROOT), str(INTEGRATION_DIR)):
    if _p not in sys.path:
        sys.path.insert(0, _p)

from pipe_transport import PipeMcuTransport  # noqa: E402
from route_editor.calibration import (  # noqa: E402
    Calibration,
    default_wizard_dict,
    parse_calibrate_ok,
)
from route_editor.controller import EditorController  # noqa: E402
from route_editor.protocol import (  # noqa: E402
    FrameDecoder,
    ZERO_SESSION,
    parse_route_crc,
)
from route_editor.route_model import Route, Waypoint  # noqa: E402
from route_editor.run_state import RunState, RunStateStore  # noqa: E402
from route_editor.serial_client import BaseTransport, TransportError  # noqa: E402


def harness_path() -> Path:
    env = os.environ.get("ROUTE_CAR_PIPE_HARNESS")
    if env:
        return Path(env)
    candidates = [
        Path(__file__).resolve().parent / ".integration" / "build_pipe_mcu",
        INTEGRATION_DIR / "build_pipe_mcu",
        INTEGRATION_DIR / "build" / "build_pipe_mcu",
    ]
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return candidates[0]


def make_cal(version: int = 7, counts_per_m: int = 6000) -> Calibration:
    data = default_wizard_dict("2026-12-22")
    data["calibration_version"] = version
    data["firmware_sha256"] = "a" * 64
    data["ground"] = "real-c-host"
    data["load"] = "no-load"
    for wheel in data["wheels"].values():
        wheel["counts_per_m"] = counts_per_m
    return Calibration.from_dict(data)


def make_line_route(end_y: int = 120, speed: int = 100, sample_final: bool = True) -> Route:
    route = Route(
        name="real-c-line",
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


class RecordingPipeTransport(PipeMcuTransport):
    def __init__(self, env=None, harness=None):
        super().__init__(env=env, harness=harness)
        self.writes: list[bytes] = []

    def write(self, data: bytes) -> None:
        self.writes.append(bytes(data))
        super().write(data)

    def frames(self, start_index: int = 0) -> list:
        decoder = FrameDecoder()
        frames = []
        for chunk in self.writes[start_index:]:
            frames.extend(decoder.feed(chunk))
        return frames


class PersistentPipeLink(BaseTransport):
    """Survives client/controller detach so the same C process stays alive."""

    def __init__(self, env=None, harness=None):
        self.inner = PipeMcuTransport(env=env, harness=harness)
        self.inner.open()
        self.attached = False
        self.writes: list[bytes] = []

    def open(self) -> None:
        if not self.inner.is_open:
            raise TransportError("DISCONNECTED", "C harness process exited")
        self.attached = True

    def close(self) -> None:
        # Simulate USB unplug from the host while the MCU keeps running.
        self.attached = False

    @property
    def is_open(self) -> bool:
        return self.attached and self.inner.is_open

    def read(self) -> bytes:
        if not self.attached:
            raise TransportError("DISCONNECTED", "host detached from C harness")
        return self.inner.read()

    def write(self, data: bytes) -> None:
        if not self.attached:
            raise TransportError("DISCONNECTED", "host detached from C harness")
        self.writes.append(bytes(data))
        self.inner.write(data)

    def frames(self, start_index: int = 0) -> list:
        decoder = FrameDecoder()
        frames = []
        for chunk in self.writes[start_index:]:
            frames.extend(decoder.feed(chunk))
        return frames

    def shutdown(self) -> None:
        self.attached = False
        self.inner.close()


class RealCControllerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        if os.name == "nt":
            raise unittest.SkipTest(
                "real C pipe transport requires POSIX select on pipes (run under WSL)"
            )
        path = harness_path()
        if not path.exists():
            raise unittest.SkipTest(
                f"real C harness not found at {path}; build tests/integration/run_tests.sh"
            )

    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="real_c_editor_")
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.flash = self.tmp / "flash.bin"
        self.state_path = self.tmp / "state" / "last_run.json"
        self._resources: list[tuple] = []

    def tearDown(self) -> None:
        for kind, obj in reversed(self._resources):
            try:
                if kind == "ctl":
                    obj.disconnect(silent=True)
                elif kind == "transport":
                    obj.close()
                elif kind == "link":
                    obj.shutdown()
            except Exception:
                pass

    def new_controller(self) -> EditorController:
        ctl = EditorController(
            state_store=RunStateStore(self.state_path),
            timeout=2.0,
            max_retries=1,
            auto_load_flash_on_connect=False,
        )
        self._resources.append(("ctl", ctl))
        return ctl

    def new_pipe(self, *, env=None) -> RecordingPipeTransport:
        full_env = {"PIPE_MCU_FLASH": str(self.flash)}
        if env:
            full_env.update(env)
        transport = RecordingPipeTransport(env=full_env, harness=harness_path())
        self._resources.append(("transport", transport))
        return transport

    def wait_terminal(self, ctl: EditorController, timeout: float = 15.0):
        deadline = time.monotonic() + timeout
        last = None
        while time.monotonic() < deadline:
            last = ctl.refresh_status()
            if last.state in ("completed", "cancelled", "fault"):
                return last
            time.sleep(0.1)
        self.fail(f"timeout waiting for terminal state; last={last}")

    # ------------------------------------------------------------------
    def test_real_c_first_connect_fresh_and_persisted_high_counter(self):
        # Fresh state: zero-session STATUS probe is request 1, OPEN is request 2.
        ctl = self.new_controller()
        transport = self.new_pipe()
        status = ctl.connect_transport(transport, port_label="REAL_C")
        self.assertTrue(ctl.bound)
        self.assertNotEqual(status.session_token, ZERO_SESSION)
        frames = transport.frames()
        self.assertGreaterEqual(len(frames), 2)
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertEqual(frames[0].session, ZERO_SESSION)
        self.assertEqual(frames[0].request, 1)
        self.assertEqual(frames[1].verb, "OPEN")
        self.assertEqual(frames[1].session, ctl.session_token)
        self.assertEqual(frames[1].request, 2)
        self.assertGreater(frames[1].request, frames[0].request)
        self.assertFalse(
            any("REQUEST_CONFLICT" in e.message for e in ctl.get_log_entries())
        )
        ctl.disconnect(silent=True)

        # Persisted high counter with a freshly started C process: probe uses
        # 500, OPEN must use 501 (real C high-water marks the probe).
        self.flash = self.tmp / "flash_high.bin"
        self.state_path = self.tmp / "state_high" / "last_run.json"
        store = RunStateStore(self.state_path)
        store.save(
            RunState(
                session_token=ZERO_SESSION,
                request_counter=500,
                route_id=9,
                run_id=8,
            )
        )
        ctl2 = self.new_controller()
        transport2 = self.new_pipe()
        status2 = ctl2.connect_transport(transport2, port_label="REAL_C")
        self.assertTrue(ctl2.bound)
        self.assertNotEqual(status2.session_token, ZERO_SESSION)
        frames2 = transport2.frames()
        self.assertEqual(frames2[0].verb, "STATUS")
        self.assertEqual(frames2[0].session, ZERO_SESSION)
        self.assertEqual(frames2[0].request, 500)
        self.assertEqual(frames2[1].verb, "OPEN")
        self.assertEqual(frames2[1].session, ctl2.session_token)
        self.assertEqual(frames2[1].request, 501)
        self.assertGreater(frames2[1].request, frames2[0].request)
        self.assertEqual(ctl2.run_state.route_id, 0)
        self.assertEqual(ctl2.run_state.run_id, 0)
        self.assertEqual(status2.session_token, ctl2.session_token)
        stored = store.load()
        self.assertEqual(stored.session_token, ctl2.session_token)
        self.assertGreaterEqual(stored.request_counter, 502)
        self.assertFalse(
            any("REQUEST_CONFLICT" in e.message for e in ctl2.get_log_entries())
        )

    def test_trial_track_roundtrip_without_flash_write(self):
        ctl = self.new_controller()
        ctl.connect_transport(self.new_pipe(), port_label="REAL_C")
        self.assertTrue(ctl.upload_calibration(make_cal(), save_flash=True).success)
        before = self.flash.read_bytes()
        self.assertEqual(ctl.trial_turn_track(480)["effective_track_mm"], 480)
        self.assertEqual(ctl.read_turn_parameters()["effective_track_mm"], 480)
        self.assertEqual(self.flash.read_bytes(), before)
        self.assertEqual(ctl.calibration_load().calibrated, 1)
        self.assertEqual(ctl.board_calibration["turn"]["effective_track_mm"], 200)

    def test_real_c_calibration_upload_sequence_save_diag_defaults_load(self):
        ctl = self.new_controller()
        transport = self.new_pipe()
        ctl.connect_transport(transport, port_label="REAL_C")
        cal = make_cal(version=7, counts_per_m=6000)
        start_index = len(transport.writes)
        result = ctl.upload_calibration(cal, save_flash=True)
        self.assertTrue(result.success, result)
        self.assertEqual(result.calibrated, 1)
        self.assertEqual(result.complete, 1)
        self.assertTrue(result.checked)
        self.assertTrue(result.flash_saved)
        self.assertIsNone(result.flash_error)
        self.assertGreaterEqual(result.flash_generation or 0, 1)
        self.assertEqual(result.mismatches, [])

        frames = transport.frames(start_index)
        cal_actions = [
            f.fields[0] for f in frames
            if f.verb == "CALIBRATE" and f.fields
        ]
        self.assertEqual(
            cal_actions,
            [
                "RESET", "SET_VERSION", "SET_MAP", "SET_SIGNS",
                "SET_WHEEL", "SET_WHEEL", "SET_WHEEL", "SET_WHEEL",
                "SET_TURN", "SET_LIMITS",
                "GET", "GET", "GET", "GET", "GET", "GET", "GET", "GET", "GET",
                "CHECK", "SAVE",
            ],
        )
        self.assertTrue(self.flash.exists())
        flash_before = self.flash.read_bytes()

        diag = ctl.read_calibration_diag()
        self.assertEqual(diag["schema"], 1)
        self.assertEqual(diag["length"], 126)
        self.assertGreaterEqual(diag["generation"], 1)
        self.assertIn(diag["slot"], (0, 1))
        self.assertRegex(diag["crc32"], r"^[0-9A-F]{8}$")
        self.assertEqual(diag["slot0_valid"] + diag["slot1_valid"], 1)
        self.assertEqual(diag["cal_ver"], 7)
        self.assertEqual(diag["complete"], 1)
        self.assertEqual(diag["calibrated"], 1)
        self.assertEqual(diag["fault"], "NONE")
        generation_before = diag["generation"]

        # DEFAULTS resets RAM only; Flash bytes and generation stay valid.
        info = ctl.calibration_defaults()
        self.assertEqual(info.complete, 0)
        self.assertEqual(info.calibrated, 0)
        self.assertEqual(self.flash.read_bytes(), flash_before)
        diag_after_defaults = ctl.read_calibration_diag()
        self.assertEqual(diag_after_defaults["generation"], generation_before)
        self.assertEqual(diag_after_defaults["length"], 126)
        self.assertEqual(diag_after_defaults["slot0_valid"] + diag_after_defaults["slot1_valid"], 1)
        self.assertEqual(diag_after_defaults["calibrated"], 0)

        # LOAD restores the saved snapshot and calibrated=1.
        loaded = ctl.calibration_load()
        self.assertEqual(loaded.calibrated, 1)
        self.assertEqual(loaded.cal_ver, 7)
        self.assertEqual(ctl.refresh_status().calibrated, 1)
        diag_loaded = ctl.read_calibration_diag()
        self.assertEqual(diag_loaded["generation"], generation_before)
        self.assertEqual(diag_loaded["calibrated"], 1)
        self.assertEqual(ctl.calibration_save()["calibrated"], 1)
        # Same content SAVE must not bump generation or rewrite Flash.
        self.assertEqual(self.flash.read_bytes(), flash_before)
        self.assertEqual(ctl.read_calibration_diag()["generation"], generation_before)

    def test_final_measurement_sync_persists_corrected_parameters(self):
        ctl = self.new_controller()
        transport = self.new_pipe()
        ctl.connect_transport(transport, port_label="REAL_C")
        self.assertTrue(ctl.upload_calibration(make_cal(), save_flash=True).success)
        data = make_cal(counts_per_m=4545).to_dict()
        data["turn"]["scale_permille"] = 1059
        corrected = Calibration.from_dict(data)
        start = len(transport.writes)
        result = ctl.upload_calibration(corrected, reset=False,
                                        sync_only_changed=True, save_flash=True)
        self.assertTrue(result.success and result.flash_saved, result)
        actions = [f.fields[0] for f in transport.frames(start) if f.verb == "CALIBRATE"]
        self.assertIn("SET_WHEEL", actions)
        self.assertIn("SET_TURN", actions)
        self.assertNotIn("RESET", actions)
        self.assertEqual(actions[-2:], ["CHECK", "SAVE"])
        ctl.disconnect(silent=True)
        rebooted = self.new_controller()
        rebooted.connect_transport(self.new_pipe(), port_label="REAL_C_REBOOT")
        actual = rebooted.refresh_calibration_snapshot()
        self.assertTrue(all(w["counts_per_m"] == 4545 for w in actual["wheels"].values()))
        _, turn = parse_calibrate_ok(rebooted._calibrate_send("GET", ["TURN"]))
        self.assertEqual(turn, ("TURN", "1000", "200", "1059"))
        self.assertEqual(rebooted.calibration_status.calibrated, 1)
        flash_before = self.flash.read_bytes()
        start = len(rebooted.client.transport.writes)
        repeated = rebooted.upload_calibration(corrected, reset=False,
                                               sync_only_changed=True, save_flash=True)
        self.assertTrue(repeated.success, repeated)
        repeated_actions = [f.fields[0] for f in rebooted.client.transport.frames(start)
                            if f.verb == "CALIBRATE"]
        self.assertFalse(any(action.startswith("SET_") for action in repeated_actions))
        self.assertEqual(self.flash.read_bytes(), flash_before)

    def test_real_c_route_execute_result_pagination_and_stop(self):
        ctl = self.new_controller()
        transport = self.new_pipe()
        ctl.connect_transport(transport, port_label="REAL_C")
        self.assertTrue(ctl.upload_calibration(make_cal(), save_flash=True).success)
        route = make_line_route(end_y=120, speed=100, sample_final=True)
        route_path = self.tmp / "route.json"
        outcome = ctl.execute_route(route_path, route)
        self.assertTrue(outcome.accepted)
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        self.assertTrue(route_path.exists())
        final_status = self.wait_terminal(ctl, timeout=15.0)
        self.assertEqual(final_status.state, "completed")
        snapshot = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snapshot.run_id, outcome.run_id)
        self.assertEqual(snapshot.summary.state, "completed")
        self.assertEqual(snapshot.summary.fault, "NONE")
        self.assertEqual(snapshot.summary.reached_count, 2)
        self.assertGreaterEqual(snapshot.summary.sample_count, 1)
        self.assertGreater(len(snapshot.trace), 0)
        self.assertEqual(len(snapshot.samples), snapshot.summary.sample_count)
        self.assertEqual(len(snapshot.trace), snapshot.summary.trace_count)
        first = snapshot.samples[0]
        self.assertIn(first.gas_quality, ("OK", "TIMEOUT", "INVALID"))
        self.assertIn(first.pm_quality, ("OK", "TIMEOUT", "INVALID"))
        # A second run can be accepted after terminal and cancelled by STOP.
        outcome2 = ctl.execute_route(
            self.tmp / "route2.json", route, confirm_callback=lambda s: True
        )
        self.assertTrue(outcome2.accepted)
        self.assertGreater(outcome2.run_id, outcome.run_id)
        state = ctl.stop_run(outcome2.run_id)
        self.assertEqual(state, "cancelled")
        st2 = ctl.refresh_status()
        self.assertEqual(st2.state, "cancelled")
        snap2 = ctl.fetch_results(outcome2.run_id)
        self.assertEqual(snap2.summary.state, "cancelled")

    def test_real_c_same_session_reconnect_keeps_process_run_and_result(self):
        link = PersistentPipeLink(
            env={"PIPE_MCU_FLASH": str(self.flash)}, harness=harness_path()
        )
        self._resources.append(("link", link))
        ctl1 = self.new_controller()
        ctl1.connect_transport(link, port_label="REAL_C")
        token = ctl1.session_token
        self.assertTrue(ctl1.bound)
        self.assertTrue(ctl1.upload_calibration(make_cal(), save_flash=True).success)
        route = make_line_route(end_y=120, speed=100, sample_final=True)
        outcome = ctl1.execute_route(self.tmp / "route.json", route)
        self.assertTrue(outcome.accepted)
        self.assertEqual(self.wait_terminal(ctl1, timeout=15.0).state, "completed")
        snap = ctl1.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.state, "completed")
        counter_before = ctl1.run_state.request_counter
        ctl1.disconnect()  # detaches host; C process keeps running same power
        self.assertFalse(ctl1.connected)
        mark = len(link.writes)
        time.sleep(0.1)
        ctl2 = self.new_controller()
        status = ctl2.connect_transport(link, port_label="REAL_C")
        self.assertTrue(ctl2.bound)
        self.assertEqual(ctl2.session_token, token)
        self.assertEqual(status.state, "completed")
        self.assertEqual(status.run_id, outcome.run_id)
        frames = link.frames(mark)
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertEqual(frames[0].session, ZERO_SESSION)
        self.assertGreaterEqual(frames[0].request, counter_before)
        self.assertNotIn("OPEN", [f.verb for f in frames])
        self.assertIsNotNone(ctl2.last_result)
        self.assertEqual(ctl2.last_result.run_id, outcome.run_id)
        self.assertEqual(ctl2.run_state.run_id, outcome.run_id)
        # Reconnect session can execute a new route with a new run_id.
        outcome2 = ctl2.execute_route(
            self.tmp / "route2.json", route, confirm_callback=lambda s: True
        )
        self.assertTrue(outcome2.accepted)
        self.assertGreater(outcome2.run_id, outcome.run_id)
        self.assertEqual(ctl2.session_token, token)

    def test_real_c_mcu_restart_autoloads_flash_clears_route_and_reuses_cal(self):
        ctl1 = self.new_controller()
        transport1 = self.new_pipe()
        ctl1.connect_transport(transport1, port_label="REAL_C")
        cal = make_cal(version=8, counts_per_m=6100)
        self.assertTrue(ctl1.upload_calibration(cal, save_flash=True).success)
        diag1 = ctl1.read_calibration_diag()
        generation = diag1["generation"]
        route = make_line_route(end_y=120, speed=100, sample_final=True)
        # Accept a run, then restart the MCU process (power cycle) mid-countdown.
        outcome = ctl1.execute_route(self.tmp / "route.json", route)
        self.assertTrue(outcome.accepted)
        old_token = ctl1.session_token
        old_counter = ctl1.run_state.request_counter
        self.assertTrue(self.flash.exists())
        flash_bytes = self.flash.read_bytes()
        ctl1.disconnect(silent=True)  # closes process 1

        ctl2 = self.new_controller()
        transport2 = self.new_pipe()
        status = ctl2.connect_transport(transport2, port_label="REAL_C")
        self.assertTrue(ctl2.bound)
        self.assertNotEqual(ctl2.session_token, old_token)
        self.assertEqual(status.state, "idle")
        self.assertEqual(status.route_id, 0)
        self.assertEqual(status.run_id, 0)
        self.assertEqual(status.calibrated, 1)
        self.assertEqual(ctl2.run_state.route_id, 0)
        self.assertEqual(ctl2.run_state.run_id, 0)
        self.assertEqual(ctl2.calibration_status.calibrated, 1)
        self.assertEqual(ctl2.calibration_status.cal_ver, 8)
        frames = transport2.frames()
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertEqual(frames[0].session, ZERO_SESSION)
        self.assertEqual(frames[0].request, old_counter)
        self.assertEqual(frames[1].verb, "OPEN")
        self.assertEqual(frames[1].request, old_counter + 1)
        self.assertGreater(frames[1].request, frames[0].request)
        cal_actions = [
            f.fields[0] for f in frames if f.verb == "CALIBRATE"
        ]
        self.assertNotIn("RESET", cal_actions)
        self.assertNotIn("SET_MAP", cal_actions)
        self.assertNotIn("SET_WHEEL", cal_actions)
        self.assertNotIn("SET_LIMITS", cal_actions)
        self.assertNotIn("CHECK", cal_actions)
        self.assertNotIn("SAVE", cal_actions)
        self.assertNotIn("LOAD", cal_actions)
        self.assertIn("DIAG", cal_actions)
        diag2 = ctl2.calibration_diag
        self.assertEqual(diag2.get("generation"), generation)
        self.assertEqual(diag2.get("length"), 126)
        self.assertEqual(diag2.get("calibrated"), 1)
        self.assertEqual(self.flash.read_bytes(), flash_bytes)
        # Calibration auto-loaded from Flash: route upload/execute works without
        # re-uploading any calibration parameters.
        outcome2 = ctl2.execute_route(self.tmp / "route_after_restart.json", route)
        self.assertTrue(outcome2.accepted)
        self.assertEqual(outcome2.route_id, 1)
        self.assertEqual(outcome2.run_id, 1)
        self.assertEqual(
            self.wait_terminal(ctl2, timeout=15.0).state, "completed"
        )
        self.assertEqual(ctl2.fetch_results(outcome2.run_id).summary.state, "completed")


if __name__ == "__main__":
    unittest.main()
