from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_calibration, make_route  # noqa: F401
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import FrameDecoder, decode_frame, encode_frame
from tools.route_editor.run_state import RunStateError, RunStateStore


class RecordingTransport(MockMcuTransport):
    def __init__(self, mcu, path_to_check=None):
        super().__init__(mcu)
        self.path_to_check = path_to_check
        self.file_exists_at_first_write = None
        self.writes = []

    def write(self, data: bytes):
        if self.file_exists_at_first_write is None and self.path_to_check is not None:
            self.file_exists_at_first_write = Path(self.path_to_check).exists()
        try:
            frame = decode_frame(data)
            self.writes.append(frame)
        except Exception:
            pass
        super().write(data)


class FailingExecuteStateStore(RunStateStore):
    def save(self, state):
        if state.last_request and state.last_request.get("verb") == "EXECUTE":
            raise RunStateError("STATE_SAVE_FAILED", "injected state persist failure")
        return super().save(state)


class HostDropExecuteTransport(MockMcuTransport):
    """Drop EXECUTE requests before the MCU sees them (unaccepted case)."""

    def __init__(self, mcu, drops=4):
        super().__init__(mcu)
        self.drops = drops

    def write(self, data: bytes):
        try:
            frame = decode_frame(data)
        except Exception:
            return super().write(data)
        if frame.verb == "EXECUTE" and self.drops > 0:
            self.drops -= 1
            with self._lock:
                self.tx_writes.append(bytes(data))
            return  # simulated lost request, MCU never receives it
        return super().write(data)


