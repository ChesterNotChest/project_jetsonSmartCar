from pathlib import Path
import sys
import unittest
from unittest import mock
import json

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_calibration, make_route  # noqa: F401
from tools.route_editor.controller import ControllerError, EditorController, SampleRecord
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import ZERO_SESSION, decode_frame, encode_frame, build_err


def many_sample_route(count=12, spacing=60):
    waypoints = [(0, 0, True, 0)]
    for i in range(1, count):
        waypoints.append((0, i * spacing, True, 0))
    return make_route(waypoints, speed=200, turn_rate=30000)


class ResultPagesTests(TempEnvMixin, unittest.TestCase):
    def ready(self, route=None, *, mcu=None):
        mcu = mcu or MockMCU(auto_load_flash=False)
        ctl, _, transport = self.make_controller(mcu, timeout=0.1, max_retries=2)
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl.upload_calibration(save_flash=False).success)
        outcome = ctl.execute_route(
            self.tmp_dir / "route.json", route or many_sample_route()
        )
        self.assertTrue(outcome.accepted)
        return ctl, mcu, transport, outcome

    def test_fault_result_records_affected_wheels_and_trace(self):
        ctl, mcu, _, outcome = self.ready()
        mcu.advance(30000)
        snap = ctl.fetch_results(outcome.run_id)
        snap.summary.fault = "WHEEL_NO_COUNT"
        snap.summary.state = "fault"
        with mock.patch.object(ctl, "_calibrate_send") as send, mock.patch(
            "tools.route_editor.controller.parse_calibrate_ok", return_value=("GET", ("STALL", "6"))
        ):
            ctl._record_run(snap)
            send.assert_called_once_with("GET", ["STALL"], stage="CALIBRATE.GET.STALL")
        data = json.loads(ctl.session_log_path.with_suffix(f".run{snap.run_id}.json").read_text(encoding="utf8"))
        self.assertEqual(data["stall_wheels"], ["FR", "RL"])
        self.assertEqual(data["trace"], [point.to_dict() for point in snap.trace])

    def test_multipage_samples_and_trace_full_readback(self):
        route = many_sample_route(12, 60)
        ctl, mcu, transport, outcome = self.ready(route)
        mcu.advance(30000)
        self.assertEqual(ctl.refresh_status().state, "completed")
        before = len(transport.tx_writes)
        snap = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.state, "completed")
        self.assertEqual(len(snap.samples), 12)
        self.assertEqual(snap.summary.sample_count, 12)
        self.assertEqual(len(snap.trace), snap.summary.trace_count)
        self.assertGreater(len(snap.trace), 8)
        self.assertEqual(snap.trace[0].timestamp_ms, 0)
        self.assertEqual((snap.trace[0].x_mm, snap.trace[0].y_mm), (0, 0))
        last = snap.trace[-1]
        self.assertEqual((last.x_mm, last.y_mm), (0, 11 * 60))
        # Request pages use limit=8 and offsets advance by 8.
        frames = []
        for raw in transport.tx_writes[before:]:
            frames.append(decode_frame(raw))
        result_frames = [f for f in frames if f.verb == "RESULT"]
        sample_pages = [f for f in result_frames if f.fields[1] == "SAMPLES"]
        trace_pages = [f for f in result_frames if f.fields[1] == "TRACE"]
        self.assertEqual([int(f.fields[2]) for f in sample_pages], [0, 8])
        self.assertTrue(all(int(f.fields[3]) == 8 for f in sample_pages))
        trace_offsets = [int(f.fields[2]) for f in trace_pages]
        self.assertEqual(trace_offsets[:2], [0, 8])
        self.assertTrue(all(int(f.fields[3]) == 8 for f in trace_pages))
        self.assertEqual(sample_pages[0].fields[0], str(outcome.run_id))
        # Parsed sample fields and formula helpers.
        first_sample = snap.samples[0]
        self.assertEqual(first_sample.point_index, 0)
        self.assertEqual(first_sample.gas_adc, 2048)
        self.assertEqual(first_sample.gas_permille, 500)
        self.assertEqual(first_sample.gas_quality, "OK")
        self.assertEqual(first_sample.gas_percent, 50.0)
        self.assertEqual(first_sample.pm_adc, 100)
        self.assertEqual(first_sample.pm_course_milli, 16900)
        self.assertEqual(first_sample.pm_ug_m3, 16.9)
        self.assertIn("MQ2_ADC_RATIO_V1", first_sample.formula_text)
        self.assertIn("PM25_COURSE_V1", first_sample.formula_text)
        self.assertIn("course_uncalibrated", first_sample.formula_text)
        # Repeated read does not mutate data.
        snap2 = ctl.fetch_results(outcome.run_id)
        self.assertEqual(len(snap2.samples), len(snap.samples))
        self.assertEqual(len(snap2.trace), len(snap.trace))
        self.assertEqual(snap2.trace[0].to_dict(), snap.trace[0].to_dict())

    def test_result_changed_retries_from_summary(self):
        ctl, mcu, transport, outcome = self.ready()
        mcu.advance(30000)
        self.assertEqual(ctl.refresh_status().state, "completed")
        mcu.faults.result_changed_on_next_result = 1
        before = len(transport.tx_writes)
        snap = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.state, "completed")
        frames = [decode_frame(r) for r in transport.tx_writes[before:]]
        result_frames = [f for f in frames if f.verb == "RESULT"]
        # First SUMMARY request got RESULT_CHANGED, then full read restarted.
        self.assertEqual(result_frames[0].fields[1], "SUMMARY")
        self.assertGreaterEqual(len(result_frames), 4)
        self.assertTrue(
            any("RESULT_CHANGED" in e.message for e in ctl.get_log_entries())
        )

    def test_persistent_result_changed_limits_rounds(self):
        ctl, mcu, transport, outcome = self.ready()
        mcu.advance(30000)
        ctl.refresh_status()
        mcu.faults.result_changed_on_next_result = 10
        before = len(transport.tx_writes)
        with self.assertRaises(ControllerError) as ctx:
            ctl.fetch_results(outcome.run_id, max_rounds=3)
        self.assertEqual(ctx.exception.code, "RESULT_CHANGED")
        frames = [decode_frame(r) for r in transport.tx_writes[before:]]
        summary_pages = [
            f for f in frames
            if f.verb == "RESULT" and len(f.fields) > 1 and f.fields[1] == "SUMMARY"
        ]
        self.assertEqual(len(summary_pages), 3)

    def test_result_changed_when_result_replaced_mid_pagination(self):
        ctl, mcu, transport, outcome = self.ready()
        mcu.advance(30000)
        ctl.fetch_results(outcome.run_id)
        # Directly exercise the pagination snapshot guard in the simulator.
        client = ctl.client
        res = client.exchange(
            "RESULT", [outcome.run_id, "TRACE", 0, 8], ctl.session_token
        )
        self.assertTrue(res.ok)
        self.assertEqual(res.response.fields[3], "END")
        # Simulate a new COMMIT/new run replacing the result.
        mcu._clear_result()
        res2 = client.exchange(
            "RESULT", [outcome.run_id, "TRACE", 8, 8], ctl.session_token
        )
        self.assertTrue(res2.err)
        self.assertEqual(res2.error_code, "RESULT_CHANGED")

    def test_result_errors_no_result_bad_run_stale_run_and_busy(self):
        ctl, mcu, transport, outcome = self.ready()
        mcu.advance(30000)
        # Running result request returns BUSY.
        route = many_sample_route(4, 60)
        outcome_running = ctl.execute_route(
            self.tmp_dir / "r2.json", route,
            confirm_callback=lambda s: True,
        )
        with self.assertRaises(ControllerError) as ctx:
            ctl.fetch_results(outcome_running.run_id)
        self.assertEqual(ctx.exception.code, "BUSY")
        # Result lookup for stale run after new run accepted.
        mcu.advance(30000)
        ctl.refresh_status()
        with self.assertRaises(ControllerError) as ctx:
            ctl.fetch_results(outcome.run_id)
        self.assertEqual(ctx.exception.code, "STALE_RUN")
        # BAD_RUN for future run id via raw protocol.
        res = ctl.client.exchange(
            "RESULT", [outcome_running.run_id + 50, "SUMMARY", 0, 1], ctl.session_token
        )
        self.assertTrue(res.err)
        self.assertEqual(res.error_code, "BAD_RUN")
        # New COMMIT clears result; querying previous run returns NO_RESULT.
        ctl.refresh_status()
        route2 = make_route(waypoints=[(0, 0, False, 0), (0, 300, False, 0)])
        ctl._send("BEGIN", [99, 2, 100, 20000, "CONTINUE"], session=ctl.session_token)
        ctl._send("POINT", [99, 0, 0, 0, 0, 0], session=ctl.session_token)
        ctl._send("POINT", [99, 1, 0, 300, 0, 0], session=ctl.session_token)
        crc = route2.route_crc_field(99)
        ctl._send("COMMIT", [99, crc], session=ctl.session_token)
        with self.assertRaises(ControllerError) as ctx:
            ctl.fetch_results(auto_status=True)
        self.assertEqual(ctx.exception.code, "NO_RESULT")

    def test_page_limit_and_kind_validation(self):
        ctl, mcu, transport, outcome = self.ready()
        mcu.advance(30000)
        ctl.refresh_status()
        for limit in (0, 9):
            res = ctl.client.exchange(
                "RESULT", [outcome.run_id, "TRACE", 0, limit], ctl.session_token
            )
            self.assertTrue(res.err)
            self.assertEqual(res.error_code, "RANGE")
        res = ctl.client.exchange(
            "RESULT", [outcome.run_id, "trace", 0, 8], ctl.session_token
        )
        self.assertTrue(res.err)
        self.assertEqual(res.error_code, "BAD_FRAME")

    def test_sample_quality_override_and_records_truncated(self):
        mcu = MockMCU(auto_load_flash=False)
        # 3 sample waypoints: override quality on points 1 and 2.
        mcu.sample_overrides[1] = {
            "gas_adc": -1, "gas_quality": "TIMEOUT",
            "pm_adc": 0, "pm_course_milli": -100, "pm_quality": "INVALID",
        }
        mcu.records_truncated = 1
        route = make_route(
            waypoints=[
                (0, 0, True, 0),
                (0, 300, True, 0),
                (300, 300, True, 0),
            ]
        )
        ctl, _, transport = self.make_controller(mcu, timeout=0.1)
        ctl.load_calibration_file(PROJECT_ROOT / "examples" / "calibration" / "calibration.example.json")
        self.assertTrue(ctl.upload_calibration(save_flash=False).success)
        outcome = ctl.execute_route(self.tmp_dir / "q.json", route)
        mcu.advance(30000)
        ctl.refresh_status()
        snap = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.records_truncated, 1)
        self.assertEqual(snap.samples[1].gas_adc, -1)
        self.assertEqual(snap.samples[1].gas_quality, "TIMEOUT")
        self.assertEqual(snap.samples[1].gas_permille, -1)
        self.assertIsNone(snap.samples[1].gas_percent)
        self.assertEqual(snap.samples[1].pm_adc, 0)
        self.assertEqual(snap.samples[1].pm_course_milli, -100)
        self.assertEqual(snap.samples[1].pm_quality, "INVALID")
        self.assertEqual(snap.samples[1].pm_ug_m3, -0.1)

    def test_trace_compression_capacity_preserves_first_and_last(self):
        # 32 points, long slow route => >256 raw trace points.
        points = [(0, 0, False, 0)]
        for i in range(1, 32):
            points.append((0, i * 60, True, 0))
        route = make_route(points, speed=50, turn_rate=30000)
        ctl, mcu, transport, outcome = self.ready(route)
        mcu.advance(120000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "completed")
        snap = ctl.fetch_results(outcome.run_id)
        self.assertLessEqual(len(snap.trace), 256)
        self.assertGreater(len(snap.trace), 100)
        self.assertGreaterEqual(snap.summary.trace_interval_ms, 100)
        self.assertEqual((snap.trace[0].x_mm, snap.trace[0].y_mm), (0, 0))
        self.assertEqual(
            (snap.trace[-1].x_mm, snap.trace[-1].y_mm), (0, 31 * 60)
        )


if __name__ == "__main__":
    unittest.main()
