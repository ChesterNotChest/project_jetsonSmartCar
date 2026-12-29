import json
from pathlib import Path
import sys
import time
import tkinter as tk
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_app_cleanup, make_calibration, make_hidden_app, make_route  # noqa: F401
from tools.route_editor import app as app_module
from tools.route_editor.app import RouteEditorApp
from tools.route_editor.controller import EditorController, StatusInfo
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import decode_frame
from tools.route_editor.route_model import Route, Waypoint
from tools.route_editor.run_state import RunStateStore


class SlowExecuteTransport(MockMcuTransport):
    def write(self, data: bytes):
        try:
            frame = decode_frame(data)
        except Exception:
            frame = None
        if frame is not None and frame.verb == "EXECUTE":
            time.sleep(0.35)
        return super().write(data)


class AppFlowTests(TempEnvMixin, unittest.TestCase):
    def make_app(self, mcu=None, *, auto_confirm=True, initial_route=None):
        mcu = mcu or MockMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu, auto_confirm=auto_confirm, initial_route=initial_route)
        self.addCleanup(make_app_cleanup(app, root))
        return app, mcu

    def connect_app(self, app):
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error)

    def upload_default_cal(self, app):
        cal_path = self.tmp_dir / "calibration.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        self.assertTrue(app.load_calibration_from_path(cal_path))
        app.upload_loaded_calibration(save_flash=False, run_check=True)
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)

    def connected_app(self):
        app, mcu = self.make_app()
        self.connect_app(app)
        self.upload_default_cal(app)
        return app, mcu

    # ------------------------------------------------------------------
    def test_fault_button_recovers_without_upload_or_motion(self):
        app, mcu = self.connected_app()
        mcu.mission_state = "fault"
        mcu.mission_fault = "WHEEL_NO_COUNT"
        mcu.cal_calibrated = 0
        app.controller.refresh_status()
        self.assertTrue(app.wait_idle(5))
        self.assertEqual(app.btn_save_execute.cget("text"), "清故障并检查")
        transport = app.controller.client.transport
        start = len(self.tx_decoded(transport))
        app.btn_save_execute.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.btn_save_execute.cget("text"), "保存并执行")
        self.assertEqual(app.controller.status.calibrated, 1)
        self.assertEqual(app.controller.status.fault, "NONE")
        frames = self.tx_decoded(transport)[start:]
        self.assertEqual([f.fields[0] for f in frames if f.verb == "CALIBRATE"],
                         ["CLEAR_FAULT", "CHECK", "GET"])
        self.assertEqual({f.verb for f in frames}, {"CALIBRATE", "STATUS"})

    def test_quarter_turn_buttons_are_independent_of_route_and_flash(self):
        app, mcu = self.connected_app()
        transport = app.controller.client.transport
        original = app.route.copy()
        for button, angle, label in ((app.btn_turn_left, 90000, "左转"), (app.btn_turn_right, -90000, "右转")):
            start = len(self.tx_decoded(transport))
            button.invoke()
            self.assertTrue(app.wait_idle(5))
            self.assertEqual(mcu.test.angle_target_mdeg, angle)
            self.assertTrue(app.btn_save_execute.instate(["disabled"]))
            self.assertTrue(app.btn_turn_right.instate(["disabled"]))
            self.assertTrue(app.btn_stop_turn.instate(["!disabled"]))
            mcu.advance(2250)
            app.on_read_test_clicked()
            self.assertTrue(app.wait_idle(5))
            self.assertIn(label + "45.0°", app.turn_result_var.get())
            mcu.advance(2250)
            app.on_read_test_clicked()
            self.assertTrue(app.wait_idle(5))
            self.assertIn(label + "90.0°", app.turn_result_var.get())
            self.assertTrue(app.btn_save_execute.instate(["!disabled"]))
            frames = self.tx_decoded(transport)[start:]
            self.assertEqual([f.fields for f in frames if f.fields[0] != "GET"],
                             [("TURN_ANGLE", str(angle), "20000")])
            self.assertTrue(all(f.verb == "CALIBRATE" for f in frames))
            log = app.controller.session_log_path.read_text(encoding="utf8")
            result = json.loads(log.rsplit("TEST_RESULT ", 1)[1].splitlines()[0])
            self.assertEqual(result["target_deg"], angle / 1000)
            self.assertEqual(result["samples"][-1][1], angle)
            self.assertIn(2250, [row[0] for row in result["samples"]])
        self.assertIsNone(mcu.flash)
        self.assertEqual(app.route, original)

    def test_trial_track_preserves_scales_and_saves_only_on_request(self):
        app, mcu = self.connected_app()
        transport = app.controller.client.transport
        before = dict(mcu.cal["turn"])
        start = len(self.tx_decoded(transport))
        self.assertEqual(app.track_trial_var.get(), "680")
        app.btn_trial_track.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(mcu.cal["turn"], dict(before, effective_track_mm=680))
        self.assertEqual(app._build_safe_default_calibration().turn["effective_track_mm"], 680)
        self.assertIn("680", app.track_current_var.get())
        self.assertIsNone(mcu.flash)
        frames = self.tx_decoded(transport)[start:]
        self.assertEqual([f.fields[0] for f in frames if f.verb == "CALIBRATE"],
                         ["GET", "SET_TURN", "GET", "CHECK", "GET"])
        app.btn_save_flash.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNotNone(mcu.flash)
        self.assertEqual(mcu.flash["cal"]["turn"]["effective_track_mm"], 680)
        app.track_trial_var.set("490")
        app.btn_trial_track.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertEqual(mcu.cal["turn"]["effective_track_mm"], 490)
        app.btn_load_flash.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertIn("680", app.track_current_var.get())
        self.assertEqual(mcu.cal["turn"]["effective_track_mm"], 680)

    def test_measured_degrees_update_only_once_per_turn(self):
        app, mcu = self.connected_app()
        for button, measured, target in ((app.btn_turn_left, "37.5", 480), (app.btn_turn_right, "96", 450)):
            button.invoke()
            self.assertTrue(app.wait_idle(5))
            mcu.advance(4600)
            app.on_read_test_clicked()
            self.assertTrue(app.wait_idle(5))
            self.assertTrue(app.btn_correct_turn.instate(["!disabled"]))
            app.turn_measured_deg.set(measured)
            app.btn_correct_turn.invoke()
            self.assertTrue(app.wait_idle(5))
            self.assertIsNone(app.last_error, app.last_error)
            self.assertEqual(mcu.cal["turn"]["effective_track_mm"], target)
            self.assertTrue(app.btn_correct_turn.instate(["disabled"]))
            self.assertIsNone(mcu.flash)

    def test_quarter_turn_stop_and_fault(self):
        app, mcu = self.connected_app()
        app.btn_turn_left.invoke()
        self.assertTrue(app.wait_idle(5))
        mcu.advance(1000)
        app.btn_stop_turn.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertEqual(mcu.test.state, "ABORTED")
        self.assertIn("已停止", app.turn_result_var.get())
        mcu.mission_state = "fault"
        mcu.mission_fault = "ENDPOINT_MISS"
        app.controller.refresh_status()
        self.assertTrue(app.wait_idle(5))
        self.assertTrue(app.btn_turn_left.instate(["disabled"]))
        self.assertTrue(app.btn_turn_right.instate(["disabled"]))
        app.btn_save_execute.invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertTrue(app.btn_turn_left.instate(["!disabled"]))

    def test_usb_resume_keeps_route_and_honors_manual_disconnect(self):
        app, mcu = self.connected_app()
        app.route = make_route()
        original = app.route.to_dict()
        port = {"device": "COM9", "description": "mock USB", "hwid": "board"}
        app._com_ports = [port]
        with mock.patch.object(app.controller, "connect_port", side_effect=lambda _: app.controller.connect_mock(mcu)) as connect:
            app.connect_port("COM9")
            self.assertTrue(app.wait_idle(5))
            app.controller._on_client_disconnect("removed")
            self.assertTrue(app.wait_idle(5))
            with mock.patch.object(app_module, "list_com_ports", return_value=[dict(port, hwid="other")]):
                app._resume_usb()
                self.assertEqual(connect.call_count, 1)
            with mock.patch.object(app_module, "list_com_ports", return_value=[port]):
                app._resume_usb()
                self.assertTrue(app.wait_idle(5))
                self.assertTrue(app.controller.bound)
                self.assertEqual(connect.call_count, 2)
                self.assertEqual(app.route.to_dict(), original)
                self.assertFalse(any(f.verb in ("EXECUTE", "BEGIN") for f in self.tx_decoded(app.controller.client.transport)))
                app.disconnect_serial()
                app._resume_usb()
                self.assertTrue(app.wait_idle(5))
                self.assertEqual(connect.call_count, 2)

    def test_canvas_click_adds_point_with_rounding_and_rejects_invalid(self):
        app, _ = self.make_app()
        canvas = app.edit_canvas
        canvas.auto_scale = False
        canvas.auto_origin = False
        canvas.scale_px_per_m = 100.0
        canvas.origin_x = 300.0
        canvas.origin_y = 300.0
        canvas.redraw()
        # Click pixel (325, 310) => world (250, -100) mm exactly.
        click_event = type("ClickEvent", (), {"x": 325, "y": 310})()
        canvas._on_click(click_event)
        app.root.update()
        self.assertEqual(len(app.route.waypoints), 2)
        self.assertEqual((app.route.waypoints[1].x_mm, app.route.waypoints[1].y_mm), (250, -100))
        self.assertEqual(len(app.waypoint_sample_vars), 2)
        self.assertTrue(any(r["type"] == "waypoint" and r["index"] == 1 for r in canvas.last_draw_records))
        # Reject out-of-range.
        self.assertFalse(app.add_waypoint_at_mm(2500, 0))
        self.assertEqual(len(app.route.waypoints), 2)
        self.assertIn("RANGE", app.last_error or "")
        # Reject short segment (<50 mm).
        self.assertFalse(app.add_waypoint_at_mm(250, -130))
        self.assertEqual(len(app.route.waypoints), 2)
        self.assertIn("SEGMENT_TOO_SHORT", app.last_error or "")
        # Add points up to the 32 point limit.
        app.new_route()
        for i in range(1, 32):
            self.assertTrue(app.add_waypoint_at_mm(0, i * 60), i)
        self.assertEqual(len(app.route.waypoints), 32)
        self.assertFalse(app.add_waypoint_at_mm(100, 1900))
        self.assertEqual(len(app.route.waypoints), 32)
        self.assertIn("POINT_COUNT", app.last_error or "")

    def test_sample_toggle_dwell_and_parameters_validation_preserve_model(self):
        app, _ = self.make_app()
        app.add_waypoint_at_mm(0, 500)
        app.add_waypoint_at_mm(500, 500)
        # Start point sample checkbox exists and toggles model/canvas.
        start_row = app.waypoint_row_widgets[0]
        self.assertIn("check", start_row)
        start_row["check"].invoke()
        app.root.update()
        self.assertTrue(app.route.waypoints[0].sample)
        self.assertTrue(app.waypoint_sample_vars[0].get())
        self.assertTrue(
            any(
                r["type"] == "sample_waypoint" and r["index"] == 0
                for r in app.edit_canvas.last_draw_records
            )
        )
        self.assertTrue(app.toggle_waypoint_sample_widget(0, False))
        self.assertFalse(app.route.waypoints[0].sample)
        self.assertFalse(
            any(
                r["type"] == "sample_waypoint" and r["index"] == 0
                for r in app.edit_canvas.last_draw_records
            )
        )
        self.assertTrue(app.toggle_waypoint_sample_widget(1, True))
        self.assertTrue(app.route.waypoints[1].sample)
        self.assertTrue(
            any(
                r["type"] == "sample_waypoint" and r["index"] == 1
                for r in app.edit_canvas.last_draw_records
            )
        )
        # Dwell validation rejects negative / >10000 and preserves old value.
        old_var = app.waypoint_dwell_vars[1].get()
        self.assertFalse(app.set_waypoint_dwell(1, "-1"))
        self.assertEqual(app.route.waypoints[1].dwell_ms, 0)
        self.assertEqual(app.waypoint_dwell_vars[1].get(), old_var)
        self.assertIn("RANGE", app.last_error or "")
        self.assertFalse(app.set_waypoint_dwell(1, "10001"))
        self.assertEqual(app.route.waypoints[1].dwell_ms, 0)
        self.assertFalse(app.set_waypoint_dwell(1, "abc"))
        self.assertIn("TYPE", app.last_error or "")
        self.assertTrue(app.set_waypoint_dwell(1, "1000"))
        self.assertEqual(app.route.waypoints[1].dwell_ms, 1000)
        self.assertEqual(app.waypoint_dwell_vars[1].get(), "1000")
        # Route parameters: invalid values reverted, valid update model/summary.
        app.speed_var.set("999")
        self.assertFalse(app.apply_route_speed())
        self.assertEqual(app.route.speed_mm_s, 150)
        self.assertEqual(app.speed_var.get(), "150")
        app.speed_var.set("abc")
        self.assertFalse(app.apply_route_speed())
        self.assertEqual(app.route.speed_mm_s, 150)
        self.assertEqual(app.speed_var.get(), "150")
        self.assertTrue(app.set_route_parameter("speed_mm_s", 120))
        self.assertEqual(app.route.speed_mm_s, 120)
        app.turn_rate_var.set("4000")
        self.assertFalse(app.apply_route_turn_rate())
        self.assertEqual(app.route.turn_rate_mdeg_s, 30000)
        self.assertTrue(app.set_route_parameter("turn_rate_mdeg_s", 25000))
        app.name_var.set("   ")
        self.assertFalse(app.apply_route_name())
        self.assertEqual(app.route.name, "route")
        self.assertTrue(app.set_route_parameter("name", "测试路线"))
        self.assertEqual(app.route.name, "测试路线")
        # Upper-case policy rejected locally; lowercase stop accepted and encoded.
        app.policy_var.set("STOP")
        self.assertFalse(app.apply_route_policy())
        self.assertEqual(app.route.sample_failure_policy, "continue")
        self.assertEqual(app.policy_var.get(), "continue")
        self.assertTrue(app.set_route_parameter("sample_failure_policy", "stop"))
        self.assertEqual(app.route.policy_protocol(), "STOP")
        self.assertEqual(app.route.policy_byte(), 1)
        summary = app.route_summary_var.get()
        self.assertIn("stop", summary)
        self.assertIn("BEGIN=STOP", summary)
        self.assertIn("route_crc字节=1", summary)
        self.assertIn("采样索引 [1]", summary)

    def test_route_json_save_load_roundtrip_and_error_preserves_route(self):
        app, _ = self.connected_app()
        app.add_waypoint_at_mm(0, 800)
        app.add_waypoint_at_mm(800, 800)
        app.toggle_waypoint_sample_widget(1, True)
        app.set_waypoint_dwell(1, 1000)
        app.set_route_parameter("sample_failure_policy", "stop")
        path = self.tmp_dir / "route_roundtrip.json"
        tx_before = len(app.controller.client.transport.tx_writes)
        self.assertTrue(app.save_route_to_path(path))
        # Saving a route alone must not send any serial frame.
        self.assertEqual(len(app.controller.client.transport.tx_writes), tx_before)
        data = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(data["sample_failure_policy"], "stop")
        self.assertTrue(all(isinstance(wp[k], int) for wp in data["waypoints"] for k in ("x_mm", "y_mm", "dwell_ms")))
        self.assertEqual(data["waypoints"][1]["sample"], True)
        self.assertEqual(data["waypoints"][1]["dwell_ms"], 1000)
        self.assertNotIn("route_id", data)
        self.assertNotIn("route_crc", data)
        expected_dict = app.route.to_dict()

        app.new_route()
        self.assertEqual(len(app.route.waypoints), 1)
        self.assertTrue(app.load_route_from_path(path))
        self.assertEqual(app.route.to_dict(), expected_dict)
        self.assertEqual(app.policy_var.get(), "stop")
        self.assertEqual(len(app.waypoint_sample_vars), 3)

        for filename, content, code in [
            ("bad_version.json", json.dumps({**expected_dict, "format_version": 2}), "BAD_VERSION"),
            ("bad_heading.json", json.dumps({**expected_dict, "start_heading_mdeg": 1}), "INVALID_HEADING"),
            ("bad_json.json", "{broken", "BAD_JSON"),
        ]:
            bad = self.tmp_dir / filename
            bad.write_text(content, encoding="utf-8")
            self.assertFalse(app.load_route_from_path(bad))
            self.assertIn(code, app.last_error or "")
            self.assertEqual(app.route.to_dict(), expected_dict)

    def test_save_failure_blocks_upload_in_ui_and_preserves_old_file(self):
        app, mcu = self.connected_app()
        app.add_waypoint_at_mm(0, 300)
        app.add_waypoint_at_mm(300, 300)
        good = self.tmp_dir / "route.json"
        self.assertTrue(app.save_route_to_path(good))
        original = good.read_bytes()
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        bad_path = self.tmp_dir / "missing" / "route.json"
        app.save_and_execute(bad_path, skip_confirm=True)
        self.assertTrue(app.wait_idle(5))
        self.assertIn("SAVE_FAILED", app.last_error or "")
        self.assertEqual(len(transport.tx_writes), before)
        self.assertEqual(good.read_bytes(), original)
        self.assertIsNone(app.controller.last_execution)
        self.assertEqual(len(app.route.waypoints), 3)

    def test_confirm_required_for_new_run_after_terminal(self):
        app, mcu = self.make_app(auto_confirm=False)
        self.connect_app(app)
        self.upload_default_cal(app)
        # Simulate a previous terminal run in status.
        app.controller.status = StatusInfo(
            state="completed", route_id=1, run_id=1, point_index=1,
            countdown_ms=0, fault="NONE", calibrated=1,
            session_token=app.controller.session_token,
        )
        app.add_waypoint_at_mm(0, 300)
        app.add_waypoint_at_mm(300, 300)
        path = self.tmp_dir / "confirm.json"
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        with mock.patch.object(app_module.messagebox, "askyesno", return_value=False):
            app.save_and_execute(path, skip_confirm=False)
        app.wait_idle(5)
        self.assertIn("CANCELLED", app.last_error or "")
        self.assertEqual(len(transport.tx_writes), before)
        # Rejecting or not: local file was not saved either (before upload).
        self.assertFalse(path.exists())

    def test_full_ui_save_execute_result_overlay_summary_and_nonblocking(self):
        mcu = MockMCU(auto_load_flash=False)
        transport = SlowExecuteTransport(mcu)
        controller = EditorController(
            state_store=RunStateStore(self.tmp_dir / "state" / "last_run.json"),
            timeout=0.6, max_retries=2, auto_load_flash_on_connect=False,
        )
        controller.connect_transport(transport, port_label="MOCK")
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        controller.load_calibration_file(cal_path)
        self.assertTrue(controller.upload_calibration(save_flash=False).success)
        root = tk.Tk()
        root.withdraw()
        app = RouteEditorApp(
            root, controller=controller, mock_mcu=mcu, mock_clock=False,
            auto_confirm=True, auto_poll=False, use_mock=True,
        )
        self.addCleanup(make_app_cleanup(app, root))
        app.update_status_bar()
        app.update_calibration_ui(controller.calibration_status)
        app.add_waypoint_at_mm(0, 800)
        app.add_waypoint_at_mm(800, 800)
        app.toggle_waypoint_sample_widget(1, True)
        app.set_waypoint_dwell(1, 500)
        path = self.tmp_dir / "ui_route.json"

        t0 = time.monotonic()
        app.save_and_execute(path, skip_confirm=True)
        call_elapsed = time.monotonic() - t0
        self.assertLess(call_elapsed, 0.15)
        # Background task running and button disabled; UI event loop still pumps.
        self.assertGreaterEqual(app._busy_count, 1)
        self.assertTrue(app.btn_save_execute.instate(["disabled"]))
        fired = []
        app.root.after(20, lambda: fired.append(time.monotonic()))
        deadline = time.monotonic() + 0.25
        while time.monotonic() < deadline:
            app.root.update()
            if fired:
                break
            time.sleep(0.01)
        self.assertTrue(fired, "Tk event loop stayed responsive while background serial worker blocked")
        self.assertGreaterEqual(app._busy_count, 1)
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        outcome = controller.last_execution
        self.assertIsNotNone(outcome)
        self.assertTrue(outcome.accepted)
        self.assertEqual(outcome.state, "countdown")
        self.assertEqual(outcome.countdown_ms, 2000)
        self.assertTrue(path.exists())
        self.assertIn("run_id", app.status_message_var.get())
        # MCU countdown advances; read result through UI button handler.
        mcu.advance(35000)
        app.on_read_result_clicked()
        ok = app.wait_idle(5)
        diag = ""
        if not ok:
            import threading, traceback
            diag = (
                f" busy={app._busy_count} taskq={app._task_queue.qsize()} "
                f"uiq={app._ui_queue.qsize()} worker_alive={app._worker_thread.is_alive()} "
                f"after={app.root.tk.call('after','info')} "
                f"client_pending={None if app.controller.client is None else list(app.controller.client._pending)} "
                f"last_error={app.last_error}"
            )
            for tid, frame in sys._current_frames().items():
                if tid != threading.get_ident():
                    diag += "\n" + "".join(traceback.format_stack(frame)[-8:])
        self.assertTrue(ok, diag)
        self.assertIsNone(app.last_error, app.last_error)
        result = app.last_result
        self.assertIsNotNone(result)
        self.assertEqual(result.summary.state, "completed")
        self.assertGreaterEqual(len(result.samples), 1)
        self.assertGreater(len(result.trace), 5)
        self.assertEqual(app.summary_vars["state"].get(), "completed")
        self.assertEqual(len(app.samples_tree.get_children()), len(result.samples))
        self.assertIn(f"run_id={result.run_id}", app.result_run_var.get())
        # Result and edit canvases show plan + estimated trace + legend.
        for canvas in (app.result_canvas, app.edit_canvas):
            records = canvas.last_draw_records
            self.assertTrue(any(r["type"] == "planned_route" for r in records))
            self.assertTrue(any(r["type"] == "estimated_trace" for r in records))
            legend = [r for r in records if r["type"] == "legend"]
            self.assertTrue(legend)
            self.assertEqual(legend[0]["labels"], ["计划路线", "编码器估计轨迹", "采样点"])
        self.assertTrue(app.update_diagnostics() is None)
        self.assertIn("completed", app.diag_vars["status"].get())
        self.assertIn("tx_frames=", app.diag_vars["serial"].get())
        self.assertIn("#1", app.diag_vars["sampling"].get())
        log_path = self.tmp_dir / "ui_log.txt"
        self.assertTrue(app.save_log_to_path(log_path))
        text = log_path.read_text(encoding="utf-8")
        self.assertIn("EXECUTE 已受理", text)
        self.assertIn("diagnostics snapshot", text)

    def test_ui_result_and_trace_cleared_on_mcu_reset_but_kept_same_token_reconnect(self):
        app, mcu = self.connected_app()
        app.add_waypoint_at_mm(0, 500)
        app.add_waypoint_at_mm(300, 500)
        path = self.tmp_dir / "reset_result_route.json"
        app.save_and_execute(path, skip_confirm=True)
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        outcome = app.controller.last_execution
        self.assertIsNotNone(outcome)
        mcu.advance(30000)
        app.on_read_result_clicked()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertIsNotNone(app.last_result)
        self.assertEqual(app.last_result.run_id, outcome.run_id)
        self.assertTrue(
            any(
                r["type"] == "estimated_trace"
                for r in app.result_canvas.last_draw_records
            )
        )
        # Same-token disconnect/reconnect keeps the result/trace display.
        token = app.controller.session_token
        app.disconnect_serial()
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.session_token, token)
        self.assertIsNotNone(app.last_result)
        self.assertEqual(app.last_result.run_id, outcome.run_id)
        self.assertTrue(
            any(
                r["type"] == "estimated_trace"
                for r in app.result_canvas.last_draw_records
            )
        )
        # MCU reset + reconnect clears controller and UI old result/trajectory.
        mcu.reset()
        app.disconnect_serial()
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertTrue(app.controller.bound)
        self.assertNotEqual(app.controller.session_token, token)
        self.assertIsNone(app.controller.last_result)
        self.assertIsNone(app.controller.last_execution)
        self.assertIsNone(app.last_result)
        self.assertEqual(app.result_run_var.get(), "结果：尚未读取")
        self.assertEqual(app.summary_vars["state"].get(), "-")
        self.assertEqual(len(app.samples_tree.get_children()), 0)
        for canvas in (app.result_canvas, app.edit_canvas):
            self.assertFalse(
                any(
                    r["type"] in ("estimated_trace", "sample_position")
                    for r in canvas.last_draw_records
                )
            )

    def test_diagnostics_errors_log_save_and_com_scan(self):
        app, mcu = self.make_app()
        with mock.patch.object(
            app_module,
            "list_com_ports",
            return_value=[
                {"device": "COM3", "description": "USB-SERIAL CH340", "hwid": "USB"},
                {"device": "COM4", "description": "Bluetooth", "hwid": "BT"},
            ],
        ):
            ports = app.refresh_ports()
        self.assertEqual([p["device"] for p in ports], ["COM3", "COM4"])
        values = list(app.port_combo["values"])
        self.assertTrue(any(v.startswith("COM3") for v in values))
        self.assertTrue(any(v.startswith("COM4") for v in values))
        # Scanning ports never opens the controller transport.
        self.assertFalse(app.controller.connected)
        self.connect_app(app)
        app.add_waypoint_at_mm(0, 100)
        app.add_waypoint_at_mm(2500, 0)
        app.wait_idle(1)
        self.assertIn("RANGE", app.last_error or "")
        app.update_diagnostics()
        self.assertIn("connected=True", app.diag_vars["conn"].get())
        self.assertIn("tx_frames=", app.diag_vars["serial"].get())
        self.assertTrue(app._log_lines)
        self.assertTrue(any("ERROR" in line and "RANGE" in line for line in app._log_lines))
        log_path = self.tmp_dir / "errors.log"
        self.assertTrue(app.save_log_to_path(log_path))
        content = log_path.read_text(encoding="utf-8")
        self.assertIn("[ERROR]", content)
        self.assertIn("RANGE", content)
        self.assertIn('"serial"', content)
        # Clear display keeps controller log for saving; save still writes history.
        app.clear_log_display()
        self.assertEqual(app._log_lines, [])
        self.assertTrue(app.save_log_to_path(log_path))
        self.assertIn("RANGE", log_path.read_text(encoding="utf-8"))

    def test_load_calibration_file_from_ui_and_invalid_does_not_send(self):
        app, mcu = self.make_app()
        self.connect_app(app)
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        bad = self.tmp_dir / "bad_cal.json"
        bad.write_text('{"format_version": 1}', encoding="utf-8")
        self.assertFalse(app.load_calibration_from_path(bad))
        self.assertIsNotNone(app.last_error)
        self.assertEqual(len(transport.tx_writes), before)
        good = self.tmp_dir / "good_cal.json"
        good.write_text(make_calibration().to_json_text(), encoding="utf-8")
        self.assertTrue(app.load_calibration_from_path(good))
        self.assertEqual(app.cal_path_var.get(), str(good))
        self.assertEqual(len(transport.tx_writes), before)

    def test_debug_snapshot_export_and_status_probe(self):
        app, _ = self.make_app()
        frame = app.copy_status_probe()
        self.assertEqual(decode_frame(frame).verb, "STATUS")
        self.assertEqual(decode_frame(frame).session, "0000000000000000")
        self.assertIn("STATUS 探测帧已复制", app.last_status_message)

        target = self.tmp_dir / "diagnostics.json"
        self.assertTrue(app.export_diagnostics_to_path(target))
        snapshot = json.loads(target.read_text(encoding="utf-8"))
        self.assertIn("exported_at", snapshot)
        self.assertIn("expected_firmware", snapshot)
        self.assertIn("serial_trace", snapshot)


if __name__ == "__main__":
    unittest.main()
