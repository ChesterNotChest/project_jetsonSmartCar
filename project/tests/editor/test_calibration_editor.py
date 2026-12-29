import json
import os
from pathlib import Path
import sys
import tkinter as tk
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
from tools.route_editor.app import RouteEditorApp
from tools.route_editor.calibration import (
    Calibration,
    CalibrationValidationError,
    CalibrationWizard,
    build_upload_actions,
    compare_get_readback,
    default_wizard_dict,
    load_calibration,
    parse_get_test,
    suggest_counts_per_m,
    suggest_turn_scale,
)
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import (
    ZERO_SESSION,
    build_err,
    build_ok,
    encode_frame,
    parse_int,
)
from tools.route_editor.serial_client import MockTransport


class CalibrationValidationTests(TempEnvMixin, unittest.TestCase):
    def test_schema_field_ranges_mapping_signs_sha_and_date(self):
        self.assertTrue(make_calibration().validate() is None)
        cases = []
        data = make_calibration().to_dict(); data["format_version"] = 2
        cases.append((data, "BAD_VERSION", "format_version"))
        data = make_calibration().to_dict(); data["calibration_version"] = 0
        cases.append((data, "RANGE", "calibration_version"))
        data = make_calibration().to_dict(); data["date"] = "2026/06/01"
        cases.append((data, "TYPE", "date"))
        data = make_calibration().to_dict(); data["date"] = "2026-02-30"
        cases.append((data, "RANGE", "date"))
        data = make_calibration().to_dict(); data["ground"] = "  "
        cases.append((data, "TYPE", "ground"))
        data = make_calibration().to_dict(); del data["firmware_sha256"]
        cases.append((data, "BAD_FIELD", "firmware_sha256"))
        data = make_calibration().to_dict(); data["firmware_sha256"] = "xyz"
        cases.append((data, "TYPE", "firmware_sha256"))
        data = make_calibration().to_dict(); data["wheel_map"] = {"fl": 1, "fr": 1, "rl": 3, "rr": 4}
        cases.append((data, "RANGE", "wheel_map"))
        data = make_calibration().to_dict(); data["encoder_sign"]["fl"] = 2
        cases.append((data, "RANGE", "encoder_sign.fl"))
        data = make_calibration().to_dict(); data["motor_sign"]["rr"] = 0
        cases.append((data, "RANGE", "motor_sign.rr"))
        data = make_calibration().to_dict(); data["wheels"]["fl"]["counts_per_m"] = 99
        cases.append((data, "RANGE", "wheels.fl.counts_per_m"))
        data = make_calibration().to_dict(); data["wheels"]["fr"]["pwm_start"] = 199
        cases.append((data, "RANGE", "wheels.fr.pwm_start"))
        data = make_calibration().to_dict(); data["wheels"]["rl"]["pwm_deadzone"] = 300
        cases.append((data, "RANGE", "wheels.rl.pwm_deadzone"))
        data = make_calibration().to_dict(); data["wheels"]["rr"]["speed_deadzone_mm_s"] = 51
        cases.append((data, "RANGE", "wheels.rr.speed_deadzone_mm_s"))
        data = make_calibration().to_dict(); data["turn"]["forward_scale_permille"] = 799
        cases.append((data, "RANGE", "turn.forward_scale_permille"))
        data = make_calibration().to_dict(); data["turn"]["effective_track_mm"] = 49
        cases.append((data, "RANGE", "turn.effective_track_mm"))
        data = make_calibration().to_dict(); data["limits"]["max_speed_mm_s"] = 201
        cases.append((data, "RANGE", "limits.max_speed_mm_s"))
        data = make_calibration().to_dict(); data["limits"]["pwm_max"] = 150
        cases.append((data, "RANGE", "limits.pwm_max"))
        data = make_calibration().to_dict(); data["extra"] = 1
        cases.append((data, "BAD_FIELD", "extra"))
        data = make_calibration().to_dict(); data["wheel_map"]["fl"] = "1"
        cases.append((data, "TYPE", "wheel_map.fl"))
        for data, code, path in cases:
            with self.subTest(code=code, path=path):
                with self.assertRaises(CalibrationValidationError) as ctx:
                    Calibration.from_dict(data)
                self.assertEqual(ctx.exception.code, code)
                self.assertEqual(ctx.exception.path, path)

    def test_load_invalid_file_blocks_serial_and_reports_field(self):
        path = self.tmp_dir / "bad_cal.json"
        data = make_calibration().to_dict()
        del data["firmware_sha256"]
        path.write_text(json.dumps(data), encoding="utf-8")
        ctl, mcu, transport = self.make_controller(MockMCU(auto_load_flash=False))
        before = len(transport.tx_writes)
        with self.assertRaises(ControllerError) as ctx:
            ctl.load_calibration_file(path)
        self.assertEqual(ctx.exception.code, "BAD_FIELD")
        self.assertIn("firmware_sha256", ctx.exception.message)
        self.assertEqual(len(transport.tx_writes), before)
        bad_json = self.tmp_dir / "bad.json"
        bad_json.write_text("{oops", encoding="utf-8")
        with self.assertRaises(ControllerError) as ctx:
            ctl.load_calibration_file(bad_json)
        self.assertEqual(ctx.exception.code, "BAD_JSON")
        self.assertEqual(len(transport.tx_writes), before)

    def test_compare_get_readback_mismatch_paths(self):
        cal = make_calibration()
        payload = [
            "GET", "STATUS", str(cal.calibration_version), "1", "0", "0", "NONE"
        ]
        self.assertEqual(compare_get_readback(cal, ["STATUS"], payload), [])
        bad = list(payload)
        bad[6] = "WHEEL_NO_COUNT"
        mism = compare_get_readback(cal, ["STATUS"], bad)
        self.assertTrue(any(m["path"] == "fault" for m in mism))
        wheel_payload = [
            "GET", "WHEEL", "0", "4999", "200", "0", "0"
        ]
        mism = compare_get_readback(cal, ["WHEEL", 0], wheel_payload)
        self.assertEqual(mism[0]["path"], "wheels.fl.counts_per_m")
        self.assertEqual(mism[0]["expected"], "5000")
        self.assertEqual(mism[0]["actual"], "4999")


