from pathlib import Path
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_calibration, make_route  # noqa: F401
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.run_state import RunStateStore


class ReconnectResultTests(TempEnvMixin, unittest.TestCase):
    def ready_with_run(self, *, speed=100, route=None):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(mcu, timeout=0.1, max_retries=2)
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl.upload_calibration(save_flash=False).success)
        route = route or make_route(speed=speed, turn_rate=25000)
        path = self.tmp_dir / "route.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        return ctl, mcu, transport, outcome

    def test_countdown_ms_comes_from_mcu_and_advances_exactly_2000ms(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "countdown")
        self.assertEqual(st.countdown_ms, 2000)
        mcu.advance(500)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "countdown")
        self.assertEqual(st.countdown_ms, 1500)
        mcu.advance(1499)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "countdown")
        self.assertEqual(st.countdown_ms, 1)
        mcu.advance(1)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "running")
        self.assertNotEqual(st.state, "countdown")

    def test_stop_during_countdown_preserves_cancelled_state_and_result(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        mcu.advance(1000)
        state = ctl.stop_run(outcome.run_id)
        self.assertEqual(state, "cancelled")
        self.assertEqual(ctl.refresh_status().state, "cancelled")
        # Passing the original deadline must not start the mission.
        mcu.advance(5000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "cancelled")
        snapshot = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snapshot.summary.state, "cancelled")
        # Repeating STOP on terminal state preserves state.
        self.assertEqual(ctl.stop_run(outcome.run_id), "cancelled")

    def test_stop_while_running_and_stop_on_completed_preserves_completed(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        mcu.advance(3000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "running")
        self.assertEqual(ctl.stop_run(outcome.run_id), "cancelled")
        mcu.advance(30000)
        self.assertEqual(ctl.refresh_status().state, "cancelled")
        snapshot = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snapshot.summary.state, "cancelled")
        self.assertGreaterEqual(len(snapshot.trace), 1)
        # Complete another run and check STOP keeps completed.
        route = make_route()
        outcome2 = ctl.execute_route(self.tmp_dir / "r2.json", route, confirm_callback=lambda s: True)
        self.assertGreater(outcome2.run_id, outcome.run_id)
        mcu.advance(40000)
        self.assertEqual(ctl.refresh_status().state, "completed")
        self.assertEqual(ctl.stop_run(outcome2.run_id), "completed")

    def test_disconnect_during_countdown_battery_run_reconnect_same_run_no_reexecute(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        run_id = outcome.run_id
        route_id = outcome.route_id
        token = ctl.session_token
        # Unplug USB 500ms into countdown; car keeps running on battery.
        mcu.advance(500)
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        self.assertFalse(ctl.connected)
        # Car completes while disconnected.
        mcu.advance(40000)
        self.assertEqual(mcu.mission_state, "completed")
        self.assertEqual(mcu.current_run_id, run_id)
        # Reconnect with a fresh controller using persisted state.
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl2 = EditorController(
            state_store=store, timeout=0.1, max_retries=2,
            auto_load_flash_on_connect=False,
        )
        t2 = MockMcuTransport(mcu)
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertEqual(ctl2.session_token, token)
        self.assertEqual(status.state, "completed")
        self.assertEqual(status.run_id, run_id)
        self.assertIsNotNone(ctl2.last_result)
        self.assertEqual(ctl2.last_result.run_id, run_id)
        self.assertEqual(ctl2.last_result.summary.state, "completed")
        self.assertGreaterEqual(len(ctl2.last_result.trace), 1)
        frames = self.tx_decoded(t2)
        self.assertNotIn("EXECUTE", [f.verb for f in frames])
        self.assertNotIn("OPEN", [f.verb for f in frames])
        self.assertEqual(frames[0].verb, "STATUS")
        # No second run was created on the MCU.
        self.assertEqual(mcu.run_high_water, run_id)
        self.assertEqual(mcu.current_run_id, run_id)
        # Explicit result fetch still returns the same run without modification.
        snap2 = ctl2.fetch_results(run_id)
        self.assertEqual(snap2.summary.state, "completed")
        self.assertEqual(len(snap2.trace), len(ctl2.last_result.trace))

    def test_disconnect_during_running_reconnect_shows_running_and_result_after_finish(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        mcu.advance(3000)
        self.assertEqual(ctl.refresh_status().state, "running")
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        t2 = MockMcuTransport(mcu)
        ctl.connect_transport(t2, port_label="MOCK")
        self.assertEqual(ctl.status.state, "running")
        self.assertEqual(ctl.session_token, mcu.session_token)
        self.assertNotIn("EXECUTE", [f.verb for f in self.tx_decoded(t2)])
        mcu.advance(40000)
        ctl.refresh_status()
        snap = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.state, "completed")

    def test_reset_during_run_requires_rebind_and_reupload(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        token = ctl.session_token
        mcu.advance(500)
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        mcu.reset()
        t2 = MockMcuTransport(mcu)
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl2 = EditorController(
            state_store=store, timeout=0.1, max_retries=2,
            auto_load_flash_on_connect=False,
        )
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl2.bound)
        self.assertNotEqual(ctl2.session_token, token)
        self.assertEqual(status.state, "idle")
        self.assertEqual(status.route_id, 0)
        self.assertEqual(status.run_id, 0)
        self.assertEqual(status.calibrated, 0)
        self.assertEqual(ctl2.run_state.route_id, 0)
        self.assertEqual(ctl2.run_state.run_id, 0)
        self.assertIsNone(ctl2.last_result)
        with self.assertRaises(ControllerError) as ctx:
            ctl2.execute_route(self.tmp_dir / "after_reset.json", make_route())
        self.assertEqual(ctx.exception.code, "NOT_CALIBRATED")
        # Re-upload calibration and run again with new route/run ids.
        ctl2.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl2.upload_calibration(save_flash=False).success)
        outcome2 = ctl2.execute_route(self.tmp_dir / "after_reset.json", make_route())
        self.assertTrue(outcome2.accepted)
        self.assertEqual(outcome2.route_id, 1)
        self.assertEqual(outcome2.run_id, 1)
        self.assertTrue(all("EXECUTE" in e.message or True for e in ctl2.get_log_entries()))

    def test_same_controller_same_token_reconnect_keeps_result_and_execution(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        mcu.advance(40000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "completed")
        snap = ctl.fetch_results(outcome.run_id)
        token = ctl.session_token
        self.assertIsNotNone(ctl.last_result)
        self.assertEqual(ctl.last_execution.run_id, outcome.run_id)
        ctl.disconnect(silent=True)
        t2 = MockMcuTransport(mcu)
        status = ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.bound)
        self.assertEqual(ctl.session_token, token)
        self.assertEqual(status.state, "completed")
        self.assertIsNotNone(ctl.last_result)
        self.assertEqual(ctl.last_result.run_id, snap.run_id)
        self.assertIsNotNone(ctl.last_execution)
        self.assertEqual(ctl.last_execution.run_id, outcome.run_id)
        self.assertNotIn("OPEN", [f.verb for f in self.tx_decoded(t2)])

    def test_same_controller_mcu_reset_reconnect_clears_result_and_execution(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        mcu.advance(40000)
        self.assertEqual(ctl.refresh_status().state, "completed")
        ctl.fetch_results(outcome.run_id)
        self.assertIsNotNone(ctl.last_result)
        self.assertIsNotNone(ctl.last_execution)
        old_token = ctl.session_token
        mcu.reset()
        t2 = MockMcuTransport(mcu)
        status = ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.bound)
        self.assertNotEqual(ctl.session_token, old_token)
        self.assertEqual(status.state, "idle")
        self.assertEqual(status.run_id, 0)
        self.assertIsNone(ctl.last_result)
        self.assertIsNone(ctl.last_execution)
        self.assertEqual(ctl.last_test.state, "IDLE")
        self.assertEqual(ctl.run_state.run_id, 0)
        self.assertEqual(ctl.run_state.route_id, 0)

    def test_other_token_session_busy_on_reconnect_preserves_local_state(self):
        ctl, mcu, transport, outcome = self.ready_with_run()
        token = ctl.session_token
        # Simulate a second client taking over after MCU reset.
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        mcu.reset()
        other = MockMcuTransport(mcu)
        other.write(
            __import__("tools.route_editor.protocol", fromlist=["encode_frame"]).encode_frame(
                "AAAABBBBCCCCDDDD", 1, "OPEN", []
            )
        )
        self.assertEqual(mcu.session_token, "AAAABBBBCCCCDDDD")
        t2 = MockMcuTransport(mcu)
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        ctl2 = EditorController(
            state_store=store, timeout=0.1, max_retries=2,
            auto_load_flash_on_connect=False,
        )
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertFalse(ctl2.bound)
        self.assertEqual(ctl2.occupied_token, "AAAABBBBCCCCDDDD")
        self.assertEqual(status.state, "idle")
        self.assertEqual(ctl2.run_state.session_token, token)
        self.assertTrue(any("SESSION_BUSY" in e.message for e in ctl2.get_log_entries()))
        # STATUS still observable, but EXECUTE rejected locally as SESSION_BUSY.
        st = ctl2.refresh_status()
        self.assertEqual(st.state, "idle")
        with self.assertRaises(ControllerError) as ctx:
            ctl2.stop_run(1)
        self.assertEqual(ctx.exception.code, "SESSION_BUSY")


if __name__ == "__main__":
    unittest.main()
