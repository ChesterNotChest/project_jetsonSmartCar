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
from tools.route_editor.controller import EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.run_state import RunStateStore


class StartupDiagTests(TempEnvMixin, unittest.TestCase):
    def prepare_saved_flash(self, version=5):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, _ = self.make_controller(mcu)
        cal = make_calibration(calibration_version=version)
        res = ctl.upload_calibration(cal, save_flash=True)
        self.assertTrue(res.success, res)
        self.assertEqual(mcu.cal_calibrated, 1)
        self.assertIsNotNone(mcu.flash)
        ctl.disconnect()
        return mcu, mcu.flash.get("generation", 1)

    def test_saved_record_autoload_startup_reads_diag_without_upload(self):
        mcu, generation = self.prepare_saved_flash(version=5)
        mcu.auto_load_flash = True
        mcu.reset()
        self.assertEqual(mcu.cal_calibrated, 1)
        ctl, _, _ = self.make_controller(mcu, connect=False)
        transport = MockMcuTransport(mcu)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(status.calibrated, 1)
        self.assertEqual(ctl.calibration_status.calibrated, 1)
        self.assertEqual(ctl.calibration_status.cal_ver, 5)
        self.assertEqual(ctl.calibration_diag.get("schema"), 1)
        self.assertEqual(ctl.calibration_diag.get("length"), 126)
        self.assertEqual(ctl.calibration_diag.get("generation"), generation)
        self.assertEqual(ctl.calibration_diag.get("slot0_valid"), 1)
        self.assertEqual(ctl.calibration_diag.get("calibrated"), 1)
        self.assertRegex(ctl.calibration_diag.get("crc32", ""), r"^[0-9A-F]{8}$")
        frames = self.tx_decoded(transport)
        verbs = [(f.verb, f.fields[0] if f.fields else "") for f in frames]
        # New power session requires OPEN, but no calibration upload/save/load.
        self.assertEqual([v[0] for v in verbs].count("OPEN"), 1)
        actions = [f.fields[0] for f in frames if f.verb == "CALIBRATE"]
        self.assertIn("DIAG", actions)
        self.assertNotIn("RESET", actions)
        self.assertNotIn("SET_VERSION", actions)
        self.assertNotIn("SET_MAP", actions)
        self.assertNotIn("SET_SIGNS", actions)
        self.assertNotIn("SET_WHEEL", actions)
        self.assertNotIn("SET_TURN", actions)
        self.assertNotIn("SET_LIMITS", actions)
        self.assertNotIn("CHECK", actions)
        self.assertNotIn("SAVE", actions)
        self.assertNotIn("LOAD", actions)
        self.assertTrue(any("直接使用" in e.message for e in ctl.get_log_entries()))

    def test_no_saved_record_reports_zero_diag_and_uncalibrated(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(
            mcu, auto_load_flash_on_connect=True
        )
        self.assertEqual(ctl.calibration_status.calibrated, 0)
        self.assertEqual(ctl.calibration_status.complete, 0)
        diag = ctl.read_calibration_diag()
        self.assertEqual(diag["schema"], 1)
        self.assertEqual(diag["length"], 0)
        self.assertEqual(diag["generation"], 0)
        self.assertEqual(diag["slot"], -1)
        self.assertEqual(diag["crc32"], "00000000")
        self.assertEqual(diag["slot0_valid"], 0)
        self.assertEqual(diag["slot1_valid"], 0)
        self.assertEqual(diag["calibrated"], 0)
        actions = [f.fields[0] for f in self.tx_decoded(transport) if f.verb == "CALIBRATE"]
        self.assertIn("LOAD", actions)
        self.assertTrue(any("calibrated=0" in e.message for e in ctl.get_log_entries()))

    def test_corrupted_saved_record_reports_load_failure_and_uncalibrated(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, _ = self.make_controller(mcu)
        self.assertTrue(ctl.upload_calibration(make_calibration(), save_flash=True).success)
        ctl.disconnect()
        # Corrupt the saved record (missing CAL1 payload) and disable auto-load.
        mcu.flash = {
            "cal": None,
            "flags": [],
            "complete": False,
            "verified_mask": 0,
            "calibration_version": 0,
            "generation": 3,
            "slot": 0,
            "crc32": "DEADBEEF",
            "length": 126,
        }
        mcu.auto_load_flash = False
        mcu.reset()
        self.assertEqual(mcu.cal_calibrated, 0)
        ctl2, _, _ = self.make_controller(
            mcu, connect=False, auto_load_flash_on_connect=True
        )
        status = ctl2.connect_transport(MockMcuTransport(mcu), port_label="MOCK")
        self.assertEqual(status.calibrated, 0)
        self.assertEqual(ctl2.calibration_status.calibrated, 0)
        self.assertTrue(
            any(
                "FLASH_IO" in e.message or "标定" in e.message
                for e in ctl2.get_log_entries()
            )
        )
        diag = ctl2.read_calibration_diag()
        self.assertEqual(diag["length"], 0)
        self.assertEqual(diag["slot0_valid"], 0)
        self.assertEqual(diag["slot1_valid"], 0)

    def test_window_startup_states_for_calibrated_uncalibrated_and_other_token(self):
        # Calibrated with saved Flash auto-loaded.
        mcu, generation = self.prepare_saved_flash(version=6)
        mcu.auto_load_flash = True
        mcu.reset()
        root, app = make_hidden_app(mcu)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertEqual(app.cal_status_vars["calibrated"].get(), "1")
        self.assertIn("Flash DIAG", app.cal_status_note_var.get())
        self.assertIn(f"generation={generation}", app.cal_status_note_var.get())
        self.assertFalse(app.btn_save_execute.instate(["disabled"]))
        self.assertFalse(app.btn_save_flash.instate(["disabled"]))
        app.update_diagnostics()
        self.assertIn("schema=1", app.diag_vars["flash"].get())
        self.assertIn(f"generation={generation}", app.diag_vars["flash"].get())
        app.on_close()

        # Uncalibrated/no saved record: execution and save-to-Flash disabled.
        mcu2 = MockMCU(auto_load_flash=False)
        root2, app2 = make_hidden_app(mcu2)
        self.addCleanup(make_app_cleanup(app2, root2))
        app2.connect_mock()
        self.assertTrue(app2.wait_idle(5))
        self.assertEqual(app2.cal_status_vars["calibrated"].get(), "0")
        self.assertTrue(app2.btn_save_execute.instate(["disabled"]))
        self.assertTrue(app2.btn_save_flash.instate(["disabled"]))
        self.assertTrue(
            any("calibrated=0" in line or "NO_SAVED" in line for line in app2._log_lines)
        )
        app2.on_close()

        # Board occupied by another client: SESSION_BUSY preserved, not bound.
        mcu3 = MockMCU(auto_load_flash=False)
        token_a = "AAAABBBBCCCCDDDD"
        tx = MockMcuTransport(mcu3)
        tx.write(
            __import__("tools.route_editor.protocol", fromlist=["encode_frame"]).encode_frame(
                token_a, 1, "OPEN", []
            )
        )
        self.assertEqual(mcu3.session_token, token_a)
        root3, app3 = make_hidden_app(mcu3)
        self.addCleanup(make_app_cleanup(app3, root3))
        app3.connect_mock()
        self.assertTrue(app3.wait_idle(5))
        self.assertFalse(app3.controller.bound)
        self.assertEqual(app3.controller.occupied_token, token_a)
        self.assertTrue(
            any("SESSION_BUSY" in line for line in app3._log_lines)
        )
        app3.on_close()


if __name__ == "__main__":
    unittest.main()
