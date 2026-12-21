import json
from pathlib import Path
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import (  # noqa: F401
    PROJECT_ROOT,
    TempEnvMixin,
    make_calibration,
    make_hidden_app,
    make_app_cleanup,
    make_route,
)
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import (
    ZERO_SESSION,
    decode_frame,
    encode_frame,
)
from tools.route_editor.run_state import RunStateStore
from tools.route_editor.serial_client import SerialClient


class MockEndToEndTests(TempEnvMixin, unittest.TestCase):
    def load_default_cal(self, ctl):
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        ctl.load_calibration_file(cal_path)
        res = ctl.upload_calibration(save_flash=True)
        self.assertTrue(res.success, res)

    def test_ui_end_to_end_ack_loss_bad_crc_disconnect_reconnect_overlay(self):
        mcu = MockMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        # Calibration upload with one corrupted CRC response frame: client must
        # drop it, retry the identical request and still complete readback+CHECK.
        mcu.faults.corrupt_crc_responses = 1
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        self.assertTrue(app.load_calibration_from_path(cal_path))
        app.upload_loaded_calibration(save_flash=True, run_check=True)
        self.assertTrue(app.wait_idle(8))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        self.assertIsNotNone(mcu.flash)
        stats = app.controller.client.get_stats()
        self.assertGreaterEqual(stats["bad_crc"], 1)
        self.assertGreaterEqual(stats["retries"], 1)

        # Draw route through canvas clicks (world coordinates), add samples/dwell.
        canvas = app.edit_canvas
        canvas.auto_scale = False
        canvas.auto_origin = False
        canvas.scale_px_per_m = 100.0
        canvas.origin_x = 300.0
        canvas.origin_y = 300.0
        # click (250, -100) -> point1; click (50, -300) -> x? Choose simple L:
        # point1 world (0, 400) -> canvas (300, 260); point2 world (300, 400) -> (330, 260)
        canvas._on_click(type("E", (), {"x": 300, "y": 260})())
        canvas._on_click(type("E", (), {"x": 330, "y": 260})())
        app.root.update()
        self.assertEqual(len(app.route.waypoints), 3)
        app.toggle_waypoint_sample_widget(1, True)
        app.set_waypoint_dwell(1, 100)
        app.toggle_waypoint_sample_widget(2, True)
        route_path = self.tmp_dir / "e2e_route.json"
        self.assertTrue(app.save_route_to_path(route_path))
        self.assertTrue(route_path.exists())
        route_dict = json.loads(route_path.read_text(encoding="utf-8"))
        self.assertEqual(len(route_dict["waypoints"]), 3)
        # Inject bad frames into host RX path (overlong + bad CRC) before execute.
        transport = app.controller.client.transport
        mcu._outbox.extend(b"@1|" + b"Q" * 300 + b"|9|STATUS|0000\n")
        bad = encode_frame(ZERO_SESSION, 77, "STATUS", [])[:-5] + b"0000\n"
        mcu._outbox.extend(bad)
        # ACK lost 3 times for EXECUTE -> client retries identical frame and succeeds.
        mcu.faults.drop_response_verbs["EXECUTE"] = 3
        app.save_and_execute(route_path, skip_confirm=True)
        self.assertTrue(app.wait_idle(8))
        self.assertIsNone(app.last_error, app.last_error)
        outcome = app.controller.last_execution
        self.assertIsNotNone(outcome)
        self.assertTrue(outcome.accepted)
        self.assertFalse(outcome.via_status_fallback)
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        stats = app.controller.client.get_stats()
        self.assertGreaterEqual(stats["bad_crc"], 2)
        self.assertGreaterEqual(stats["overflow"], 1)
        self.assertGreaterEqual(stats["retries"], 4)
        # Verify identical EXECUTE frames were retransmitted.
        exec_frames = [
            f for f in self.tx_decoded(transport) if f.verb == "EXECUTE"
        ]
        self.assertEqual(len(exec_frames), 4)
        self.assertEqual(len({f.raw for f in exec_frames}), 1)
        self.assertEqual(app.status_top_var.get() if hasattr(app, "status_top_var") else app.state_top_var.get(), "状态: countdown")
        self.assertEqual(app.countdown_top_var.get(), "倒计时: 2000 ms")
        # Advance 500ms then disconnect during countdown; car continues on battery.
        mcu.advance(500)
        old_token = app.controller.session_token
        transport.disconnect()
        deadline = time.time() + 1.5
        while app.controller.connected and time.time() < deadline:
            app.root.update()
            time.sleep(0.01)
        self.assertFalse(app.controller.connected)
        self.assertEqual(app.controller.session_token, old_token)
        # Battery execution completes while unplugged.
        mcu.advance(30000)
        self.assertEqual(mcu.mission_state, "completed")
        # Inject RESULT_CHANGED on the reconnect result read; controller must
        # restart from SUMMARY and complete.
        mcu.faults.result_changed_on_next_result = 1
        app.connect_mock()
        self.assertTrue(app.wait_idle(8))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertTrue(app.controller.bound)
        self.assertEqual(app.controller.session_token, old_token)
        result = app.last_result
        self.assertIsNotNone(result)
        self.assertEqual(result.run_id, outcome.run_id)
        self.assertEqual(result.summary.state, "completed")
        self.assertGreaterEqual(len(result.samples), 2)
        self.assertGreater(len(result.trace), 5)
        self.assertTrue(
            any("RESULT_CHANGED" in e.message for e in app.controller.get_log_entries())
        )
        # Reconnect transport sent no new EXECUTE and no OPEN.
        new_transport = app.controller.client.transport
        reconnect_frames = self.tx_decoded(new_transport)
        self.assertNotIn("EXECUTE", [f.verb for f in reconnect_frames])
        self.assertNotIn("OPEN", [f.verb for f in reconnect_frames])
        self.assertEqual(reconnect_frames[0].verb, "STATUS")
        self.assertEqual(mcu.run_high_water, outcome.run_id)
        # Overlay on result + editor canvas and samples table populated.
        for c in (app.result_canvas, app.edit_canvas):
            types = [r["type"] for r in c.last_draw_records]
            self.assertIn("planned_route", types)
            self.assertIn("estimated_trace", types)
            self.assertIn("legend", types)
        self.assertEqual(app.summary_vars["state"].get(), "completed")
        self.assertEqual(
            len(app.samples_tree.get_children()), len(result.samples)
        )
        log_path = self.tmp_dir / "e2e.log"
        self.assertTrue(app.save_log_to_path(log_path))
        self.assertIn("RESULT_CHANGED", log_path.read_text(encoding="utf-8"))

    def test_protocol_dedup_conflict_stale_busy_route_preservation_and_busy_errors(self):
        mcu = MockMCU(auto_load_flash=False)
        transport = MockMcuTransport(mcu)
        counter = iter(range(1, 10000))
        client = SerialClient(
            transport, timeout=0.1, max_retries=1,
            request_id_provider=lambda: next(counter),
        )
        client.open()
        self.addCleanup(client.close)
        tok = "1234567890ABCDEF"
        r = client.exchange("STATUS", [], ZERO_SESSION)
        self.assertEqual(r.response.session, ZERO_SESSION)
        r = client.exchange("OPEN", [], tok)
        self.assertTrue(r.ok)
        # Bind calibration via controller-like action sequence using same client? Use mock direct state
        # by uploading through a temporary controller is unnecessary; test route transaction
        # before EXECUTE first.
        bad_begin = client.exchange("BEGIN", [1, 2, 100, 20000, "continue"], tok)
        self.assertTrue(bad_begin.err)
        self.assertEqual(bad_begin.error_code, "BAD_FRAME")
        route1 = make_route(waypoints=[(0, 0, False, 0), (0, 300, False, 0)])
        r = client.exchange("BEGIN", [1, 2, 100, 20000, "CONTINUE"], tok)
        self.assertTrue(r.ok)
        r = client.exchange("POINT", [1, 0, 0, 0, 0, 0], tok)
        self.assertTrue(r.ok)
        r = client.exchange("POINT", [1, 1, 0, 300, 0, 0], tok)
        self.assertTrue(r.ok)
        # Same point retransmit is okay; conflicting point rejected.
        r = client.exchange("POINT", [1, 1, 0, 300, 0, 0], tok)
        self.assertTrue(r.ok)
        r = client.exchange("POINT", [1, 1, 0, 350, 0, 0], tok)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "RANGE")
        # Commit with wrong CRC preserves previously committed route (none yet).
        r = client.exchange("COMMIT", [1, "0000"], tok)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "ROUTE_CRC")
        r = client.exchange("COMMIT", [1, route1.route_crc_field(1)], tok)
        self.assertTrue(r.ok)
        crc1 = route1.route_crc_field(1)
        self.assertEqual(r.response.fields, ("COMMIT", "1", "2", crc1))
        # New BEGIN route 2 fails at COMMIT leaving active route 1 intact.
        r = client.exchange("BEGIN", [2, 2, 100, 20000, "CONTINUE"], tok)
        self.assertTrue(r.ok)
        client.exchange("POINT", [2, 0, 0, 0, 0, 0], tok)
        client.exchange("POINT", [2, 1, 0, 500, 0, 0], tok)
        r = client.exchange("COMMIT", [2, "0000"], tok)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "ROUTE_CRC")
        self.assertEqual(mcu.active_route_id, 1)
        # Duplicate same request id returns cached exact response.
        dup_id = next(counter)
        a = client.exchange("BEGIN", [3, 2, 100, 20000, "CONTINUE"], tok, request_id=dup_id)
        b = client.exchange("BEGIN", [3, 2, 100, 20000, "CONTINUE"], tok, request_id=dup_id)
        self.assertTrue(a.ok and b.ok)
        self.assertEqual(a.response.raw, b.response.raw)
        # Same request id with different content returns REQUEST_CONFLICT.
        c = client.exchange("BEGIN", [4, 2, 100, 20000, "CONTINUE"], tok, request_id=dup_id)
        self.assertTrue(c.err)
        self.assertEqual(c.error_code, "REQUEST_CONFLICT")
        # Fill side-effect cache (>8 CALIBRATE requests) then retry old request -> STALE_REQUEST.
        for i in range(10):
            rr = client.exchange("CALIBRATE", ["GET", "STATUS"], tok)
            self.assertTrue(rr.ok, rr)
        old = client.exchange("BEGIN", [3, 2, 100, 20000, "CONTINUE"], tok, request_id=dup_id)
        self.assertTrue(old.err)
        self.assertEqual(old.error_code, "STALE_REQUEST")
        # Wrong/nonzero session rejected.
        bad_sess = client.exchange("STATUS", [], "FEDCBA9876543210")
        self.assertTrue(bad_sess.err)
        self.assertEqual(bad_sess.error_code, "BAD_SESSION")
        # Execute requires calibrated + ready route.
        r = client.exchange("EXECUTE", [1, 1], tok)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "NOT_CALIBRATED")
        # Inject raw corrupted host bytes then verify MCU resynchronizes.
        mcu.inject_host_bytes(b"@1|" + b"X" * 300 + b"|1|STATUS|0000\n")
        mcu.inject_host_bytes(
            encode_frame(tok, 88, "STATUS", [])[:-5] + b"0000\n"
        )
        self.assertGreaterEqual(mcu.rx_overflow, 1)
        self.assertGreaterEqual(mcu.rx_bad_frames, 1)
        r = client.exchange("STATUS", [], tok)
        self.assertTrue(r.ok)
        self.assertEqual(r.response.fields[1], "ready")

    def test_duplicate_execute_idempotent_deadline_and_stop_and_busy_route_ops(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(mcu, timeout=0.1, max_retries=2)
        self.load_default_cal(ctl)
        route = make_route(waypoints=[(0, 0, False, 0), (0, 500, False, 0)])
        outcome = ctl.execute_route(self.tmp_dir / "route.json", route)
        self.assertTrue(outcome.accepted)
        deadline = mcu.current_run.deadline_ms
        mcu.advance(500)
        # Duplicate EXECUTE with a new request keeps the same run_id/deadline.
        dup = ctl.client.exchange(
            "EXECUTE", [outcome.route_id, outcome.run_id], ctl.session_token
        )
        self.assertTrue(dup.ok)
        self.assertEqual(dup.response.fields, ("EXECUTE", str(outcome.route_id), str(outcome.run_id), "countdown", "1500"))
        self.assertEqual(mcu.current_run.deadline_ms, deadline)
        # BEGIN/POINT/COMMIT and calibration motion are BUSY while countdown/running.
        for verb, fields in [
            ("BEGIN", [9, 2, 100, 20000, "CONTINUE"]),
            ("POINT", [9, 0, 0, 0, 0, 0]),
            ("COMMIT", [9, "0000"]),
        ]:
            r = ctl.client.exchange(verb, fields, ctl.session_token)
            self.assertTrue(r.err)
            self.assertEqual(r.error_code, "BUSY")
        # Result while countdown is BUSY.
        r = ctl.client.exchange("RESULT", [outcome.run_id, "SUMMARY", 0, 1], ctl.session_token)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "BUSY")
        # STOP during countdown -> cancelled; repeated STOP same state.
        self.assertEqual(ctl.stop_run(outcome.run_id), "cancelled")
        self.assertEqual(ctl.stop_run(outcome.run_id), "cancelled")
        # After terminal, new COMMIT replaces result and old run_id is STALE_RUN.
        route2 = make_route(waypoints=[(0, 0, False, 0), (0, 200, False, 0)])
        outcome2 = ctl.execute_route(self.tmp_dir / "route2.json", route2, confirm_callback=lambda s: True)
        self.assertEqual(outcome2.route_id, 2)
        self.assertEqual(outcome2.run_id, 2)
        mcu.advance(20000)
        self.assertEqual(ctl.refresh_status().state, "completed")
        r = ctl.client.exchange("RESULT", [outcome.run_id, "SUMMARY", 0, 1], ctl.session_token)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "STALE_RUN")
        # Old route id rejected as STALE_ROUTE.
        r = ctl.client.exchange("EXECUTE", [1, 3], ctl.session_token)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "STALE_ROUTE")

    def test_event_telemetry_and_mcu_reset_behavior(self):
        mcu = MockMCU(auto_load_flash=False, telemetry=True)
        ctl, _, transport = self.make_controller(mcu, timeout=0.1, max_retries=2)
        self.load_default_cal(ctl)
        outcome = ctl.execute_route(
            self.tmp_dir / "route.json",
            make_route(waypoints=[(0, 0, False, 0), (0, 200, False, 0)]),
        )
        mcu.advance(500)
        ctl.refresh_status()
        time.sleep(0.05)
        events = list(ctl.events) + ctl.client.drain_events()
        self.assertTrue(any(f.is_event and f.action == "TELEM" for f in events))
        ctl.update_diagnostics() if hasattr(ctl, "update_diagnostics") else None
        diag = ctl.get_diagnostics()
        self.assertTrue(diag["events"])
        # MCU reset clears session, route, result, calibration RAM, and keeps
        # Flash; old token becomes invalid for commands.
        saved_flash = mcu.flash is not None
        mcu.auto_load_flash = False
        mcu.reset()
        self.assertIsNone(mcu.session_token)
        self.assertEqual(mcu.mission_state, "idle")
        self.assertEqual(mcu.active_route_id, 0)
        self.assertEqual(mcu.result, None)
        self.assertEqual(mcu.cal_calibrated, 0)
        self.assertEqual(mcu.cal_complete, False)
        self.assertEqual(mcu.flash is not None, saved_flash)
        r = ctl.client.exchange("STATUS", [], ctl.session_token)
        self.assertTrue(r.err)
        self.assertEqual(r.error_code, "BAD_SESSION")
        probe = ctl.client.exchange("STATUS", [], ZERO_SESSION)
        self.assertTrue(probe.ok)
        self.assertEqual(probe.response.session, ZERO_SESSION)
        self.assertEqual(probe.response.fields[1], "idle")


if __name__ == "__main__":
    unittest.main()
