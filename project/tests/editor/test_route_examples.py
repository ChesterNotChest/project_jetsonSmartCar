import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT
from tools.route_editor.calibration import Calibration, build_upload_actions, load_calibration
from tools.route_editor.file_store import load_route

EXAMPLES = PROJECT_ROOT / "examples"


class RouteExamplesTests(unittest.TestCase):
    def test_all_route_examples_validate(self):
        routes = sorted((EXAMPLES / "routes").glob("*.json"))
        self.assertGreaterEqual(len(routes), 4)
        names = set()
        for path in routes:
            with self.subTest(path=path.name):
                raw = path.read_text(encoding="utf-8")
                data = json.loads(raw)
                self.assertEqual(data["format_version"], 1)
                self.assertEqual(data["start_heading_mdeg"], 90000)
                self.assertIn(data["sample_failure_policy"], ("continue", "stop"))
                self.assertIsInstance(data["sample_failure_policy"], str)
                self.assertGreaterEqual(len(data["waypoints"]), 2)
                self.assertLessEqual(len(data["waypoints"]), 32)
                route = load_route(path)
                names.add(route.name)
                # route_crc computed consistently for a route upload id.
                crc1 = route.route_crc(1)
                crc2 = route.route_crc(1)
                self.assertEqual(crc1, crc2)
                self.assertGreaterEqual(crc1, 0)
                self.assertLessEqual(crc1, 0xFFFF)
        self.assertIn("line-800mm", names)
        self.assertIn("L-route", names)
        self.assertIn("square-800mm", names)
        self.assertIn("sample-start-stop", names)

    def test_square_and_sample_stop_specifics(self):
        square = load_route(EXAMPLES / "routes" / "square.json")
        self.assertEqual(square.waypoint_count(), 5)
        self.assertEqual(square.waypoints[-1].x_mm, 0)
        self.assertEqual(square.waypoints[-1].y_mm, 0)
        stop = load_route(EXAMPLES / "routes" / "sample_stop.json")
        self.assertEqual(stop.sample_failure_policy, "stop")
        self.assertTrue(stop.waypoints[0].sample)
        self.assertGreater(stop.waypoints[0].dwell_ms, 0)
        self.assertEqual(stop.policy_protocol(), "STOP")
        self.assertEqual(stop.policy_byte(), 1)

    def test_calibration_example_valid_and_sequence(self):
        path = EXAMPLES / "calibration" / "calibration.example.json"
        self.assertTrue(path.exists())
        cal = load_calibration(path)
        self.assertEqual(cal.format_version, 1)
        self.assertEqual(sorted(cal.wheel_map.values()), [1, 2, 3, 4])
        self.assertEqual(len(cal.firmware_sha256), 64)
        actions = build_upload_actions(cal)
        labels = [a.action for a in actions]
        self.assertEqual(
            labels,
            [
                "RESET", "SET_VERSION", "SET_MAP", "SET_SIGNS",
                "SET_WHEEL", "SET_WHEEL", "SET_WHEEL", "SET_WHEEL",
                "SET_TURN", "SET_LIMITS",
                "GET", "GET", "GET", "GET", "GET", "GET", "GET", "GET", "GET",
                "CHECK",
            ],
        )
        self.assertEqual(actions[4].args[0], 0)
        self.assertEqual(actions[7].args[0], 3)


if __name__ == "__main__":
    unittest.main()
