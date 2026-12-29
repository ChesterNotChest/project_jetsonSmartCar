from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import TempEnvMixin, make_app_cleanup, make_hidden_app  # noqa: E402
from tools.route_editor.app import (  # noqa: E402
    RAW_TEST_DURATION_MS,
    RAW_TEST_PULSE,
    WHEEL_TEST_DURATION_MS,
    WHEEL_TEST_SPEED_MM_S,
)
from tools.route_editor.calibration import WHEEL_INDEX, WHEEL_NAMES  # noqa: E402
from tools.route_editor.mock_mcu import MockMCU  # noqa: E402


class WheelBenchButtonTests(TempEnvMixin, unittest.TestCase):
    def make_ready_app(self):
        mcu = MockMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu, auto_confirm=True)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        # Apply valid parameters without CHECK so bench tests are accepted.
        app.wizard_apply_parameters()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        return app, mcu

    def test_main_area_has_only_four_wheel_buttons_with_safe_args_and_counts(self):
        app, mcu = self.make_ready_app()
        transport = app.controller.client.transport
        self.assertEqual(set(app.wheel_test_buttons), set(WHEEL_NAMES))
        self.assertEqual(WHEEL_TEST_SPEED_MM_S, 100)
        self.assertEqual(WHEEL_TEST_DURATION_MS, 800)
        self.assertTrue(app.wheel_test_buttons["fl"].cget("text").startswith("FL WHEEL"))
        self.assertTrue(app.wheel_test_buttons["fr"].cget("text").startswith("FR WHEEL"))
        self.assertTrue(app.wheel_test_buttons["rl"].cget("text").startswith("RL WHEEL"))
        self.assertTrue(app.wheel_test_buttons["rr"].cget("text").startswith("RR WHEEL"))
        # RAW buttons live only in the collapsed advanced bench panel.
        advanced_path = str(app.advanced_test_frame)
        self.assertEqual(set(app.raw_test_buttons), set(WHEEL_NAMES))
        for name in WHEEL_NAMES:
            self.assertFalse(
                str(app.wheel_test_buttons[name]).startswith(advanced_path),
                f"{name} WHEEL button must stay in the main test area",
            )
            self.assertTrue(
                str(app.raw_test_buttons[name]).startswith(advanced_path),
                f"{name} RAW button must be inside the advanced bench panel",
            )
        for wheel_name in WHEEL_NAMES:
            with self.subTest(wheel=wheel_name):
                index = WHEEL_INDEX[wheel_name]
                before = len(self.tx_decoded(transport))
                app.wheel_test_buttons[wheel_name].invoke()
                self.assertTrue(app.wait_idle(5))
                self.assertIsNone(app.last_error, app.last_error)
                frames = self.tx_decoded(transport)[before:]
                cal_frames = [frame for frame in frames if frame.verb == "CALIBRATE"]
                self.assertEqual(len(cal_frames), 1)
                self.assertEqual(
                    tuple(cal_frames[0].fields),
                    ("WHEEL", str(index), "100", "800"),
                )
                self.assertEqual(mcu.test.test_action, "WHEEL")
                self.assertEqual(mcu.test.wheel, index)
                self.assertEqual(mcu.test.duration_ms, 800)

                # Cancel the timer scheduled by start acceptance, then drive
                # completion through the same async GET TEST poll path.
                app._test_poll_generation += 1
                generation = app._test_poll_generation
                mcu.advance(900)
                app._poll_test_async(generation)
                self.assertTrue(app.wait_idle(5))
                self.assertIsNone(app.last_error, app.last_error)

                self.assertEqual(app.test_vars["state"].get(), "COMPLETED")
                self.assertEqual(app.test_vars["test_action"].get(), "WHEEL")
                self.assertEqual(app.test_vars["wheel"].get(), str(index))
                expected_counts = {
                    name: mcu.test.enc[WHEEL_INDEX[name]] for name in WHEEL_NAMES
                }
                self.assertNotEqual(expected_counts[wheel_name], 0)
                for other in WHEEL_NAMES:
                    if other != wheel_name:
                        self.assertEqual(expected_counts[other], 0)
                for name in WHEEL_NAMES:
                    self.assertEqual(
                        app.test_vars[f"enc_{name}"].get(), str(expected_counts[name])
                    )
                summary = app.raw_test_summary_var.get()
                self.assertIn("状态=COMPLETED", summary)
                self.assertIn(f"轮位={wheel_name.upper()}", summary)
                for label, key in (("FL", "enc_fl"), ("FR", "enc_fr"), ("RL", "enc_rl"), ("RR", "enc_rr")):
                    self.assertIn(f"{label}={app.test_vars[key].get()}", summary)
                status = app.status_message_var.get()
                self.assertIn("GET TEST 完成", status)
                self.assertIn("state=COMPLETED", status)

    def test_advanced_raw_buttons_collapsed_with_independent_semantics(self):
        app, mcu = self.make_ready_app()
        transport = app.controller.client.transport
        self.assertFalse(app._advanced_test_visible)
        self.assertEqual(app.advanced_test_frame.winfo_manager(), "")
        self.assertIn("展开", app.btn_toggle_advanced_test.cget("text"))
        app.toggle_advanced_test()
        self.assertTrue(app._advanced_test_visible)
        self.assertEqual(app.advanced_test_frame.winfo_manager(), "pack")
        self.assertIn("收起", app.btn_toggle_advanced_test.cget("text"))
        # Advanced actions/fields and RAW independent entry stay available.
        self.assertEqual(
            set(app.test_field_vars),
            {"pulse", "speed", "duration", "rate", "angle", "distance"},
        )
        self.assertEqual(
            tuple(app.test_action_combo["values"]),
            ("RAW", "WHEEL", "STRAIGHT", "TURN", "STRAIGHT_DISTANCE", "TURN_ANGLE"),
        )
        before = len(self.tx_decoded(transport))
        app.raw_test_buttons["fl"].invoke()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        cal_frames = [
            frame for frame in self.tx_decoded(transport)[before:]
            if frame.verb == "CALIBRATE"
        ]
        self.assertEqual(len(cal_frames), 1)
        self.assertEqual(
            tuple(cal_frames[0].fields),
            ("RAW", "0", str(RAW_TEST_PULSE), str(RAW_TEST_DURATION_MS)),
        )
        app._test_poll_generation += 1
        generation = app._test_poll_generation
        mcu.advance(600)
        app._poll_test_async(generation)
        self.assertTrue(app.wait_idle(5))
        self.assertEqual(app.test_vars["state"].get(), "COMPLETED")
        self.assertEqual(app.test_vars["test_action"].get(), "RAW")
        app.toggle_advanced_test()
        self.assertFalse(app._advanced_test_visible)
        self.assertEqual(app.advanced_test_frame.winfo_manager(), "")
        for attr in ("cal_path_var", "cal_mismatch_text", "btn_upload_cal", "save_flash_var"):
            self.assertTrue(hasattr(app, attr), attr)

    def test_invalid_wheel_selection_is_rejected_before_serial(self):
        app, _ = self.make_ready_app()
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        app.test_action_var.set("RAW")
        app.test_wheel_var.set("bogus")
        app.on_start_test_clicked()
        self.assertIn("RANGE", app.last_error or "")
        self.assertEqual(len(transport.tx_writes), before)


if __name__ == "__main__":
    unittest.main()
