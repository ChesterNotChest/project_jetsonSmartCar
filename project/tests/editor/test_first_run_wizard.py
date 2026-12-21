from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import (  # noqa: F401
    PROJECT_ROOT,
    TempEnvMixin,
    make_app_cleanup,
    make_calibration,
    make_hidden_app,
    make_route,
)
from tools.route_editor.calibration import CalibrationWizard, load_calibration


class FirstRunWizardTests(TempEnvMixin, unittest.TestCase):
    def make_app(self):
        from tools.route_editor.mock_mcu import MockMCU

        mcu = MockMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu, auto_confirm=False)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        return app, mcu

    def cancel_test_polling(self, app):
        app._test_poll_generation += 1

    def run_wizard_bench_tests(self, app, mcu):
        # Apply parameters without CHECK.
        app.wizard_apply_parameters()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.complete, 1)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)
        self.assertTrue(app.btn_save_flash.instate(["disabled"]))
        for wheel in ("fl", "fr", "rl", "rr"):
            app.test_wheel_var.set(wheel)
            app.wizard_test_raw_wheel()
            self.assertTrue(app.wait_idle(5))
            self.cancel_test_polling(app)
            mcu.advance(600)
            app.controller.calibration_get_test()
        app.wizard_test_straight()
        self.assertTrue(app.wait_idle(5))
        self.cancel_test_polling(app)
        mcu.advance(6000)
        test = app.controller.calibration_get_test()
        app.update_test_ui(test)
        self.assertEqual(test.distance_mm, 500)
        app.wizard_test_turn()
        self.assertTrue(app.wait_idle(5))
        self.cancel_test_polling(app)
        mcu.advance(5000)
        test = app.controller.calibration_get_test()
        app.update_test_ui(test)
        self.assertEqual(test.heading_delta_mdeg, 90000)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)

    def test_wizard_full_flow_save_flash_diag_and_enable_save(self):
        app, mcu = self.make_app()
        self.run_wizard_bench_tests(app, mcu)
        out_path = self.tmp_dir / "accepted_cal.json"
        app.ask_save_calibration_path = lambda: str(out_path)
        transport = app.controller.client.transport
        frame_count_before = len(self.tx_decoded(transport))
        app.wizard_finish()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertTrue(out_path.exists())
        saved = load_calibration(out_path)
        self.assertEqual(saved.format_version, 1)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)
        self.assertIsNotNone(mcu.flash)
        generation = mcu.flash.get("generation", 1)
        self.assertGreaterEqual(generation, 1)
        # Finish without parameter changes keeps the bench test record in RAM
        # and Flash (no RESET is sent) as well as verified_mask=0x0F.
        self.assertEqual(mcu.test.test_action, "TURN_ANGLE")
        self.assertEqual(mcu.test.state, "COMPLETED")
        self.assertEqual(mcu.flash["test"]["test_action"], "TURN_ANGLE")
        self.assertEqual(mcu.flash["test"]["state"], "COMPLETED")
        self.assertEqual(mcu.flash["verified_mask"], 0x0F)
        finish_frames = self.tx_decoded(transport)[frame_count_before:]
        cal_labels = [
            f.fields[0] for f in finish_frames if f.verb == "CALIBRATE"
        ]
        # Probe GET*9 confirms the board already matches the final params, so
        # no SET_* is sent; final GET*9 verification then CHECK + SAVE.
        self.assertEqual(cal_labels, ["GET"] * 18 + ["CHECK", "SAVE"])
        self.assertNotIn("SET_WHEEL", cal_labels)
        self.assertNotIn("RESET", cal_labels)
        # Explicit DIAG button refreshes generation/slot/CRC and window note.
        app.on_read_cal_diag_clicked()
        self.assertTrue(app.wait_idle(5))
        self.assertIn("Flash DIAG", app.cal_status_note_var.get())
        self.assertIn(f"generation={generation}", app.cal_status_note_var.get())
        self.assertIn("slot0_valid=1", app.diag_vars["flash"].get())
        self.assertIn("length=126", app.diag_vars["flash"].get())
        self.assertFalse(app.btn_save_flash.instate(["disabled"]))
        self.assertFalse(app.btn_save_execute.instate(["disabled"]))
        # Flash failure keeps the old page intact and reports FLASH_IO.
        old_flash = dict(mcu.flash)
        mcu.faults.flash_save_error = "FLASH_IO"
        app.save_calibration_flash()
        self.assertTrue(app.wait_idle(5))
        self.assertIn("FLASH_IO", app.last_error or "")
        self.assertEqual(mcu.flash.get("generation"), old_flash.get("generation"))
        self.assertEqual(mcu.flash.get("crc32"), old_flash.get("crc32"))
        mcu.faults.flash_save_error = None
        app.save_calibration_flash()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertIn("generation=", app.status_message_var.get())

    def test_invalid_wizard_values_rejected_without_serial_frames(self):
        app, mcu = self.make_app()
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        app.wizard_vars["wheels.fl.counts_per_m"].set("abc")
        app.wizard_apply_parameters()
        app.wait_idle(2)
        self.assertIn("TYPE", app.last_error or "")
        self.assertIn("wheels.fl.counts_per_m", app.last_error or "")
        self.assertEqual(len(transport.tx_writes), before)
        # Duplicate map rejected before serial.
        app.wizard_vars["wheels.fl.counts_per_m"].set("5000")
        app.wizard_vars["wheel_map.fr"].set("1")
        app.wizard_apply_parameters()
        app.wait_idle(2)
        self.assertIn("RANGE", app.last_error or "")
        self.assertIn("wheel_map", app.last_error or "")
        self.assertEqual(len(transport.tx_writes), before)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)

    def test_wizard_cancel_keeps_state_and_load_defaults_semantics(self):
        app, mcu = self.make_app()
        self.run_wizard_bench_tests(app, mcu)
        # Cancel path selection in wizard_finish: no local file, no CHECK/SAVE.
        transport = app.controller.client.transport
        before = len(transport.tx_writes)
        app.ask_save_calibration_path = lambda: ""
        app.wizard_finish()
        app.wait_idle(2)
        self.assertEqual(len(transport.tx_writes), before)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)
        # Complete and save to Flash.
        out_path = self.tmp_dir / "cancel_then_save.json"
        app.ask_save_calibration_path = lambda: str(out_path)
        app.wizard_finish()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        self.assertIsNotNone(mcu.flash)
        saved_generation = mcu.flash.get("generation")
        # DEFAULTS cancel (confirm=No) sends nothing and preserves RAM/Flash.
        before = len(transport.tx_writes)
        import tools.route_editor.app as app_module
        from unittest import mock

        with mock.patch.object(app_module.messagebox, "askyesno", return_value=False):
            app.calibration_defaults()
        app.wait_idle(2)
        self.assertEqual(len(transport.tx_writes), before)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        # DEFAULTS confirmed resets RAM only; Flash page remains.
        with mock.patch.object(app_module.messagebox, "askyesno", return_value=True):
            app.calibration_defaults()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.complete, 0)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)
        self.assertIsNotNone(mcu.flash)
        self.assertEqual(mcu.flash.get("generation"), saved_generation)
        self.assertIn("不擦除 Flash", app.status_message_var.get())
        self.assertTrue(app.btn_save_flash.instate(["disabled"]))
        # LOAD restores saved Flash record and calibrated state.
        app.load_calibration_flash()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)
        self.assertIn("generation=", str(app.controller.get_log_entries()[-1].message) + str(app.controller.calibration_diag))

    def test_save_flash_disabled_when_mission_not_standby(self):
        app, mcu = self.make_app()
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        self.assertTrue(app.load_calibration_from_path(cal_path))
        app.upload_loaded_calibration(save_flash=True, run_check=True)
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertFalse(app.btn_save_flash.instate(["disabled"]))
        app.add_waypoint_at_mm(0, 300)
        app.add_waypoint_at_mm(300, 300)
        app.save_and_execute(self.tmp_dir / "route.json", skip_confirm=True)
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        app.update_status_bar()
        self.assertTrue(app.btn_save_flash.instate(["disabled"]))
        self.assertTrue(app.btn_save_execute.instate(["disabled"]))
        # After completion the task is terminal rather than idle/ready -> SAVE disabled.
        mcu.advance(30000)
        app.controller.refresh_status()
        app.update_status_bar()
        self.assertTrue(app.btn_save_flash.instate(["disabled"]))
        with self.assertRaises(Exception):
            app.controller.calibration_save()


if __name__ == "__main__":
    unittest.main()