class CalibrationControllerTests(TempEnvMixin, unittest.TestCase):
    def connect(self, mcu=None, **kwargs):
        mcu = mcu or MockMCU(auto_load_flash=False)
        return self.make_controller(mcu, **kwargs)

    def test_upload_sequence_readback_check_and_flash_save(self):
        ctl, mcu, transport = self.connect()
        cal = make_calibration(
            calibration_version=3,
            turn={"forward_scale_permille": 1010, "effective_track_mm": 180, "scale_permille": 980},
        )
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(cal.to_json_text(), encoding="utf-8")
        ctl.load_calibration_file(cal_path)
        frames_before = len(transport.tx_writes)
        result = ctl.upload_calibration(cal, save_flash=True)
        self.assertTrue(result.success, result)
        self.assertEqual(result.calibrated, 1)
        self.assertEqual(result.complete, 1)
        self.assertEqual(result.verified_mask, 0)
        self.assertTrue(result.checked)
        self.assertTrue(result.flash_saved)
        self.assertIsNone(result.flash_error)
        self.assertEqual(result.mismatches, [])
        frames = [self.tx_decoded_one(raw) for raw in transport.tx_writes[frames_before:]]
        cal_actions = []
        for frame in frames:
            if frame.verb == "STATUS":
                continue
            self.assertEqual(frame.verb, "CALIBRATE")
            cal_actions.append((frame.fields[0], frame.fields[1:]))
        labels = [a[0] for a in cal_actions]
        expected_prefix = [
            "RESET", "SET_VERSION", "SET_MAP", "SET_SIGNS",
            "SET_WHEEL", "SET_WHEEL", "SET_WHEEL", "SET_WHEEL",
            "SET_TURN", "SET_LIMITS",
        ]
        self.assertEqual(len(labels), 21)
        self.assertEqual(labels[:10], expected_prefix)
        self.assertEqual(labels[10:19], ["GET"] * 9)
        self.assertEqual(labels[19], "CHECK")
        self.assertEqual(labels[20], "SAVE")
        self.assertEqual(cal_actions[1][1], ("3",))
        self.assertEqual(cal_actions[2][1], ("1", "3", "2", "4"))
        self.assertEqual(cal_actions[3][1], ("-1", "1", "1", "1", "-1", "-1", "1", "-1"))
        self.assertEqual(cal_actions[4][1], ("0", "5000", "200", "0", "0"))
        self.assertEqual(cal_actions[8][1], ("1010", "180", "980"))
        self.assertEqual(cal_actions[9][1], ("200", "4000"))
        self.assertEqual(cal_actions[10][1], ("STATUS",))
        self.assertEqual(cal_actions[11][1], ("MAP",))
        self.assertEqual(cal_actions[12][1], ("SIGNS",))
        self.assertEqual(cal_actions[13][1], ("WHEEL", "0"))
        self.assertEqual(cal_actions[16][1], ("WHEEL", "3"))
        self.assertEqual(cal_actions[17][1], ("TURN",))
        self.assertEqual(cal_actions[18][1], ("LIMITS",))
        self.assertEqual(cal_actions[19], ("CHECK", ()))
        self.assertEqual(cal_actions[20], ("SAVE", ()))
        # Check via direct state assertions.
        self.assertIsNotNone(mcu.flash)
        self.assertEqual(mcu.cal_calibrated, 1)
        self.assertEqual(mcu.cal["calibration_version"], 3)
        self.assertEqual(mcu.cal["turn"]["scale_permille"], 980)
        self.assertEqual(ctl.calibration_status.calibrated, 1)
        self.assertEqual(ctl.calibration_status.cal_ver, 3)
        self.assertTrue(
            any("GET" in e.message or "标定" in e.message for e in ctl.get_log_entries())
        )

    @staticmethod
    def tx_decoded_one(raw):
        from tools.route_editor.protocol import decode_frame

        return decode_frame(raw)

    def test_readback_mismatch_blocks_check_and_reports_path(self):
        class MismatchMCU(MockMCU):
            def _cal_get_payload(self, section, rest):
                payload = super()._cal_get_payload(section, rest)
                if section == "WHEEL" and list(rest) == ["2"]:
                    payload = list(payload)
                    payload[2] = payload[2] + 1  # counts_per_m mismatch
                return payload

        mcu = MismatchMCU(auto_load_flash=False)
        ctl, mcu, transport = self.connect(mcu)
        cal = make_calibration()
        result = ctl.upload_calibration(cal, save_flash=True)
        self.assertFalse(result.success)
        self.assertEqual(result.error, "READBACK_MISMATCH")
        self.assertEqual(result.calibrated, 0)
        self.assertFalse(result.checked)
        self.assertTrue(
            any(m["path"] == "wheels.rl.counts_per_m" for m in result.mismatches)
        )
        frames = [self.tx_decoded_one(raw) for raw in transport.tx_writes]
        check_frames = [
            f for f in frames
            if f.verb == "CALIBRATE" and f.fields[0] == "CHECK"
        ]
        save_frames = [
            f for f in frames
            if f.verb == "CALIBRATE" and f.fields[0] == "SAVE"
        ]
        self.assertEqual(check_frames, [])
        self.assertEqual(save_frames, [])
        self.assertIsNone(mcu.flash)
        self.assertEqual(mcu.cal_calibrated, 0)

    def test_check_returns_complete_zero_or_incomplete_error(self):
        class CheckZeroMCU(MockMCU):
            def _cmd_calibrate(self, frame, response_session):
                if frame.fields and frame.fields[0] == "CHECK":
                    return build_ok(
                        response_session, frame.request, "CALIBRATE",
                        ["CHECK", 0, 0, 0],
                    )
                return super()._cmd_calibrate(frame, response_session)

        ctl, mcu, transport = self.connect(CheckZeroMCU(auto_load_flash=False))
        result = ctl.upload_calibration(make_calibration(), save_flash=False)
        self.assertFalse(result.success)
        self.assertEqual(result.complete, 0)
        self.assertEqual(result.calibrated, 0)
        self.assertEqual(result.error, "INCOMPLETE")

        class CheckErrMCU(MockMCU):
            def _cmd_calibrate(self, frame, response_session):
                if frame.fields and frame.fields[0] == "CHECK":
                    return build_err(response_session, frame.request, "CALIBRATE", "INCOMPLETE")
                return super()._cmd_calibrate(frame, response_session)

        ctl2, mcu2, _ = self.connect(CheckErrMCU(auto_load_flash=False))
        result2 = ctl2.upload_calibration(make_calibration(), save_flash=False)
        self.assertFalse(result2.success)
        self.assertEqual(result2.error, "INCOMPLETE")

    def test_connect_uses_existing_board_calibration_without_upload(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl1, _, t1 = self.connect(mcu)
        cal = make_calibration(calibration_version=7)
        res = ctl1.upload_calibration(cal, save_flash=True)
        self.assertTrue(res.success)
        token = ctl1.session_token
        ctl1.disconnect()
        # New controller same state/power; board already calibrated.
        ctl2, _, _ = self.connect(mcu, connect=False)
        t2 = MockMcuTransport(mcu)
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl2.bound)
        self.assertEqual(ctl2.session_token, token)
        self.assertEqual(status.calibrated, 1)
        self.assertEqual(ctl2.calibration_status.calibrated, 1)
        self.assertEqual(ctl2.calibration_status.cal_ver, 7)
        frames = self.tx_decoded(t2)
        actions = [f.fields[0] for f in frames if f.verb == "CALIBRATE"]
        self.assertNotIn("RESET", actions)
        self.assertNotIn("SET_VERSION", actions)
        self.assertNotIn("SET_WHEEL", actions)
        self.assertNotIn("CHECK", actions)
        self.assertNotIn("SAVE", actions)
        self.assertNotIn("LOAD", actions)
        self.assertEqual(actions[:1], ["GET"])
        self.assertTrue(
            any("直接使用" in e.message for e in ctl2.get_log_entries())
        )

    def test_reset_with_flash_auto_load_and_explicit_load_defaults(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl1, _, _ = self.connect(mcu)
        cal = make_calibration(calibration_version=4)
        self.assertTrue(ctl1.upload_calibration(cal, save_flash=True).success)
        ctl1.disconnect()
        # Reset MCU; with auto_load_flash=True board reloads Flash on boot.
        mcu.auto_load_flash = True
        mcu.reset()
        ctl2, _, _ = self.connect(mcu, connect=False)
        t2 = MockMcuTransport(mcu)
        status = ctl2.connect_transport(t2, port_label="MOCK")
        self.assertEqual(status.calibrated, 1)
        self.assertEqual(ctl2.calibration_status.cal_ver, 4)
        actions = [f.fields[0] for f in self.tx_decoded(t2) if f.verb == "CALIBRATE"]
        self.assertNotIn("RESET", actions)
        self.assertNotIn("LOAD", actions)
        self.assertNotIn("CHECK", actions)
        ctl2.disconnect()

        # Reset MCU with no auto-load: controller issues CALIBRATE LOAD automatically.
        mcu.auto_load_flash = False
        mcu.reset()
        ctl3, _, _ = self.connect(
            mcu, connect=False, auto_load_flash_on_connect=True
        )
        t3 = MockMcuTransport(mcu)
        status3 = ctl3.connect_transport(t3, port_label="MOCK")
        self.assertEqual(status3.calibrated, 1)
        self.assertEqual(ctl3.calibration_status.calibrated, 1)
        actions3 = [f.fields[0] for f in self.tx_decoded(t3) if f.verb == "CALIBRATE"]
        self.assertIn("LOAD", actions3)
        self.assertNotIn("RESET", actions3)
        self.assertNotIn("SET_WHEEL", actions3)
        ctl3.disconnect()

        # Reset with Flash empty: LOAD returns INCOMPLETE, stays uncalibrated.
        mcu.flash = None
        mcu.reset()
        ctl4, _, t4 = self.connect(mcu, auto_load_flash_on_connect=True)
        self.assertEqual(ctl4.calibration_status.calibrated, 0)
        actions4 = [f.fields[0] for f in self.tx_decoded(t4) if f.verb == "CALIBRATE"]
        self.assertIn("LOAD", actions4)
        self.assertTrue(
            any("calibrated=0" in e.message or "未校准" in e.message for e in ctl4.get_log_entries())
        )
        # Upload + save; DEFAULTS resets RAM defaults only and keeps Flash.
        self.assertTrue(ctl4.upload_calibration(cal, save_flash=True).success)
        self.assertIsNotNone(mcu.flash)
        saved_flash_before = dict(mcu.flash)
        info = ctl4.calibration_defaults()
        self.assertEqual(info.calibrated, 0)
        self.assertEqual(info.complete, 0)
        self.assertIsNotNone(mcu.flash)
        self.assertEqual(
            mcu.flash.get("generation"), saved_flash_before.get("generation")
        )
        # Explicit SAVE requires complete/calibrated after defaults.
        with self.assertRaises(ControllerError) as ctx:
            ctl4.calibration_save()
        self.assertEqual(ctx.exception.code, "INCOMPLETE")
        self.assertTrue(ctl4.upload_calibration(cal, save_flash=False).success)
        saved = ctl4.calibration_save()
        self.assertEqual(saved["action"], "SAVE")
        self.assertIn("generation", saved)
        info = ctl4.calibration_load()
        self.assertEqual(info.calibrated, 1)
        diag = ctl4.read_calibration_diag()
        self.assertEqual(diag["schema"], 1)
        self.assertEqual(diag["length"], 126)
        self.assertGreaterEqual(diag["generation"], 1)
        self.assertIn(diag["slot"], (0, 1))
        self.assertRegex(diag["crc32"], r"^[0-9A-F]{8}$")
        self.assertEqual(diag["slot0_valid"], 1)

    def test_flash_io_errors_and_diag_payload(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, _ = self.connect(mcu)
        cal = make_calibration()
        self.assertTrue(ctl.upload_calibration(cal, save_flash=False).success)
        # Empty Flash LOAD returns NO_SAVED.
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_load()
        self.assertEqual(ctx.exception.code, "NO_SAVED")
        diag = ctl.read_calibration_diag()
        self.assertEqual(diag["length"], 0)
        self.assertEqual(diag["generation"], 0)
        self.assertEqual(diag["slot"], -1)
        self.assertEqual(diag["slot0_valid"], 0)
        self.assertEqual(diag["slot1_valid"], 0)
        self.assertEqual(diag["calibrated"], 1)
        # SAVE success gives generation and calibrated, DIAG reflects it.
        saved = ctl.calibration_save()
        self.assertEqual(saved["generation"], 1)
        self.assertEqual(saved["calibrated"], 1)
        diag = ctl.read_calibration_diag()
        self.assertEqual(diag["length"], 126)
        self.assertEqual(diag["generation"], 1)
        self.assertEqual(diag["slot"], 0)
        self.assertEqual(diag["slot0_valid"], 1)
        self.assertEqual(diag["slot1_valid"], 0)
        # Identical SAVE does not rewrite or bump generation.
        saved_again = ctl.calibration_save()
        self.assertEqual(saved_again["generation"], 1)
        self.assertEqual(mcu.flash["slot"], 0)
        # Different calibration increments generation and alternates slot.
        cal2 = make_calibration(calibration_version=9)
        self.assertTrue(ctl.upload_calibration(cal2, save_flash=True).success)
        diag = ctl.read_calibration_diag()
        self.assertEqual(diag["generation"], 2)
        self.assertEqual(diag["slot"], 1)
        self.assertEqual(diag["slot0_valid"], 1)
        self.assertEqual(diag["slot1_valid"], 1)
        # Injected FLASH_IO on SAVE keeps old Flash page intact.
        old_flash = dict(mcu.flash)
        mcu.faults.flash_save_error = "FLASH_IO"
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_save()
        self.assertEqual(ctx.exception.code, "FLASH_IO")
        self.assertEqual(mcu.flash["generation"], old_flash["generation"])
        mcu.faults.flash_save_error = None
        mcu.faults.flash_load_error = "FLASH_IO"
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_load()
        self.assertEqual(ctx.exception.code, "FLASH_IO")
        mcu.faults.flash_load_error = None
        # SAVE refuses while a route mission is active.
        self.assertTrue(ctl.upload_calibration(cal, save_flash=False).success)
        ctl.execute_route(self.tmp_dir / "r.json", make_route())
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_save()
        self.assertEqual(ctx.exception.code, "BUSY")

    def test_bench_actions_test_fault_clear_fault_and_busy(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl, _, transport = self.connect(mcu)
        cal = make_calibration()
        self.assertTrue(ctl.upload_calibration(cal, save_flash=False).success)
        # RAW selected wheel 1.
        start = ctl.calibration_start_test("RAW", [1, 200, 200])
        self.assertTrue(start["accepted"])
        self.assertEqual(start["duration_ms"], 200)
        mid = ctl.calibration_get_test()
        self.assertEqual(mid.state, "RUNNING")
        mcu.advance(100)
        mid = ctl.calibration_get_test()
        self.assertEqual(mid.state, "RUNNING")
        self.assertEqual(mid.elapsed_ms, 100)
        mcu.advance(100)
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "COMPLETED")
        self.assertEqual(done.test_action, "RAW")
        self.assertEqual(done.wheel, 1)
        self.assertNotEqual(done.enc_fr, 0)
        self.assertEqual(done.enc_fl, 0)
        self.assertEqual(ctl.calibration_status.verified_mask & (1 << 1), 1 << 1)
        # STRAIGHT_DISTANCE closed loop.
        start = ctl.calibration_start_test("STRAIGHT_DISTANCE", [500, 100])
        self.assertEqual(start["duration_ms"], 15000)
        mcu.advance(5000)
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "COMPLETED")
        self.assertEqual(done.distance_mm, 500)
        self.assertTrue(all(v > 0 for v in (done.enc_fl, done.enc_fr, done.enc_rl, done.enc_rr)))
        self.assertEqual(ctl.calibration_status.verified_mask, 0x0F)
        # TURN_ANGLE positive and negative directions.
        start = ctl.calibration_start_test("TURN_ANGLE", [90000, 20000])
        self.assertEqual(start["duration_ms"], 13500)
        mcu.advance(4500)
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "COMPLETED")
        self.assertEqual(done.heading_delta_mdeg, 90000)
        self.assertGreater(done.enc_fr, 0)
        self.assertLess(done.enc_fl, 0)
        start = ctl.calibration_start_test("TURN_ANGLE", [-30000, 10000])
        mcu.advance(3000)
        done = ctl.calibration_get_test()
        self.assertEqual(done.heading_delta_mdeg, -30000)
        self.assertLess(done.enc_fr, 0)
        self.assertGreater(done.enc_fl, 0)
        # Ranges / bad fields.
        for action, args, code in [
            ("RAW", [0, 100, 200], "RANGE"),
            ("RAW", [0, 200, 10], "RANGE"),
            ("STRAIGHT_DISTANCE", [40, 100], "RANGE"),
            ("TURN_ANGLE", [0, 20000], "RANGE"),
            ("TURN_ANGLE", [90000, 100], "RANGE"),
            ("RAW", [0, 200], "BAD_FRAME"),
        ]:
            with self.subTest(action=action, args=args):
                with self.assertRaises(ControllerError) as ctx:
                    ctl.calibration_start_test(action, args)
                self.assertEqual(ctx.exception.code, code)
        # WHEEL_NO_COUNT fault after 500ms latches fault, clears mask/calibrated.
        mcu.faults.test_fault_mode = "WHEEL_NO_COUNT"
        ctl.calibration_start_test("RAW", [0, 200, 1000])
        mcu.advance(500)
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "FAULT")
        self.assertEqual(done.fault, "WHEEL_NO_COUNT")
        self.assertEqual(ctl.calibration_status.fault, "WHEEL_NO_COUNT")
        self.assertEqual(ctl.calibration_status.calibrated, 0)
        self.assertEqual(ctl.calibration_status.verified_mask, 0)
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_start_test("RAW", [0, 200, 200])
        self.assertEqual(ctx.exception.code, "FAULT")
        cleared = ctl.calibration_clear_fault()
        self.assertIsNotNone(cleared["check"])
        self.assertEqual(cleared["check"]["calibrated"], 1)
        self.assertEqual(ctl.calibration_status.calibrated, 1)
        # TEST_TIMEOUT injection.
        mcu.faults.test_fault_mode = "TEST_TIMEOUT"
        ctl.calibration_start_test("STRAIGHT_DISTANCE", [200, 100])
        mcu.advance(6000)
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "FAULT")
        self.assertEqual(done.fault, "TEST_TIMEOUT")
        # STOP mid-test.
        mcu.faults.test_fault_mode = None
        ctl.calibration_start_test("TURN", [20000, 1500])
        mcu.advance(100)
        ctl.calibration_stop_test()
        done = ctl.calibration_get_test()
        self.assertEqual(done.state, "ABORTED")
        self.assertEqual(done.fault, "STOPPED")
        # BUSY while mission is active.
        ctl.execute_route(self.tmp_dir / "r.json", make_route())
        with self.assertRaises(ControllerError) as ctx:
            ctl.calibration_start_test("RAW", [0, 200, 200])
        self.assertEqual(ctx.exception.code, "BUSY")
        with self.assertRaises(ControllerError) as ctx:
            ctl.upload_calibration(cal, save_flash=False)
        self.assertEqual(ctx.exception.code, "BUSY")

    def test_wizard_model_and_suggestions(self):
        wizard = CalibrationWizard()
        self.assertEqual(wizard.validate().calibration_version, 1)
        wizard.set_value("wheels.fl.counts_per_m", 5000)
        self.assertEqual(wizard.to_dict()["wheels"]["fl"]["counts_per_m"], 5000)
        with self.assertRaises(CalibrationValidationError):
            wizard.set_value("no.such.path", 1)
        self.assertEqual(suggest_counts_per_m(5000, 900, 1000), 4500)
        self.assertEqual(suggest_counts_per_m(100, 1, 100000), 100)  # clamped low
        self.assertEqual(suggest_counts_per_m(200000, 100000, 1), 200000)  # clamped high
        # Underturn (measured < estimated) increases scale; overturn decreases.
        self.assertEqual(suggest_turn_scale(1000, 90000, 85000), 1059)
        self.assertEqual(suggest_turn_scale(1000, 85000, 90000), 944)
        self.assertEqual(suggest_turn_scale(1000, -90000, -85000), 1059)
        self.assertEqual(suggest_turn_scale(1000, -85000, -90000), 944)
        self.assertEqual(suggest_turn_scale(1000, 90000, 30000), 1500)  # clamped high
        self.assertEqual(suggest_turn_scale(1000, 30000, 90000), 500)  # clamped low
        for estimated, measured in ((0, 90000), (90000, 0), (90000, -90000)):
            with self.subTest(estimated=estimated, measured=measured):
                with self.assertRaises(ValueError):
                    suggest_turn_scale(1000, estimated, measured)
        self.assertEqual(wizard.apply_distance_suggestion(900, 1000), 4500)
        self.assertEqual(wizard.apply_turn_suggestion(85000, 90000), 944)
        self.assertEqual(len(wizard.measurement_records), 2)

    def test_suggest_turn_scale_matches_independent_physical_reference(self):
        # Independent geometric model from firmware:
        # - fill_turn_targets wheel speed difference ∝ target_rate * track_eff * scale
        # - odometry estimated heading divides by track_eff * scale, so
        #   estimated heading ≈ requested target independent of scale
        # - physical heading on the floor = wheel_diff / actual_track ∝ scale
        def physical_heading_mdeg(
            scale_permille: int,
            estimated_mdeg: int,
            *,
            effective_track_mm: int = 200,
            actual_track_mm: int = 240,
        ) -> int:
            wheel_diff_units = (
                estimated_mdeg * effective_track_mm * scale_permille / 1000.0
            )
            return int(round(wheel_diff_units / actual_track_mm))

        estimated = 90000
        old_scale = 1000
        # Actual track 240mm > effective 200mm -> underturn at scale=1000.
        measured = physical_heading_mdeg(old_scale, estimated)
        self.assertLess(measured, estimated)
        new_scale = suggest_turn_scale(old_scale, estimated, measured)
        self.assertGreater(new_scale, old_scale)
        self.assertEqual(physical_heading_mdeg(new_scale, estimated), estimated)

        # Actual track 160mm < effective 200mm -> overturn at scale=1000.
        measured_over = physical_heading_mdeg(
            old_scale, estimated, actual_track_mm=160
        )
        self.assertGreater(measured_over, estimated)
        new_over = suggest_turn_scale(old_scale, estimated, measured_over)
        self.assertLess(new_over, old_scale)
        self.assertEqual(
            physical_heading_mdeg(new_over, estimated, actual_track_mm=160),
            estimated,
        )

    def test_ui_wizard_apply_tests_save_check_flash(self):
        root, app = make_hidden_app(MockMCU(auto_load_flash=False))
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        # Apply default wizard parameters without CHECK.
        app.calibration_wizard = CalibrationWizard()
        for path, var in app.wizard_vars.items():
            val = app.calibration_wizard.to_dict()
            for part in path.split("."):
                val = val[part]
            var.set(str(val))
        app.wizard_apply_parameters()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error)
        self.assertEqual(app.controller.calibration_status.complete, 1)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0)
        mcu = app.mock_mcu
        # Four wheel WHEEL tests (cancel async polling by bumping generation).
        for idx, wheel in enumerate(("fl", "fr", "rl", "rr")):
            app.test_wheel_var.set(wheel)
            app.wizard_test_wheel()
            self.assertTrue(app.wait_idle(5))
            app._test_poll_generation += 1
            mcu.advance(900)
            app.controller.calibration_get_test()
        # Straight and turn tests.
        app.wizard_test_straight()
        self.assertTrue(app.wait_idle(5))
        app._test_poll_generation += 1
        mcu.advance(6000)
        test = app.controller.calibration_get_test()
        self.assertEqual(test.distance_mm, 500)
        app.update_test_ui(test)
        self.assertEqual(test.state, "COMPLETED")
        # Suggestions from straight measurement update wizard counts_per_m.
        app.wizard_measured_distance_var.set("550")
        app.wizard_apply_distance_measurement()
        self.assertEqual(
            int(app.wizard_vars["wheels.fl.counts_per_m"].get()),
            4545,
        )
        # Turn test.
        app.wizard_test_turn()
        self.assertTrue(app.wait_idle(5))
        app._test_poll_generation += 1
        mcu.advance(5000)
        test = app.controller.calibration_get_test()
        self.assertEqual(test.heading_delta_mdeg, 90000)
        app.update_test_ui(test)
        self.assertEqual(app.controller.calibration_status.verified_mask, 0x0F)
        app.wizard_measured_angle_var.set("85000")
        app.wizard_apply_turn_measurement()
        # Underturn (estimated 90000, measured 85000) increases turn_scale.
        self.assertEqual(app.wizard_vars["turn.scale_permille"].get(), "1059")
        self.assertEqual(app.wizard_vars["wheels.fl.counts_per_m"].get(), "4545")
        out_path = self.tmp_dir / "wizard_cal.json"
        app.ask_save_calibration_path = lambda: str(out_path)
        # Directly finish after suggestion updates: no manual re-apply/reset.
        transport = app.controller.client.transport
        frame_count_before = len(self.tx_decoded(transport))
        app.wizard_finish()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        self.assertTrue(out_path.exists())
        saved = load_calibration(out_path)
        self.assertEqual(saved.format_version, 1)
        # Local JSON, MCU RAM and Flash all hold the corrected final values.
        for wheel in ("fl", "fr", "rl", "rr"):
            self.assertEqual(saved.wheels[wheel]["counts_per_m"], 4545)
            self.assertEqual(mcu.cal["wheels"][wheel]["counts_per_m"], 4545)
            self.assertEqual(
                mcu.flash["cal"]["wheels"][wheel]["counts_per_m"], 4545
            )
        self.assertEqual(saved.turn["scale_permille"], 1059)
        self.assertEqual(mcu.cal["turn"]["scale_permille"], 1059)
        self.assertEqual(mcu.flash["cal"]["turn"]["scale_permille"], 1059)
        self.assertEqual(app.controller.calibration_status.calibrated, 1)
        # SET_* cleared verified_mask per firmware contract; CHECK judged full params.
        self.assertEqual(app.controller.calibration_status.verified_mask, 0)
        self.assertEqual(mcu.cal_calibrated, 1)
        self.assertEqual(mcu.cal_verified_mask, 0)
        # First-run measurement history and last bench test record preserved.
        self.assertEqual(len(app.calibration_wizard.measurement_records), 2)
        self.assertEqual(mcu.test.test_action, "TURN_ANGLE")
        self.assertEqual(mcu.test.state, "COMPLETED")
        self.assertEqual(mcu.flash["test"]["test_action"], "TURN_ANGLE")
        self.assertEqual(mcu.flash["test"]["state"], "COMPLETED")
        self.assertTrue(
            any("首次向导测量记录#1 STRAIGHT_DISTANCE" in line for line in app._log_lines)
        )
        self.assertTrue(
            any("首次向导测量记录#2 TURN_ANGLE" in line for line in app._log_lines)
        )
        self.assertTrue(
            any("向导完成" in line and "JSON/RAM/Flash 一致" in line for line in app._log_lines)
        )
        # Strict protocol regression: probe GET*9, then SET_* final params
        # (no RESET) + GET*9 + CHECK + SAVE in that exact order.
        frames = self.tx_decoded(transport)[frame_count_before:]
        cal_actions = [
            (frame.fields[0], tuple(frame.fields[1:]))
            for frame in frames
            if frame.verb == "CALIBRATE"
        ]
        labels = [action for action, _ in cal_actions]
        self.assertNotIn("RESET", labels)
        first_set = labels.index("SET_VERSION")
        self.assertEqual(labels[:first_set], ["GET"] * 9)
        expected_tail = (
            ["SET_VERSION", "SET_MAP", "SET_SIGNS"]
            + ["SET_WHEEL"] * 4
            + ["SET_TURN", "SET_LIMITS"]
            + ["GET"] * 9
            + ["CHECK", "SAVE"]
        )
        self.assertEqual(labels[first_set:], expected_tail)
        set_wheels = [
            args for action, args in cal_actions if action == "SET_WHEEL"
        ]
        self.assertEqual([args[1] for args in set_wheels], ["4545"] * 4)
        set_turn = [args for action, args in cal_actions if action == "SET_TURN"]
        self.assertEqual(set_turn, [("1000", "200", "1059")])

    def test_wizard_finish_readback_mismatch_blocks_flash_and_json(self):
        class MismatchAfterSetMCU(MockMCU):
            def _cmd_calibrate(self, frame, response_session):
                reply = super()._cmd_calibrate(frame, response_session)
                if frame.fields and frame.fields[0] == "SET_TURN":
                    self._corrupt_turn_readback = True
                return reply

            def _cal_get_payload(self, section, rest):
                payload = super()._cal_get_payload(section, rest)
                if (
                    section == "TURN"
                    and getattr(self, "_corrupt_turn_readback", False)
                ):
                    payload = list(payload)
                    payload[3] = int(payload[3]) + 1
                return payload

        mcu = MismatchAfterSetMCU(auto_load_flash=False)
        root, app = make_hidden_app(mcu, auto_confirm=False)
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        self.assertTrue(app.wait_idle(5))
        app.wizard_apply_parameters()
        self.assertTrue(app.wait_idle(5))
        self.assertIsNone(app.last_error, app.last_error)
        from tools.route_editor.controller import TestStatus

        app.controller.last_test = TestStatus(
            state="COMPLETED",
            test_action="TURN_ANGLE",
            heading_delta_mdeg=90000,
        )
        app.wizard_measured_angle_var.set("85000")
        app.wizard_apply_turn_measurement()
        out_path = self.tmp_dir / "mismatch_wizard.json"
        app.ask_save_calibration_path = lambda: str(out_path)
        app.wizard_finish()
        self.assertTrue(app.wait_idle(5))
        self.assertIn("READBACK_MISMATCH", app.last_error or "")
        self.assertFalse(out_path.exists())
        self.assertIsNone(mcu.flash)
        transport = app.controller.client.transport
        labels = [
            frame.fields[0]
            for frame in self.tx_decoded(transport)
            if frame.verb == "CALIBRATE"
        ]
        self.assertNotIn("CHECK", labels)
        self.assertNotIn("SAVE", labels)

    def test_ui_load_and_upload_calibration_mismatch_display(self):
        class MismatchMCU(MockMCU):
            def _cal_get_payload(self, section, rest):
                payload = super()._cal_get_payload(section, rest)
                if section == "MAP":
                    return ["MAP", 4, 3, 2, 1]
                return payload

        root, app = make_hidden_app(MismatchMCU(auto_load_flash=False))
        self.addCleanup(make_app_cleanup(app, root))
        app.connect_mock()
        app.wait_idle(5)
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        self.assertTrue(app.load_calibration_from_path(cal_path))
        app.upload_loaded_calibration(save_flash=False, run_check=True)
        app.wait_idle(5)
        self.assertIsNotNone(app.controller.last_calibration_upload)
        err = app.controller.last_calibration_upload
        self.assertEqual(err.error, "READBACK_MISMATCH")
        self.assertTrue(err.mismatches)
        text = app.cal_mismatch_text.get("1.0", "end")
        self.assertIn("wheel_map", text)
        self.assertEqual(app.controller.calibration_status.calibrated, 0)
        # Execution blocked after mismatch.
        app.route = make_route()
        app.controller.set_route(app.route)
        app.save_and_execute(self.tmp_dir / "route.json", skip_confirm=True)
        app.wait_idle(5)
        self.assertIn("NOT_CALIBRATED", (app.last_error or "") + json.dumps(
            [e.message for e in app.controller.get_log_entries()]
        ))


if __name__ == "__main__":
    unittest.main()