class ExecuteFlowTests(TempEnvMixin, unittest.TestCase):
    def setup_ready(self, *, store=None, transport_cls=MockMcuTransport, mcu=None, max_retries=3, timeout=0.06):
        mcu = mcu or MockMCU(auto_load_flash=False)
        store = store or RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl = EditorController(
            state_store=store, timeout=timeout, max_retries=max_retries,
            auto_load_flash_on_connect=False,
        )
        transport = transport_cls(mcu)
        ctl.connect_transport(transport, port_label="MOCK")
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        res = ctl.upload_calibration(save_flash=False)
        self.assertTrue(res.success, res)
        return ctl, mcu, transport

    def route_frames_from(self, transport, start_index=0):
        frames = []
        decoder = FrameDecoder()
        for chunk in transport.tx_writes[start_index:]:
            decoder.feed(chunk)
        # decode all concatenated tx bytes (each write is one frame)
        frames = []
        for chunk in transport.tx_writes[start_index:]:
            try:
                frames.append(decode_frame(chunk))
            except Exception:
                pass
        return frames

    def test_save_then_upload_commit_execute_order_and_fields(self):
        mcu = MockMCU(auto_load_flash=False)
        path = self.tmp_dir / "route.json"
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl = EditorController(
            state_store=store, timeout=0.1, max_retries=2, auto_load_flash_on_connect=False
        )
        transport = RecordingTransport(mcu, path_to_check=path)
        ctl.connect_transport(transport, port_label="MOCK")
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl.upload_calibration(save_flash=False).success)
        transport.path_to_check = path
        transport.file_exists_at_first_write = None
        start = len(transport.tx_writes)
        route = make_route(policy="stop", speed=120, turn_rate=25000)
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        self.assertTrue(outcome.persisted)
        self.assertTrue(transport.file_exists_at_first_write)
        frames = self.route_frames_from(transport, start)
        verbs = [f.verb for f in frames]
        self.assertEqual(
            verbs, ["STATUS", "BEGIN", "POINT", "POINT", "POINT", "COMMIT", "EXECUTE"]
        )
        route_id = outcome.route_id
        run_id = outcome.run_id
        self.assertGreater(route_id, 0)
        self.assertGreater(run_id, 0)
        self.assertEqual(
            frames[1].fields,
            (str(route_id), "3", "120", "25000", "STOP"),
        )
        for idx, fp in enumerate(frames[2:5]):
            wp = route.waypoints[idx]
            self.assertEqual(
                fp.fields,
                (
                    str(route_id), str(idx), str(wp.x_mm), str(wp.y_mm),
                    "1" if wp.sample else "0", str(wp.dwell_ms),
                ),
            )
        crc = route.route_crc_field(route_id)
        self.assertEqual(frames[5].fields, (str(route_id), crc))
        self.assertEqual(frames[6].fields, (str(route_id), str(run_id)))
        # All request IDs strictly increase.
        req_ids = [f.request for f in frames]
        self.assertEqual(req_ids, sorted(req_ids))
        self.assertEqual(len(set(req_ids)), len(req_ids))
        # Local state persisted before and after EXECUTE ACK.
        stored = store.load()
        self.assertEqual(stored.route_id, route_id)
        self.assertEqual(stored.run_id, run_id)
        self.assertEqual(stored.session_token, ctl.session_token)
        self.assertEqual(stored.route_path, str(path))
        self.assertEqual(stored.last_request["verb"], "EXECUTE")
        self.assertEqual(stored.last_request["request"], frames[6].request)
        self.assertEqual(stored.last_response["verb"], "OK")
        self.assertEqual(stored.last_response["action"], "EXECUTE")
        self.assertIn("EXECUTE", stored.last_request["frame"])
        self.assertEqual(stored.request_counter, frames[6].request + 1)

    def test_commit_ack_lost_retries_same_frame_and_succeeds(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, mcu, transport = self.setup_ready(mcu=mcu, max_retries=3)
        mcu.faults.drop_response_verbs["COMMIT"] = 3
        start = len(transport.tx_writes)
        route = make_route()
        path = self.tmp_dir / "r.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        frames = self.route_frames_from(transport, start)
        commits = [f for f in frames if f.verb == "COMMIT"]
        self.assertEqual(len(commits), 4)
        self.assertEqual(len({f.raw for f in commits}), 1)
        execs = [f for f in frames if f.verb == "EXECUTE"]
        self.assertEqual(len(execs), 1)
        self.assertEqual(ctl.status.state, "countdown")

    def test_execute_ack_lost_three_times_same_frame_retry_succeeds(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, mcu, transport = self.setup_ready(mcu=mcu, max_retries=3)
        mcu.faults.drop_response_verbs["EXECUTE"] = 3
        start = len(transport.tx_writes)
        route = make_route()
        path = self.tmp_dir / "r.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        self.assertFalse(outcome.via_status_fallback)
        frames = self.route_frames_from(transport, start)
        execs = [f for f in frames if f.verb == "EXECUTE"]
        self.assertEqual(len(execs), 4)
        self.assertEqual(len({f.raw for f in execs}), 1)
        self.assertEqual({f.request for f in execs}, {execs[0].request})
        self.assertEqual(mcu.run_high_water, outcome.run_id)
        self.assertEqual(mcu.current_run_id, outcome.run_id)

    def test_execute_ack_lost_all_retries_falls_back_to_status_accepted(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, mcu, transport = self.setup_ready(mcu=mcu, max_retries=3)
        mcu.faults.drop_response_verbs["EXECUTE"] = 4
        start = len(transport.tx_writes)
        route = make_route()
        path = self.tmp_dir / "r.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        self.assertTrue(outcome.via_status_fallback)
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        frames = self.route_frames_from(transport, start)
        execs = [f for f in frames if f.verb == "EXECUTE"]
        statuses = [f for f in frames if f.verb == "STATUS"]
        self.assertEqual(len(execs), 4)
        self.assertEqual(len({f.raw for f in execs}), 1)
        fallback_statuses = [s for s in statuses if s.session == "0000000000000000"]
        self.assertEqual(len(fallback_statuses), 1)
        self.assertEqual(fallback_statuses[0].session, "0000000000000000")
        self.assertGreater(fallback_statuses[0].request, execs[0].request)
        stored = RunStateStore(self.tmp_dir / "state" / "last_run.json").load()
        self.assertEqual(stored.last_request["verb"], "EXECUTE")
        self.assertEqual(stored.last_response["verb"], "STATUS")
        self.assertEqual(stored.run_id, outcome.run_id)
        self.assertGreaterEqual(stored.request_counter, fallback_statuses[0].request + 1)

    def test_execute_lost_host_side_status_reports_not_accepted_and_new_run_id_retry(self):
        mcu = MockMCU(auto_load_flash=False)
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl = EditorController(
            state_store=store, timeout=0.04, max_retries=3,
            auto_load_flash_on_connect=False,
        )
        transport = HostDropExecuteTransport(mcu, drops=4)
        ctl.connect_transport(transport, port_label="MOCK")
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl.upload_calibration(save_flash=False).success)
        route = make_route()
        path = self.tmp_dir / "r.json"
        outcome = ctl.execute_route(path, route)
        self.assertFalse(outcome.accepted)
        self.assertTrue(outcome.via_status_fallback)
        self.assertEqual(outcome.state, "ready")
        first_run_id = outcome.run_id
        self.assertEqual(mcu.current_run_id, 0)
        # Retry explicitly: new run_id must be greater and accepted.
        outcome2 = ctl.execute_route(path, route)
        self.assertTrue(outcome2.accepted)
        self.assertGreater(outcome2.run_id, first_run_id)
        self.assertEqual(outcome2.run_id, first_run_id + 1)

    def test_save_failure_blocks_upload_and_preserves_old_file(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, mcu, transport = self.setup_ready(mcu=mcu)
        path = self.tmp_dir / "route.json"
        route = make_route()
        # First save a valid file.
        ctl.save_route(path, route)
        original = path.read_bytes()
        before_writes = len(transport.tx_writes)
        # Target a path whose parent does not exist.
        bad_path = self.tmp_dir / "missing_dir" / "route.json"
        with self.assertRaises(ControllerError) as ctx:
            ctl.execute_route(bad_path, route)
        self.assertEqual(ctx.exception.code, "SAVE_FAILED")
        self.assertEqual(ctx.exception.stage, "SAVE_ROUTE")
        self.assertEqual(len(transport.tx_writes), before_writes)
        self.assertEqual(path.read_bytes(), original)

    def test_state_persist_failure_before_execute_stops_sending_execute(self):
        mcu = MockMCU(auto_load_flash=False)
        store = FailingExecuteStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl, mcu, transport = self.setup_ready(store=store, mcu=mcu)
        route = make_route()
        path = self.tmp_dir / "r.json"
        before = len(transport.tx_writes)
        with self.assertRaises(ControllerError) as ctx:
            ctl.execute_route(path, route)
        self.assertEqual(ctx.exception.code, "STATE_SAVE_FAILED")
        self.assertEqual(ctx.exception.stage, "PERSIST_EXECUTE")
        frames = self.route_frames_from(transport, before)
        self.assertEqual(
            [f.verb for f in frames],
            ["STATUS", "BEGIN", "POINT", "POINT", "POINT", "COMMIT"],
        )
        self.assertNotIn("EXECUTE", [f.verb for f in frames])
        self.assertEqual(mcu.current_run_id, 0)
        self.assertEqual(mcu.mission_state, "ready")
        # A new run id was allocated in memory but not sent.
        self.assertEqual(ctl.run_state.run_id, 1)

    def test_route_crc_error_response_and_commit_mismatch(self):
        class BadCommitMock(MockMCU):
            def _cmd_commit(self, frame, response_session):
                return __import__(
                    "tools.route_editor.protocol", fromlist=["build_err"]
                ).build_err(response_session, frame.request, "COMMIT", "ROUTE_CRC")

        mcu = BadCommitMock(auto_load_flash=False)
        ctl, _, transport = self.setup_ready(mcu=mcu)
        before = len(transport.tx_writes)
        with self.assertRaises(ControllerError) as ctx:
            ctl.execute_route(self.tmp_dir / "r.json", make_route())
        self.assertEqual(ctx.exception.code, "ROUTE_CRC")
        self.assertEqual(ctx.exception.stage, "COMMIT")
        frames = self.route_frames_from(transport, before)
        self.assertNotIn("EXECUTE", [f.verb for f in frames])

    def test_route_validation_failure_no_serial_and_no_file(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.setup_ready(mcu=mcu)
        before = len(transport.tx_writes)
        path = self.tmp_dir / "invalid.json"
        route = make_route()
        route.speed_mm_s = 999
        with self.assertRaises(ControllerError) as ctx:
            ctl.execute_route(path, route)
        self.assertEqual(ctx.exception.code, "RANGE")
        self.assertEqual(ctx.exception.stage, "VALIDATE")
        self.assertEqual(len(transport.tx_writes), before)
        self.assertFalse(path.exists())

    def test_execute_requires_calibrated(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(mcu)
        path = self.tmp_dir / "route.json"
        route = make_route()
        before = len(transport.tx_writes)
        with self.assertRaises(ControllerError) as ctx:
            ctl.execute_route(path, route)
        self.assertEqual(ctx.exception.code, "NOT_CALIBRATED")
        self.assertEqual(ctx.exception.stage, "EXECUTE")
        # Local save completed before calibration check, no BEGIN/POINT/COMMIT/EXECUTE.
        self.assertTrue(path.exists())
        new_verbs = [f.verb for f in self.route_frames_from(transport, before)]
        self.assertEqual(new_verbs, ["STATUS"])


if __name__ == "__main__":
    unittest.main()
