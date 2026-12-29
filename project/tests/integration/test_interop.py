"""Real C protocol/mission core <-> Python SerialClient pipe integration tests.

The C child (build_pipe_mcu) links real protocol_codec.c, route_service.c,
protocol_port.c, route_store.c, result_store.c, polyline_mission.c,
calibration.c, calibration_persist.c and flash_store.c.  Only the hardware/HAL
boundary is virtual.  Python drives the real tools/route_editor/serial_client.py
over process pipes, and uses the real protocol/calibration/route_model parsers.
"""
from __future__ import annotations

import json
import re
import tempfile
import time
import unittest
from pathlib import Path

from interop_helpers import (
    McuSession,
    corrupt_both_flash_slots,
    make_calibration,
    make_line_route,
    write_run_state,
)
from route_editor.controller import (
    EditorController,
    ResultSummary,
    SampleRecord,
    TracePoint,
)
from route_editor.calibration import Calibration, build_upload_actions
from route_editor.protocol import ZERO_SESSION
from route_editor.run_state import RunStateStore


class InteropBase(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="route_car_interop_")
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.flash = self.tmp / "flash.bin"
        self.sessions: list[McuSession] = []

    def tearDown(self) -> None:
        for session in self.sessions:
            session.close()

    def start(self, env=None, *, handshake=True, token=None) -> McuSession:
        session = McuSession(self.flash, env=env)
        self.sessions.append(session)
        session.start(handshake=handshake, token=token)
        return session


