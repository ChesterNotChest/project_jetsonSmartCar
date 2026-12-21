from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_app_cleanup, make_hidden_app, make_route  # noqa: F401
from tools.route_editor.controller import (
    ResultSnapshot,
    ResultSummary,
    SampleRecord,
    TracePoint,
)
from tools.route_editor.mock_mcu import MockMCU
from tools.route_editor.route_model import Route, Waypoint


class TraceOverlayTests(TempEnvMixin, unittest.TestCase):
    def make_result(self):
        summary = ResultSummary(
            state="completed",
            fault="NONE",
            reached_count=3,
            sample_count=2,
            trace_count=4,
            records_truncated=1,
            trace_interval_ms=100,
            rx_overflow=2,
            tx_dropped=3,
            max_control_interval_us=9800,
            calibration_version=5,
        )
        samples = [
            SampleRecord(0, 0, 0, 0, 90000, 2048, 500, "OK", 100, 16900, "OK"),
            SampleRecord(1, 10600, 0, 800, 90000, -1, -1, "TIMEOUT", 0, -100, "INVALID"),
        ]
        trace = [
            TracePoint(0, 0, 0, 90000),
            TracePoint(100, 0, 50, 90000),
            TracePoint(200, 0, 100, 90000),
            TracePoint(300, 0, 120, 90000),
        ]
        return ResultSnapshot(
            run_id=9,
            summary=summary,
            samples=samples,
            trace=trace,
            fetched_at="2026-06-01T00:00:00Z",
        )

    def test_plan_and_estimated_trace_drawn_with_distinct_styles_and_legend(self):
        route = make_route(
            waypoints=[
                (0, 0, False, 0),
                (0, 800, True, 1000),
                (800, 800, False, 0),
            ]
        )
        root, app = make_hidden_app(MockMCU(auto_load_flash=False), initial_route=route)
        self.addCleanup(make_app_cleanup(app, root))
        canvas = app.result_canvas
        canvas.auto_scale = False
        canvas.auto_origin = False
        canvas.scale_px_per_m = 100.0
        canvas.origin_x = 300.0
        canvas.origin_y = 300.0
        result = self.make_result()
        canvas.redraw(route=route, result=result)
        records = canvas.last_draw_records
        plan = [r for r in records if r["type"] == "planned_route"]
        trace = [r for r in records if r["type"] == "estimated_trace"]
        legend = [r for r in records if r["type"] == "legend"]
        headings = [r for r in records if r["type"] == "origin_heading"]
        self.assertEqual(len(plan), 1)
        self.assertEqual(len(trace), 1)
        self.assertEqual(plan[0]["label"], "计划路线")
        self.assertEqual(trace[0]["label"], "编码器估计轨迹")
        self.assertNotEqual(plan[0]["color"], trace[0]["color"])
        self.assertIsNone(plan[0]["dash"])
        self.assertIsNotNone(trace[0]["dash"])
        self.assertEqual(plan[0]["color"], "#1f5fbf")
        self.assertEqual(trace[0]["color"], "#d35400")
        self.assertEqual(
            legend[0]["labels"], ["计划路线", "编码器估计轨迹", "采样点"]
        )
        self.assertEqual(headings[0]["heading_mdeg"], 90000)
        self.assertEqual(headings[0]["x_mm"], 0)
        self.assertEqual(headings[0]["y_mm"], 0)
        # Coordinate transform is shared and round-trips integer mm.
        self.assertEqual(canvas.world_to_canvas(0, 0), (300.0, 300.0))
        self.assertEqual(canvas.world_to_canvas(1000, 1000), (400.0, 200.0))
        self.assertEqual(canvas.canvas_to_world(400.0, 200.0), (1000, 1000))
        # Planned route points match model coordinates.
        self.assertEqual(plan[0]["points"], [(0, 0), (0, 800), (800, 800)])
        # Sample waypoint marker and heading/origin axis records present.
        sample_wps = [r for r in records if r["type"] == "sample_waypoint"]
        self.assertEqual([r["index"] for r in sample_wps], [1])
        self.assertTrue(any(r["type"] == "axis" and r["name"] == "X" for r in records))
        self.assertTrue(any("1 m =" in r.get("text", "") for r in records if r["type"] == "scale_label"))

    def test_trace_only_without_local_route_still_draws_and_labels(self):
        root, app = make_hidden_app(MockMCU(auto_load_flash=False))
        self.addCleanup(make_app_cleanup(app, root))
        canvas = app.result_canvas
        canvas.auto_scale = False
        canvas.auto_origin = False
        canvas.scale_px_per_m = 100.0
        canvas.origin_x = 300.0
        canvas.origin_y = 300.0
        result = self.make_result()
        canvas.redraw(route=None, result=result, show_plan=False)
        records = canvas.last_draw_records
        self.assertFalse(any(r["type"] == "planned_route" for r in records))
        trace = [r for r in records if r["type"] == "estimated_trace"]
        self.assertEqual(len(trace), 1)
        self.assertEqual(trace[0]["label"], "编码器估计轨迹")
        self.assertTrue(any(r["type"] == "legend" for r in records))
        # Trace coordinates in metadata are original world mm/time.
        self.assertEqual(trace[0]["points"][0], (0, 0, 0, 90000))
        self.assertEqual(trace[0]["points"][-1], (300, 0, 120, 90000))

    def test_summary_samples_formulas_tags_and_canvas_click_detail(self):
        root, app = make_hidden_app(MockMCU(auto_load_flash=False))
        self.addCleanup(make_app_cleanup(app, root))
        result = self.make_result()
        app.display_result(result)
        for key, value in app.summary_vars.items():
            self.assertNotEqual(value.get(), "-")
        self.assertEqual(app.summary_vars["state"].get(), "completed")
        self.assertEqual(app.summary_vars["fault"].get(), "NONE")
        self.assertEqual(app.summary_vars["records_truncated"].get(), "1")
        self.assertEqual(app.summary_vars["max_control_interval_us"].get(), "9800")
        self.assertEqual(app.summary_vars["calibration_version"].get(), "5")
        self.assertIn("records_truncated=1", app.result_trunc_var.get())
        rows = app.samples_tree.get_children()
        self.assertEqual(len(rows), 2)
        first_tags = app.samples_tree.item(rows[0], "tags")
        second_tags = app.samples_tree.item(rows[1], "tags")
        self.assertIn("TIMEOUT", second_tags)
        self.assertIn("INVALID", second_tags)
        self.assertIn("TRUNCATED", second_tags)
        self.assertNotIn("TIMEOUT", first_tags)
        values = app.samples_tree.item(rows[1], "values")
        self.assertEqual(str(values[5]), "-1")
        self.assertEqual(str(values[7]), "TIMEOUT")
        self.assertEqual(str(values[8]), "0")
        self.assertEqual(str(values[9]), "-100")
        self.assertEqual(str(values[10]), "INVALID")
        self.assertIn("MQ2_ADC_RATIO_V1", app.formula_var.get())
        self.assertIn("PM25_COURSE_V1", app.formula_var.get())
        self.assertIn("course_uncalibrated", app.formula_var.get())
        # Click near trace point selects and shows fields.
        app.on_result_canvas_click(0, 50)
        self.assertIn("TRACE", app.result_detail_var.get())
        app.on_result_canvas_click(0, 800)
        self.assertIn("SAMPLE", app.result_detail_var.get())
        self.assertIn("gas_quality=TIMEOUT", app.result_detail_var.get())
        # Canvas draw records include sample positions and trace.
        records = app.result_canvas.last_draw_records
        self.assertTrue(any(r["type"] == "estimated_trace" for r in records))
        self.assertEqual(
            len([r for r in records if r["type"] == "sample_position"]), 2
        )


if __name__ == "__main__":
    unittest.main()
