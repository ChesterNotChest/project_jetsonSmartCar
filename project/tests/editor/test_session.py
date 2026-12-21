from pathlib import Path
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_route  # noqa: F401
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import FrameDecoder, ZERO_SESSION
from tools.route_editor.run_state import RunState, RunStateStore


class SessionTests(TempEnvMixin, unittest.TestCase):
    def test_new_power_generates_random_token_binds_open_and_persists(self):
        mcu = MockMCU(auto_load_flash=False)
        transport = MockMcuTransport(mcu)
        ctl, _, _ = self.make_controller(mcu, connect=False)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertTrue(ctl.bound)
        self.assertRegex(ctl.session_token, r"^[0-9A-F]{16}$")
        self.assertNotEqual(ctl.session_token, ZERO_SESSION)
        self.assertEqual(mcu.session_token, ctl.session_token)
        # Probe STATUS zero session consumes request 1 in the real MCU
        # high-water mark, so OPEN must continue at request 2 (never reuse 1).
        frames = self.tx_decoded(transport)
        verbs = [(f.verb, f.session, f.request) for f in frames]
        self.assertEqual(verbs[0], ("STATUS", ZERO_SESSION, 1))
        self.assertEqual(verbs[1][0], "OPEN")
        self.assertEqual(verbs[1][1], ctl.session_token)
        self.assertEqual(verbs[1][2], 2)
        self.assertGreater(verbs[1][2], verbs[0][2])
        self.assertEqual(ctl.run_state.session_token, ctl.session_token)
        stored = RunStateStore(self.tmp_dir / "state" / "last_run.json").load()
        self.assertEqual(stored.session_token, ctl.session_token)
        self.assertEqual(stored.request_counter, ctl.run_state.request_counter)
        self.assertGreaterEqual(stored.request_counter, 3)
        self.assertFalse(
            any("REQUEST_CONFLICT" in e.message for e in ctl.get_log_entries())
        )

    def test_same_token_reconnect_restores_session_and_request_counter(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl1, _, t1 = self.make_controller(mcu)
        # Force request counter to grow.
        ctl1.refresh_status()
        token = ctl1.session_token
        counter_before = ctl1.run_state.request_counter
        ctl1.disconnect()
        self.assertFalse(ctl1.connected)

        ctl2, _, _ = self.make_controller(mcu, connect=False)
        t2 = MockMcuTransport(mcu)
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl2.bound)
        self.assertEqual(ctl2.session_token, token)
        self.assertEqual(ctl2.run_state.session_token, token)
        frames = self.tx_decoded(t2)
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertGreaterEqual(frames[0].request, counter_before)
        self.assertGreaterEqual(ctl2.run_state.request_counter, counter_before + 1)
        # No OPEN was sent on same-session reconnect.
        self.assertNotIn("OPEN", [f.verb for f in frames])

    def test_empty_token_after_reset_clears_associations_and_rebinds_monotonically(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, t1 = self.make_controller(mcu)
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        ctl.upload_calibration(save_flash=False)
        route = make_route()
        path = self.tmp_dir / "r.json"
        outcome = ctl.execute_route(path, route)
        old_token = ctl.session_token
        old_counter = ctl.run_state.request_counter
        self.assertGreater(old_counter, 2)
        ctl.disconnect()
        mcu.reset()
        self.assertIsNone(mcu.session_token)
        self.assertEqual(ctl.run_state.route_id, 1)

        ctl2, _, _ = self.make_controller(mcu, connect=False)
        t2 = MockMcuTransport(mcu)
        # Reuse same state dir/store (controller defaults to env state dir).
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl2.bound)
        self.assertNotEqual(ctl2.session_token, old_token)
        self.assertEqual(ctl2.run_state.route_id, 0)
        self.assertEqual(ctl2.run_state.run_id, 0)
        self.assertEqual(status.state, "idle")
        # Old result association cleared; result lookup gives NO_RESULT.
        with self.assertRaises(ControllerError) as ctx:
            ctl2.fetch_results(auto_status=False)
        self.assertEqual(ctx.exception.code, "NO_RESULT")
        frames = self.tx_decoded(t2)
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertEqual(frames[0].session, ZERO_SESSION)
        self.assertEqual(frames[0].request, old_counter)
        open_frame = [f for f in frames if f.verb == "OPEN"][0]
        self.assertGreater(open_frame.request, frames[0].request)
        self.assertEqual(open_frame.request, old_counter + 1)
        self.assertEqual(open_frame.session, ctl2.session_token)
        self.assertEqual(ctl2.run_state.session_token, ctl2.session_token)
        stored2 = RunStateStore(self.tmp_dir / "state" / "last_run.json").load()
        self.assertGreaterEqual(stored2.request_counter, open_frame.request + 1)
        self.assertTrue(
            any("复位" in entry.message for entry in ctl2.get_log_entries())
        )

    def test_persisted_high_counter_with_fresh_mcu_uses_next_request_for_open(self):
        mcu = MockMCU(auto_load_flash=False)
        state_path = self.tmp_dir / "state" / "last_run.json"
        store = RunStateStore(state_path)
        store.save(
            RunState(
                session_token=ZERO_SESSION,
                request_counter=500,
                route_id=9,
                run_id=8,
            )
        )
        ctl = EditorController(
            state_store=RunStateStore(state_path),
            timeout=0.2,
            max_retries=2,
            auto_load_flash_on_connect=False,
        )
        transport = MockMcuTransport(mcu)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertTrue(ctl.bound)
        self.assertNotEqual(status.session_token, ZERO_SESSION)
        frames = self.tx_decoded(transport)
        self.assertEqual(
            (frames[0].verb, frames[0].session, frames[0].request),
            ("STATUS", ZERO_SESSION, 500),
        )
        self.assertEqual(frames[1].verb, "OPEN")
        self.assertEqual(frames[1].session, ctl.session_token)
        self.assertEqual(frames[1].request, 501)
        self.assertGreater(frames[1].request, frames[0].request)
        self.assertEqual(ctl.run_state.route_id, 0)
        self.assertEqual(ctl.run_state.run_id, 0)
        stored = store.load()
        self.assertEqual(stored.session_token, ctl.session_token)
        self.assertGreaterEqual(stored.request_counter, 502)
        self.assertFalse(
            any("REQUEST_CONFLICT" in e.message for e in ctl.get_log_entries())
        )

    def test_mock_rejects_reused_probe_request_id_and_stale_open(self):
        from tools.route_editor.serial_client import SerialClient

        mcu = MockMCU(auto_load_flash=False)
        transport = MockMcuTransport(mcu)
        client = SerialClient(
            transport, timeout=0.2, max_retries=0,
            request_id_provider=iter(range(1, 100)).__next__,
        )
        client.open()
        self.addCleanup(client.close)
        token = "1122334455667788"
        probe = client.exchange("STATUS", [], ZERO_SESSION, expected_session=None)
        self.assertTrue(probe.ok)
        self.assertEqual(probe.response.session, ZERO_SESSION)
        # Reusing the probe request id (1) for OPEN must conflict like real C.
        bad = client.exchange("OPEN", [], token, expected_session=token, request_id=1)
        self.assertTrue(bad.err)
        self.assertEqual(bad.error_code, "REQUEST_CONFLICT")
        self.assertIsNone(mcu.session_token)
        # Strictly newer id binds normally.
        good = client.exchange("OPEN", [], token, expected_session=token, request_id=2)
        self.assertTrue(good.ok)
        self.assertEqual(mcu.session_token, token)
        client.close()

        # A stale request id below the high-water mark for OPEN is rejected.
        mcu2 = MockMCU(auto_load_flash=False)
        t2 = MockMcuTransport(mcu2)
        c2 = SerialClient(t2, timeout=0.2, max_retries=0)
        c2.open()
        self.addCleanup(c2.close)
        p2 = c2.exchange(
            "STATUS", [], ZERO_SESSION, expected_session=None, request_id=5
        )
        self.assertTrue(p2.ok)
        stale = c2.exchange(
            "OPEN", [], token, expected_session=token, request_id=3
        )
        self.assertTrue(stale.err)
        self.assertEqual(stale.error_code, "STALE_REQUEST")
        self.assertIsNone(mcu2.session_token)

    def test_nonzero_other_token_reports_session_busy_and_preserves_state(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl_a, _, _ = self.make_controller(mcu)
        token_a = ctl_a.session_token
        ctl_a.disconnect()
        # Fresh state dir for controller B (simulate another client).
        state_b = self.tmp_dir / "state_b"
        state_b.mkdir()
        ctl_b = EditorController(
            state_store=RunStateStore(state_b / "last_run.json"),
            timeout=0.2,
            max_retries=2,
        )
        transport_b = MockMcuTransport(mcu)
        status = ctl_b.connect_transport(transport_b, port_label="MOCK")
        self.assertFalse(ctl_b.bound)
        self.assertEqual(ctl_b.occupied_token, token_a)
        self.assertEqual(status.session_token, token_a)
        self.assertEqual(ctl_b.run_state.session_token, ZERO_SESSION)
        self.assertTrue(
            any("SESSION_BUSY" in e.message for e in ctl_b.get_log_entries())
        )
        self.assertNotIn("OPEN", [f.verb for f in self.tx_decoded(transport_b)])
        with self.assertRaises(ControllerError) as ctx:
            ctl_b.execute_route(self.tmp_dir / "x.json", make_route())
        # Local save happened before connection check as designed, but no serial route frames.
        self.assertIn(ctx.exception.code, ("SESSION_BUSY", "BAD_SESSION"))
        self.assertEqual([f.verb for f in self.tx_decoded(transport_b)], ["STATUS"])

    def test_saved_different_token_is_not_overwritten(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl_a, _, _ = self.make_controller(mcu)
        token_a = ctl_a.session_token
        ctl_a.disconnect()
        # Controller with a saved token of another value.
        state_dir = self.tmp_dir / "state"
        store = RunStateStore(state_dir / "last_run.json")
        saved = RunState(session_token="1111222233334444", request_counter=8)
        store.save(saved)
        transport = MockMcuTransport(mcu)
        ctl = EditorController(state_store=store, timeout=0.2, max_retries=2)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertFalse(ctl.bound)
        self.assertEqual(ctl.occupied_token, token_a)
        self.assertEqual(ctl.run_state.session_token, "1111222233334444")
        frames = self.tx_decoded(transport)
        self.assertEqual([f.verb for f in frames], ["STATUS"])

    def test_open_retry_is_idempotent_and_accepts_lost_ack(self):
        mcu = MockMCU(auto_load_flash=False)
        # Drop the first OPEN response (same frame retry gets cached response).
        mcu.faults.drop_response_verbs["OPEN"] = 1
        ctl, _, transport = self.make_controller(mcu)
        self.assertTrue(ctl.bound)
        frames = self.tx_decoded(transport)
        opens = [f for f in frames if f.verb == "OPEN"]
        self.assertEqual(len(opens), 2)
        self.assertEqual(opens[0].raw, opens[1].raw)
        self.assertEqual(opens[0].request, opens[1].request)
        self.assertEqual(mcu.session_token, ctl.session_token)
        # status request following OPEN has a newer request id
        statuses = [f for f in frames if f.verb == "STATUS"]
        self.assertGreater(statuses[-1].request, opens[0].request)

    def test_disconnect_detection_leaves_state_and_allows_reconnect(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(mcu)
        token = ctl.session_token
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        self.assertFalse(ctl.connected)
        self.assertIsNotNone(ctl.disconnect_reason)
        self.assertEqual(ctl.run_state.session_token, token)
        # Reattach a fresh transport; same-session reconnect.
        t2 = MockMcuTransport(mcu)
        ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.bound)
        self.assertEqual(ctl.session_token, token)
        frames = self.tx_decoded(t2)
        self.assertEqual(frames[0].verb, "STATUS")
        self.assertNotIn("OPEN", [f.verb for f in frames])


if __name__ == "__main__":
    unittest.main()