class HandshakeAndCalibrationTests(InteropBase):
    def test_stall_mask_is_read_only(self) -> None:
        session = self.start()
        before = session.must_ok("STATUS").response.fields
        reply = session.must_ok("CALIBRATE", ["GET", "STALL"]).response
        self.assertEqual(reply.fields, ("CALIBRATE", "GET", "STALL", "0"))
        self.assertEqual(session.must_ok("STATUS").response.fields, before)

    def test_handshake_status_open_and_request_idempotency(self) -> None:
        session = self.start(handshake=False)
        zero_rid = session.alloc_request()
        zero = session.call(
            "STATUS", session=ZERO_SESSION, expected_session=None,
            request_id=zero_rid,
        ).response
        self.assertIsNotNone(zero)
        self.assertEqual(zero.session, ZERO_SESSION)
        self.assertEqual(
            zero.fields,
            ("STATUS", "idle", "0", "0", "-1", "0", "NONE", "0"),
        )

        token = "1122334455667788"
        open_rid = session.alloc_request()
        opened = session.call(
            "OPEN", session=token, expected_session=token,
            request_id=open_rid,
        ).response
        self.assertIsNotNone(opened)
        self.assertTrue(opened.is_ok, opened)
        self.assertEqual(opened.session, token)
        self.assertEqual(opened.fields, ("OPEN", "idle", "0", "0", "0"))
        session.token = token

        # Same request id + identical input returns cached response.
        repeated = session.call(
            "OPEN", session=token, expected_session=token,
            request_id=open_rid,
        ).response
        self.assertEqual(repeated.raw, opened.raw)

        # Same request id + different input conflicts.
        conflict = session.call(
            "STATUS", session=token, expected_session=token,
            request_id=open_rid,
        ).response
        self.assertIsNotNone(conflict)
        self.assertEqual(conflict.fields, ("STATUS", "REQUEST_CONFLICT"))

        # Empty Flash LOAD maps to NO_SAVED (contract), not INCOMPLETE.
        load_empty = session.call("CALIBRATE", ["LOAD"]).response
        self.assertIsNotNone(load_empty)
        self.assertEqual(load_empty.fields, ("CALIBRATE", "NO_SAVED"))

    def test_calibration_save_diag_defaults_restart_load(self) -> None:
        session = self.start()
        cal = make_calibration(version=7, counts_per_m=6000)
        session.upload_calibration(cal)

        status = session.must_ok("CALIBRATE", ["GET", "STATUS"]).response
        self.assertEqual(
            status.fields,
            ("CALIBRATE", "GET", "STATUS", "7", "1", "1", "0", "NONE"),
        )
        check = session.must_ok("CALIBRATE", ["CHECK"]).response
        self.assertEqual(check.fields, ("CALIBRATE", "CHECK", "1", "1", "0"))

        diag0 = session.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(
            diag0.fields,
            (
                "CALIBRATE", "DIAG", "1", "0", "0", "-1", "00000000",
                "0", "0", "7", "1", "1", "0", "NONE",
            ),
        )

        save_rid = session.alloc_request()
        saved = session.call(
            "CALIBRATE", ["SAVE"], request_id=save_rid
        ).response
        self.assertEqual(saved.fields, ("CALIBRATE", "SAVE", "1", "1"))
        flash_after_save = self.flash.read_bytes()
        self.assertEqual(len(flash_after_save), 4096)
        self.assertEqual(flash_after_save[:8], bytes.fromhex("4643435201000000"))

        diag1 = session.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag1.fields[2:6], ("1", "126", "1", "0"))
        self.assertRegex(diag1.fields[6], r"^[0-9A-F]{8}$")
        self.assertEqual(diag1.fields[7:10], ("1", "0", "7"))
        self.assertEqual(diag1.fields[10:], ("1", "1", "0", "NONE"))

        # Exact retry returns cached response; new request with identical data is
        # idempotent and does not erase/program Flash again.
        retried = session.call(
            "CALIBRATE", ["SAVE"], request_id=save_rid
        ).response
        self.assertEqual(retried.raw, saved.raw)
        self.assertEqual(self.flash.read_bytes(), flash_after_save)
        saved_again = session.must_ok("CALIBRATE", ["SAVE"]).response
        self.assertEqual(saved_again.fields, ("CALIBRATE", "SAVE", "1", "1"))
        self.assertEqual(self.flash.read_bytes(), flash_after_save)

        # A changed calibration writes the alternate page and bumps generation.
        cal2 = make_calibration(version=8, counts_per_m=6200)
        session.upload_calibration(cal2)
        saved2 = session.must_ok("CALIBRATE", ["SAVE"]).response
        self.assertEqual(saved2.fields, ("CALIBRATE", "SAVE", "2", "1"))
        diag2 = session.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag2.fields[2:6], ("1", "126", "2", "1"))
        self.assertEqual(diag2.fields[7:9], ("1", "1"))
        self.assertEqual(diag2.fields[9], "8")

        # DEFAULTS is RAM-only, responds DEFAULTS|0 and must not touch Flash.
        flash_before_defaults = self.flash.read_bytes()
        defaults = session.must_ok("CALIBRATE", ["DEFAULTS"]).response
        self.assertEqual(defaults.fields, ("CALIBRATE", "DEFAULTS", "0"))
        self.assertEqual(self.flash.read_bytes(), flash_before_defaults)
        status_defaults = session.must_ok("CALIBRATE", ["GET", "STATUS"]).response
        self.assertEqual(
            status_defaults.fields,
            ("CALIBRATE", "GET", "STATUS", "0", "0", "0", "0", "NONE"),
        )
        wheel_defaults = session.must_ok("CALIBRATE", ["GET", "WHEEL", "0"]).response
        self.assertEqual(wheel_defaults.fields[4], "5000")

        loaded = session.must_ok("CALIBRATE", ["LOAD"]).response
        self.assertEqual(loaded.fields, ("CALIBRATE", "LOAD", "2", "1"))
        status_loaded = session.must_ok("CALIBRATE", ["GET", "STATUS"]).response
        self.assertEqual(
            status_loaded.fields,
            ("CALIBRATE", "GET", "STATUS", "8", "1", "1", "0", "NONE"),
        )
        wheel_loaded = session.must_ok("CALIBRATE", ["GET", "WHEEL", "0"]).response
        self.assertEqual(wheel_loaded.fields[4], "6200")

        # Restart (new process, same Flash file) auto-loads before any LOAD.
        session.restart(token="2233445566778899")
        zero = session.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertIsNotNone(zero)
        self.assertEqual(zero.fields[-1], "1")
        self.assertEqual(
            session.must_ok("CALIBRATE", ["GET", "STATUS"]).response.fields[3:],
            ("8", "1", "1", "0", "NONE"),
        )
        self.assertEqual(
            session.must_ok("CALIBRATE", ["GET", "WHEEL", "0"]).response.fields[4],
            "6200",
        )
        diag_restart = session.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag_restart.fields[2:6], ("1", "126", "2", "1"))

    def test_corrupt_newest_slot_falls_back_to_old_slot(self) -> None:
        session = self.start()
        cal1 = make_calibration(version=7, counts_per_m=6000)
        session.upload_calibration(cal1)
        session.must_ok("CALIBRATE", ["SAVE"])
        cal2 = make_calibration(version=8, counts_per_m=6200)
        session.upload_calibration(cal2)
        session.must_ok("CALIBRATE", ["SAVE"])
        session.close()

        data = bytearray(self.flash.read_bytes())
        data[2048 + 30] ^= 0x01  # corrupt newest payload CRC
        self.flash.write_bytes(data)

        session2 = self.start(token="2233445566778899")
        zero = session2.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertEqual(zero.fields[-1], "1")
        self.assertEqual(
            session2.must_ok("CALIBRATE", ["GET", "STATUS"]).response.fields[3:],
            ("7", "1", "1", "0", "NONE"),
        )
        diag = session2.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag.fields[4:6], ("1", "0"))
        self.assertEqual(diag.fields[7:9], ("1", "0"))

    def test_flash_write_failure_returns_flash_io_and_keeps_old_slot(self) -> None:
        session = self.start()
        cal1 = make_calibration(version=7, counts_per_m=6000)
        session.upload_calibration(cal1)
        self.assertEqual(
            session.must_ok("CALIBRATE", ["SAVE"]).response.fields[2:],
            ("1", "1"),
        )
        session.close()

        session2 = McuSession(self.flash, env={"PIPE_MCU_FLASH_FAIL_AT": "1"})
        self.sessions.append(session2)
        session2.start()
        zero = session2.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertEqual(zero.fields[-1], "1")
        self.assertEqual(
            session2.must_ok("CALIBRATE", ["SET_VERSION", "8"]).response.fields[0],
            "CALIBRATE",
        )
        self.assertTrue(session2.must_ok("CALIBRATE", ["CHECK"]).response.is_ok)
        failed = session2.call("CALIBRATE", ["SAVE"]).response
        self.assertEqual(failed.fields, ("CALIBRATE", "FLASH_IO"))
        diag = session2.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag.fields[4:6], ("1", "0"))
        self.assertEqual(diag.fields[7:10], ("1", "0", "8"))
        session2.close()

        # New process without injected failure still boots the old slot 0.
        session3 = self.start(token="2233445566778899")
        zero3 = session3.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertEqual(zero3.fields[-1], "1")
        self.assertEqual(
            session3.must_ok("CALIBRATE", ["GET", "STATUS"]).response.fields[3:],
            ("7", "1", "1", "0", "NONE"),
        )
        self.assertEqual(
            session3.must_ok("CALIBRATE", ["GET", "WHEEL", "0"]).response.fields[4],
            "6000",
        )

    def test_wheel_busy_blocks_save_load_defaults_but_not_diag(self) -> None:
        session = self.start()
        session.upload_calibration(make_calibration())
        session.must_ok("CALIBRATE", ["SAVE"])
        session.close()

        busy = McuSession(self.flash, env={"PIPE_MCU_WHEEL_BUSY": "1"})
        self.sessions.append(busy)
        busy.start(token="2233445566778899")
        for action in ("SAVE", "LOAD", "DEFAULTS"):
            response = busy.call("CALIBRATE", [action]).response
            self.assertIsNotNone(response)
            self.assertEqual(response.fields, ("CALIBRATE", "BUSY"), action)
        diag = busy.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag.fields[0], "CALIBRATE")
        self.assertEqual(diag.fields[1], "DIAG")

    def test_motion_control_calibrate_flows_for_save_load_defaults(self) -> None:
        # Verify Python calibration parser and compare_get_readback helpers
        # accept every C GET response in the upload sequence.
        from route_editor.calibration import compare_get_readback

        session = self.start()
        cal = make_calibration(version=9, counts_per_m=6500)
        for action in build_upload_actions(cal):
            frame = session.must_ok("CALIBRATE", action.fields).response
            if action.action == "GET":
                # frame.fields = ("CALIBRATE","GET",section,...)
                payload = ("GET", *frame.fields[2:])
                mismatches = compare_get_readback(cal, action.args, payload)
                self.assertEqual(mismatches, [], (action.args, frame))


