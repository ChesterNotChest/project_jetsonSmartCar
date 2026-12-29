from pathlib import Path
import json
import os
import sys
import threading
import time
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import TempEnvMixin, make_app_cleanup, make_hidden_app  # noqa: E402
from tools.route_editor.app import (  # noqa: E402
    AUTO_WHEEL_DURATION_MS,
    AUTO_WHEEL_SPEED_MM_S,
)
from tools.route_editor.calibration import (  # noqa: E402
    WHEEL_INDEX,
    WHEEL_NAMES,
    load_calibration,
)
from tools.route_editor.mock_mcu import MockMCU  # noqa: E402


class NoFrCountMCU(MockMCU):
    def _compute_test_values(self, test, elapsed):
        super()._compute_test_values(test, elapsed)
        if test.test_action == "WHEEL" and test.wheel == WHEEL_INDEX["fr"]:
            test.enc = [0, 0, 0, 0]


class AutoCalibrationFlowTests(TempEnvMixin, unittest.TestCase):
    def setUp(self):
        super().setUp()
        self.cal_dir = self.tmp_dir / "calibrations"
        patcher = mock.patch.dict(
            os.environ,
            {"ROUTE_EDITOR_CALIBRATION_DIR": str(self.cal_dir)},
        )
        patcher.start()
        self.addCleanup(patcher.stop)

    def make_connected_app(self, mcu=None):
        mcu = mcu or MockMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu, auto_confirm=True)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        app.auto_cal_poll_interval_s = 0.01
        return app, mcu

    def start_advancer(self, mcu):
        stop = threading.Event()

        def loop():
            while not stop.is_set():
                mcu.advance(100)
                time.sleep(0.002)

        thread = threading.Thread(target=loop, daemon=True)
        thread.start()

        def finish():
            stop.set()
            thread.join(timeout=2)

        self.addCleanup(finish)
        return finish

    def test_auto_flow_defaults_four_wheel_check_save_and_default_json_dir(self):
        app, mcu = self.make_connected_app()
        transport = app.controller.client.transport
        app.ask_save_calibration_path = (
            lambda: (_ for _ in ()).throw(AssertionError("must not prompt for save path"))
        )
        finish = self.start_advancer(mcu)
        try:
            app.btn_auto_calibration.invoke()
            self.assertTrue(app.wait_idle(10))
        finally:
            finish()

        self.assertIsNone(app.last_error, app.last_error)
        self.assertTrue(app._auto_cal_result["success"])
        frames = [
            frame
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        actions = [tuple(frame.fields) for frame in frames]
        expected_wheel_actions = [
            (
                "WHEEL",
                str(WHEEL_INDEX[name]),
                str(AUTO_WHEEL_SPEED_MM_S),
                str(AUTO_WHEEL_DURATION_MS),
            )
            for name in WHEEL_NAMES
        ]
        self.assertEqual(
            [action for action in actions if action and action[0] == "WHEEL"],
            expected_wheel_actions,
        )
        self.assertNotIn("RAW", [action[0] for action in actions if action])
        labels = [action[0] for action in actions]
        self.assertIn("RESET", labels)
        self.assertIn("SET_VERSION", labels)
        self.assertIn("SET_MAP", labels)
        self.assertIn("SET_SIGNS", labels)
        self.assertIn("SET_WHEEL", labels)
        self.assertIn("SET_TURN", labels)
        self.assertIn("SET_LIMITS", labels)
        last_wheel_index = max(
            index for index, action in enumerate(actions) if action[0] == "WHEEL"
        )
        tail_labels = [action[0] for action in actions[last_wheel_index + 1:]]
        self.assertIn("CHECK", tail_labels)
        self.assertIn("SAVE", tail_labels)
        self.assertLess(tail_labels.index("CHECK"), tail_labels.index("SAVE"))

        self.assertIsNotNone(mcu.flash)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)
        saved_path = Path(app._auto_cal_result["saved_json"]["path"])
        self.assertTrue(saved_path.exists())
        self.assertEqual(saved_path.parent, self.cal_dir)
        self.assertEqual(str(saved_path), app.cal_path_var.get())
        saved = load_calibration(saved_path)
        self.assertEqual(saved.wheel_map, {"fl": 1, "fr": 3, "rl": 2, "rr": 4})
        self.assertEqual(saved.encoder_sign, {"fl": -1, "fr": 1, "rl": 1, "rr": 1})
        self.assertEqual(saved.motor_sign, {"fl": -1, "fr": -1, "rl": 1, "rr": -1})
        self.assertIn(("SET_MAP", "1", "3", "2", "4"), actions)
        self.assertIn(("SET_SIGNS", "-1", "1", "1", "1", "-1", "-1", "1", "-1"), actions)
        self.assertIn("M3", app.wheel_table.set("fr", "wheel"))
        self.assertIn("M2", app.wheel_table.set("rl", "wheel"))
        for name in WHEEL_NAMES:
            self.assertEqual(saved.wheels[name]["counts_per_m"], 5000)
            self.assertEqual(saved.wheels[name]["pwm_start"], 200)
            self.assertEqual(saved.wheels[name]["pwm_deadzone"], 0)
            self.assertEqual(saved.wheels[name]["speed_deadzone_mm_s"], 0)
        self.assertEqual(saved.turn["forward_scale_permille"], 1000)
        self.assertEqual(saved.turn["effective_track_mm"], 200)
        self.assertEqual(saved.turn["scale_permille"], 1000)
        self.assertEqual(saved.limits, {"max_speed_mm_s": 200, "pwm_max": 4000})

        for name in WHEEL_NAMES:
            rec = app._auto_cal_result["wheels"][name]
            self.assertEqual(rec["state"], "COMPLETED")
            self.assertEqual(rec["test_action"], "WHEEL")
            self.assertEqual(rec["wheel"], WHEEL_INDEX[name])
            self.assertEqual(rec["duration_ms"], AUTO_WHEEL_DURATION_MS)
            self.assertGreater(rec[f"enc_{name}"], 0)
            self.assertEqual(app.wheel_table.set(name, "count"), str(rec[f"enc_{name}"]))
            self.assertEqual(app.wheel_table.set(name, "mean"), "100.0")
        self.assertIn("自动基础标定完成", app.status_message_var.get())
        self.assertIn("保存并执行", app.auto_cal_status_var.get())
        self.assertTrue(app._auto_cal_result["apply_upload"].flash_saved)
        self.assertIn(saved_path.name, app.diag_vars["auto"].get())
        log = app.controller.session_log_path.read_text(encoding="utf8")
        records = [json.loads(line.split("TEST_RESULT ")[1])
                   for line in log.splitlines() if "TEST_RESULT " in line]
        self.assertEqual([r["wheel"] for r in records], [0, 1, 2, 3])
        for record in records:
            self.assertEqual(record["target_mm_s"], 100)
            self.assertEqual(record["mean_speed_mm_s"], 100.0)
            self.assertEqual(record["elapsed_ms"], 800)
        self.assertIn("encoder_sign=", log)
        self.assertIn("generation=", log)

    def test_front_rear_swap_keeps_polarities_on_physical_channels(self):
        app, _ = self.make_connected_app()
        app.swap_axles_var.set(True)
        cal = app._build_safe_default_calibration()
        self.assertEqual(cal.wheel_map, {"fl": 2, "fr": 4, "rl": 1, "rr": 3})
        for name, channel in cal.wheel_map.items():
            old_direction = (1, 1, -1, -1)[channel - 1]
            self.assertEqual(cal.motor_sign[name], (-1, 1, -1, -1)[channel - 1])
            self.assertEqual(old_direction * cal.motor_sign[name] * cal.encoder_sign[name], 1)

    def test_speed_outside_limits_prevents_save(self):
        class TooFast(MockMCU):
            def _compute_test_values(self, test, elapsed):
                super()._compute_test_values(test, elapsed)
                test.distance_mm = 500

        app, mcu = self.make_connected_app(TooFast(auto_load_flash=False))
        self.start_advancer(mcu)
        app.start_auto_calibration()
        self.assertTrue(app.wait_idle(10))
        self.assertIn("AUTO_WHEEL_FL_SPEED", app.last_error or "")
        self.assertIsNone(mcu.flash)

    def test_flash_io_skips_retry_and_json(self):
        app, mcu = self.make_connected_app()
        self.start_advancer(mcu)
        mcu.faults.flash_save_error = "FLASH_IO"
        with mock.patch.object(app.controller, "calibration_save", wraps=app.controller.calibration_save) as save:
            app.start_auto_calibration()
            self.assertTrue(app.wait_idle(10))
            self.assertEqual(save.call_count, 1)
        self.assertIn("FLASH_IO", app.last_error or "")
        self.assertIsNone(app._auto_cal_result["saved_json"])

    def test_cancel_while_busy_ends_retries(self):
        app, mcu = self.make_connected_app()
        self.start_advancer(mcu)
        mcu.faults.flash_save_error = "BUSY"
        original = app.controller.calibration_save

        def cancel():
            try:
                return original()
            finally:
                app._auto_cancel.set()

        with mock.patch.object(app.controller, "calibration_save", side_effect=cancel) as save:
            app.start_auto_calibration()
            self.assertTrue(app.wait_idle(10))
            self.assertEqual(save.call_count, 1)
        self.assertIn("CANCELLED", app.last_error or "")
        self.assertIsNone(mcu.flash)

    def test_auto_calibration_clears_previous_mission_fault_before_save(self):
        app, mcu = self.make_connected_app()
        app.controller.upload_calibration(app._build_safe_default_calibration(), save_flash=False)
        start = len(self.tx_decoded(app.controller.client.transport))
        mcu.mission_state = "fault"
        mcu.mission_fault = "WHEEL_NO_COUNT"
        self.start_advancer(mcu)
        app.start_auto_calibration()
        self.assertTrue(app.wait_idle(10))
        self.assertTrue(app._auto_cal_result["success"], app.last_error)
        frames = self.tx_decoded(app.controller.client.transport)[start:]
        actions = [f.fields[0] for f in frames if f.verb == "CALIBRATE"]
        self.assertLess(actions.index("CLEAR_FAULT"), actions.index("RESET"))
        self.assertEqual(actions.count("SAVE"), 1)
        self.assertFalse(any(f.verb == "EXECUTE" for f in frames))

    def test_reverse_rear_stops_before_rr_and_save(self):
        class ReverseRear(MockMCU):
            def _compute_test_values(self, test, elapsed):
                super()._compute_test_values(test, elapsed)
                if test.wheel == 2:
                    test.enc[2] = -2559

        app, mcu = self.make_connected_app(ReverseRear(auto_load_flash=False))
        self.start_advancer(mcu)
        app.start_auto_calibration()
        self.assertTrue(app.wait_idle(10))
        self.assertIn("AUTO_WHEEL_RL_REVERSE", app.last_error or "")
        self.assertEqual(app.wheel_table.set("rl", "result"), "反馈反向")
        actions = [f.fields for f in self.tx_decoded(app.controller.client.transport)
                   if f.verb == "CALIBRATE"]
        self.assertEqual([a[1] for a in actions if a[0] == "WHEEL"], ["0", "1", "2"])
        self.assertFalse(any(a[0] in ("CHECK", "SAVE") for a in actions))
        self.assertIsNone(mcu.flash)

    def test_busy_retries_save_with_new_id_only(self):
        app, mcu = self.make_connected_app()
        original = app.controller.calibration_save
        def save():
            try:
                return original()
            finally:
                mcu.faults.flash_save_error = None

        mcu.faults.flash_save_error = "BUSY"
        self.start_advancer(mcu)
        with mock.patch.object(app.controller, "calibration_save", side_effect=save):
            app.start_auto_calibration()
            self.assertTrue(app.wait_idle(10))
        self.assertTrue(app._auto_cal_result["success"], app.last_error)
        frames = [f for f in self.tx_decoded(app.controller.client.transport) if f.verb == "CALIBRATE"]
        self.assertEqual(sum(f.fields[0] == "WHEEL" for f in frames), 4)
        saves = [f for f in frames if f.fields[0] == "SAVE"]
        self.assertEqual(len(saves), 2)
        self.assertNotEqual(saves[0].request, saves[1].request)

    def test_auto_flow_stops_on_fr_no_encoder_response_and_reports_on_page(self):
        mcu = NoFrCountMCU(auto_load_flash=False)
        app, _ = self.make_connected_app(mcu)
        transport = app.controller.client.transport
        finish = self.start_advancer(mcu)
        try:
            app.start_auto_calibration()
            self.assertTrue(app.wait_idle(10))
        finally:
            finish()

        self.assertIsNotNone(app.last_error)
        self.assertIn("AUTO_WHEEL_FR_NO_COUNT", app.last_error or "")
        self.assertIn("FR", app.last_error or "")
        self.assertFalse(app._auto_cal_result["success"])
        actions = [
            tuple(frame.fields)
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        wheel_actions = [
            action for action in actions if action and action[0] == "WHEEL"
        ]
        self.assertEqual(
            wheel_actions,
            [
                (
                    "WHEEL",
                    str(WHEEL_INDEX["fl"]),
                    str(AUTO_WHEEL_SPEED_MM_S),
                    str(AUTO_WHEEL_DURATION_MS),
                ),
                (
                    "WHEEL",
                    str(WHEEL_INDEX["fr"]),
                    str(AUTO_WHEEL_SPEED_MM_S),
                    str(AUTO_WHEEL_DURATION_MS),
                ),
            ],
        )
        self.assertNotIn("RAW", [action[0] for action in actions if action])
        labels = [action[0] for action in actions]
        self.assertNotIn("CHECK", labels)
        self.assertNotIn("SAVE", labels)
        self.assertIsNone(mcu.flash)
        self.assertFalse(
            self.cal_dir.exists() and any(self.cal_dir.glob("*.json"))
        )
        self.assertIn("AUTO_WHEEL_FR_NO_COUNT", app.auto_cal_status_var.get())
        self.assertIn("FR", app.auto_cal_status_var.get())
        summary = app.raw_test_summary_var.get()
        for label in ("FL=", "FR=0", "RL=", "RR="):
            self.assertIn(label, summary)
        self.assertIn("车头大灯闪烁", app.diag_vars["auto"].get())

    def test_auto_flow_stops_on_wheel_fault_before_check_save(self):
        app, mcu = self.make_connected_app()
        transport = app.controller.client.transport
        mcu.faults.test_fault_mode = "WHEEL_NO_COUNT"
        finish = self.start_advancer(mcu)
        try:
            app.start_auto_calibration()
            self.assertTrue(app.wait_idle(10))
        finally:
            finish()

        self.assertIsNotNone(app.last_error)
        self.assertIn("AUTO_WHEEL_FL_FAULT", app.last_error or "")
        self.assertIn("WHEEL_NO_COUNT", app.last_error or "")
        actions = [
            tuple(frame.fields)
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        wheel_actions = [
            action for action in actions if action and action[0] == "WHEEL"
        ]
        self.assertEqual(
            wheel_actions,
            [
                (
                    "WHEEL",
                    str(WHEEL_INDEX["fl"]),
                    str(AUTO_WHEEL_SPEED_MM_S),
                    str(AUTO_WHEEL_DURATION_MS),
                )
            ],
        )
        labels = [action[0] for action in actions]
        self.assertNotIn("CHECK", labels)
        self.assertNotIn("SAVE", labels)
        self.assertIsNone(mcu.flash)
        self.assertFalse(
            self.cal_dir.exists() and any(self.cal_dir.glob("*.json"))
        )
        self.assertIn("WHEEL_NO_COUNT", app.auto_cal_status_var.get())
        self.assertIn(
            "WHEEL_NO_COUNT",
            app.diag_vars["auto"].get(),
        )

    def test_auto_flow_stops_on_check_failure_before_save_and_json(self):
        app, mcu = self.make_connected_app()
        transport = app.controller.client.transport
        finish = self.start_advancer(mcu)
        with mock.patch.object(
            app.controller,
            "calibration_check",
            return_value={"complete": 1, "calibrated": 0, "verified_mask": 0x0F},
        ):
            try:
                app.start_auto_calibration()
                self.assertTrue(app.wait_idle(10))
            finally:
                finish()
        self.assertIsNotNone(app.last_error)
        self.assertIn("CHECK_FAILED", app.last_error or "")
        self.assertFalse(app._auto_cal_result["success"])
        labels = [
            tuple(frame.fields)[0]
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        self.assertNotIn("SAVE", labels)
        self.assertIsNone(mcu.flash)
        self.assertFalse(self.cal_dir.exists() and any(self.cal_dir.glob("*.json")))

    def test_auto_flow_stops_on_save_failure_before_json(self):
        app, mcu = self.make_connected_app()
        transport = app.controller.client.transport
        finish = self.start_advancer(mcu)
        with mock.patch.object(
            app.controller,
            "calibration_save",
            return_value={
                "action": "SAVE",
                "payload": ["0", "0"],
                "generation": 0,
                "calibrated": 0,
            },
        ):
            try:
                app.start_auto_calibration()
                self.assertTrue(app.wait_idle(10))
            finally:
                finish()
        self.assertIsNotNone(app.last_error)
        self.assertIn("SAVE_NOT_CALIBRATED", app.last_error or "")
        self.assertFalse(app._auto_cal_result["success"])
        labels = [
            tuple(frame.fields)[0]
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        self.assertIn("CHECK", labels)
        self.assertIsNone(mcu.flash)
        self.assertFalse(self.cal_dir.exists() and any(self.cal_dir.glob("*.json")))

    def test_auto_flow_stops_on_json_write_failure(self):
        app, mcu = self.make_connected_app()
        finish = self.start_advancer(mcu)
        with mock.patch.object(
            app.controller,
            "save_calibration_file",
            side_effect=OSError("disk full"),
        ):
            try:
                app.start_auto_calibration()
                self.assertTrue(app.wait_idle(10))
            finally:
                finish()
        self.assertIsNotNone(app.last_error)
        self.assertIn("SAVE_JSON_FAILED", app.last_error or "")
        self.assertFalse(app._auto_cal_result["success"])
        self.assertIsNotNone(mcu.flash)
        self.assertFalse(self.cal_dir.exists() and any(self.cal_dir.glob("*.json")))

    def test_auto_wheel_parameters_obey_protocol_range_and_fault_threshold(self):
        self.assertEqual(AUTO_WHEEL_SPEED_MM_S, 100)
        self.assertGreaterEqual(AUTO_WHEEL_SPEED_MM_S, 50)
        self.assertLessEqual(AUTO_WHEEL_SPEED_MM_S, 200)
        self.assertGreaterEqual(AUTO_WHEEL_DURATION_MS, 50)
        self.assertLessEqual(AUTO_WHEEL_DURATION_MS, 2000)
        self.assertGreaterEqual(AUTO_WHEEL_DURATION_MS, 500)
        self.assertLessEqual(AUTO_WHEEL_DURATION_MS, 1000)
        # Must exceed the firmware 500 ms WHEEL_NO_COUNT latch threshold so a
        # non-moving wheel reports FAULT before the test can complete.
        self.assertGreater(AUTO_WHEEL_DURATION_MS, 500)


if __name__ == "__main__":
    unittest.main()