class MissionFlowTests(InteropBase):
    def _ready_session(self) -> McuSession:
        session = self.start()
        session.upload_calibration(make_calibration(version=7, counts_per_m=6000))
        return session

    def test_route_execute_result_pagination_and_stop(self) -> None:
        session = self._ready_session()
        route = make_line_route(end_y=120, speed=100, sample_final=True)
        session.commit_route(route, 1)

        exec_rid = session.alloc_request()
        executed = session.call(
            "EXECUTE", [1, 1], request_id=exec_rid
        ).response
        self.assertEqual(
            executed.fields, ("EXECUTE", "1", "1", "countdown", "2000")
        )
        # Retry with the same request id returns current state/countdown for
        # the same run, not a new run.
        duplicate = session.call(
            "EXECUTE", [1, 1], request_id=exec_rid
        ).response
        self.assertEqual(duplicate.fields[:4], ("EXECUTE", "1", "1", "countdown"))
        self.assertLessEqual(int(duplicate.fields[4]), 2000)
        self.assertGreater(int(duplicate.fields[4]), 0)

        terminal = session.wait_state({"completed", "fault", "cancelled"})
        self.assertEqual(terminal.fields[1], "completed")
        self.assertEqual(terminal.fields[2], "1")
        self.assertEqual(terminal.fields[3], "1")

        summary_frames = session.result_frames(1, "SUMMARY", 0, 1)
        self.assertEqual(len(summary_frames), 2)
        item = summary_frames[0]
        self.assertEqual(item.fields[:5], ("RESULT", "1", "SUMMARY", "ITEM", "0"))
        summary = ResultSummary.from_fields(item.fields[5:])
        self.assertEqual(summary.state, "completed")
        self.assertEqual(summary.fault, "NONE")
        self.assertEqual(summary.reached_count, 2)
        self.assertEqual(summary.sample_count, 1)
        self.assertGreaterEqual(summary.trace_count, 2)
        self.assertEqual(summary.calibration_version, 7)
        end = summary_frames[1]
        self.assertEqual(end.fields[3:], ("END", "1", "1"))

        sample_frames = session.result_frames(1, "SAMPLES", 0, 8)
        self.assertEqual(sample_frames[-1].fields[3], "END")
        samples = [
            SampleRecord.from_fields(f.fields[5:])
            for f in sample_frames
            if f.fields[3] == "ITEM"
        ]
        self.assertEqual(len(samples), 1)
        self.assertEqual(samples[0].point_index, 1)
        self.assertEqual(samples[0].gas_adc, 2048)
        self.assertEqual(samples[0].gas_permille, 500)
        self.assertEqual(samples[0].gas_quality, "OK")
        self.assertEqual(samples[0].pm_adc, 100)
        self.assertEqual(samples[0].pm_course_milli, 16900)
        self.assertEqual(samples[0].pm_quality, "OK")

        trace: list[TracePoint] = []
        offset = 0
        while True:
            frames = session.result_frames(1, "TRACE", offset, 8)
            items = [f for f in frames if f.fields[3] == "ITEM"]
            self.assertLessEqual(len(items), 8)
            for item in items:
                index = int(item.fields[4])
                self.assertEqual(index, len(trace))
                trace.append(TracePoint.from_fields(item.fields[5:]))
            end = frames[-1]
            self.assertEqual(end.fields[3], "END")
            next_offset = int(end.fields[4])
            total = int(end.fields[5])
            self.assertEqual(total, summary.trace_count)
            offset = next_offset
            if offset >= total:
                break
        self.assertEqual(len(trace), summary.trace_count)
        self.assertGreaterEqual(len(trace), 10)
        self.assertGreaterEqual(trace[-1].y_mm, 100)
        self.assertLessEqual(abs(trace[-1].y_mm - 120), 20)

        # Run 2 during countdown: STOP response is deferred until motion step
        # applies it, then returns STOP|run_id|cancelled and result summary.
        ex2 = session.must_ok("EXECUTE", [1, 2]).response
        self.assertEqual(ex2.fields[:3], ("EXECUTE", "1", "2"))
        stop2 = session.must_ok("STOP", [2]).response
        self.assertEqual(stop2.fields, ("STOP", "2", "cancelled"))
        st2 = session.status()
        self.assertEqual(st2.fields[1:4], ("cancelled", "1", "2"))
        sum2 = session.result_frames(2, "SUMMARY", 0, 1)[0]
        self.assertEqual(ResultSummary.from_fields(sum2.fields[5:]).state, "cancelled")

        # Run 3 during running: wait until running, then STOP.
        ex3 = session.must_ok("EXECUTE", [1, 3]).response
        self.assertEqual(ex3.fields[:3], ("EXECUTE", "1", "3"))
        running = session.wait_state({"running"})
        self.assertEqual(running.fields[3], "3")
        stop3 = session.must_ok("STOP", [3]).response
        self.assertEqual(stop3.fields, ("STOP", "3", "cancelled"))
        self.assertEqual(session.status().fields[1], "cancelled")

    def test_short_write_fragmentation_keeps_frames_and_ack_timing(self) -> None:
        session = McuSession(self.flash, env={"PIPE_MCU_MAX_WRITE": "7"})
        self.sessions.append(session)
        session.start()
        session.upload_calibration(make_calibration(version=7, counts_per_m=6000))
        route = make_line_route(end_y=100, speed=100, sample_final=True)
        session.commit_route(route, 1)
        executed = session.must_ok("EXECUTE", [1, 1]).response
        self.assertEqual(executed.fields[:4], ("EXECUTE", "1", "1", "countdown"))
        self.assertEqual(executed.fields[4], "2000")

        # ACK countdown must not have started before the complete frame was
        # delivered; the immediate status still shows countdown, not running.
        immediate = session.status()
        self.assertEqual(immediate.fields[1], "countdown")
        self.assertLessEqual(int(immediate.fields[5]), 2000)
        self.assertGreater(int(immediate.fields[5]), 0)

        terminal = session.wait_state({"completed", "fault", "cancelled"})
        self.assertEqual(terminal.fields[1], "completed")
        summary_frames = session.result_frames(1, "SUMMARY", 0, 1)
        self.assertEqual(summary_frames[-1].fields[3], "END")
        trace_frames = session.result_frames(1, "TRACE", 0, 8)
        self.assertEqual(trace_frames[-1].fields[3], "END")
        stats = session.client.get_stats()
        self.assertEqual(stats["bad_crc"], 0)
        self.assertEqual(stats["bad_frame"], 0)
        self.assertEqual(stats["overflow"], 0)
        self.assertEqual(stats["timeouts"], 0)

    def test_reset_clears_session_route_result_but_autoloads_calibration(self) -> None:
        session = self._ready_session()
        session.must_ok("CALIBRATE", ["SAVE"])
        route = make_line_route(end_y=100, speed=100, sample_final=False)
        session.commit_route(route, 1)
        session.must_ok("EXECUTE", [1, 1])
        terminal = session.wait_state({"completed", "fault", "cancelled"})
        self.assertEqual(terminal.fields[1], "completed")

        # Zero-session STATUS while the session is live reports the active
        # token and current terminal task (same-session reconnect signal).
        reconnect = session.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertIsNotNone(reconnect)
        self.assertEqual(reconnect.session, session.token)
        self.assertEqual(reconnect.fields[1:4], ("completed", "1", "1"))

        # Process restart == MCU reset: session token, route, run and result are
        # cleared, while the saved calibration is auto-loaded from Flash.
        session.restart(handshake=False)
        after_reset = session.call(
            "STATUS", session=ZERO_SESSION, expected_session=None
        ).response
        self.assertIsNotNone(after_reset)
        self.assertEqual(after_reset.session, ZERO_SESSION)
        self.assertEqual(
            after_reset.fields,
            ("STATUS", "idle", "0", "0", "-1", "0", "NONE", "1"),
        )


if __name__ == "__main__":
    unittest.main()
