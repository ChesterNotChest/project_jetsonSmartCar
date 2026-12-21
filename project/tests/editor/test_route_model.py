import math
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT  # noqa: F401
from tools.route_editor.protocol import crc16_ccitt_false
from tools.route_editor.route_model import (
    Route,
    RouteValidationError,
    Waypoint,
    compute_route_crc,
    m_to_mm,
    mm_to_m,
    round_half_away,
)


class RouteModelTests(unittest.TestCase):
    def sample_route(self):
        return Route(
            name="L-route",
            speed_mm_s=100,
            turn_rate_mdeg_s=20000,
            sample_failure_policy="continue",
            waypoints=[
                Waypoint(0, 0, False, 0),
                Waypoint(0, 800, True, 1000),
                Waypoint(800, 800, False, 0),
            ],
        )

    def test_units_and_rounding(self):
        self.assertEqual(m_to_mm(0.0005), 1)
        self.assertEqual(m_to_mm(-0.0005), -1)
        self.assertEqual(round_half_away(1.5), 2)
        self.assertEqual(round_half_away(-1.5), -2)
        self.assertEqual(mm_to_m(800), 0.8)
        self.assertEqual(m_to_mm(0.8), 800)

    def test_valid_route_roundtrip_and_policy_lowercase(self):
        route = self.sample_route()
        data = route.to_dict()
        self.assertEqual(data["format_version"], 1)
        self.assertEqual(data["start_heading_mdeg"], 90000)
        self.assertEqual(data["sample_failure_policy"], "continue")
        self.assertEqual([wp["sample"] for wp in data["waypoints"]], [False, True, False])
        self.assertNotIn("route_id", data)
        self.assertNotIn("route_crc", data)
        clone = Route.from_dict(data)
        self.assertEqual(clone.to_dict(), data)
        self.assertEqual(clone.policy_protocol(), "CONTINUE")
        self.assertEqual(clone.policy_byte(), 0)
        clone.sample_failure_policy = "stop"
        self.assertEqual(clone.policy_protocol(), "STOP")
        self.assertEqual(clone.policy_byte(), 1)

    def test_boundary_values_accepted(self):
        route = Route(
            name="boundary",
            speed_mm_s=50,
            turn_rate_mdeg_s=5000,
            sample_failure_policy="stop",
            waypoints=[
                Waypoint(0, 0, True, 0),
                Waypoint(-2000, 0, False, 10000),
                Waypoint(2000, 2000, True, 0),
                Waypoint(1950, 2000, False, 10000),
            ],
        )
        route.validate()
        route.speed_mm_s = 200
        route.turn_rate_mdeg_s = 30000
        route.validate()
        self.assertEqual(route.waypoint_count(), 4)

    def test_type_validation_rejects_bool_for_int(self):
        route = self.sample_route()
        route.speed_mm_s = True  # type: ignore[assignment]
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "TYPE")
        self.assertEqual(ctx.exception.field, "speed_mm_s")

    def test_version_heading_errors(self):
        data = self.sample_route().to_dict()
        data["format_version"] = 2
        with self.assertRaises(RouteValidationError) as ctx:
            Route.from_dict(data)
        self.assertEqual(ctx.exception.code, "BAD_VERSION")
        data = self.sample_route().to_dict()
        data["start_heading_mdeg"] = 0
        with self.assertRaises(RouteValidationError) as ctx:
            Route.from_dict(data)
        self.assertEqual(ctx.exception.code, "INVALID_HEADING")

    def test_point_count_start_point_segment_and_ranges(self):
        route = Route(name="one", waypoints=[Waypoint(0, 0)])
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "POINT_COUNT")

        route = self.sample_route()
        route.waypoints[0] = Waypoint(10, 0)
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "START_POINT")

        route = self.sample_route()
        route.waypoints[1] = Waypoint(0, 49)
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "SEGMENT_TOO_SHORT")

        route = self.sample_route()
        route.waypoints[1] = Waypoint(0, 2001)
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "RANGE")

        route = self.sample_route()
        route.waypoints[1].dwell_ms = 10001
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "RANGE")

        route = self.sample_route()
        route.waypoints[1].sample = 1  # type: ignore[assignment]
        with self.assertRaises(RouteValidationError) as ctx:
            route.validate()
        self.assertEqual(ctx.exception.code, "TYPE")

        data = self.sample_route().to_dict()
        data["sample_failure_policy"] = "CONTINUE"
        with self.assertRaises(RouteValidationError) as ctx:
            Route.from_dict(data)
        self.assertEqual(ctx.exception.code, "TYPE")

        data = self.sample_route().to_dict()
        data["unknown"] = 1
        with self.assertRaises(RouteValidationError) as ctx:
            Route.from_dict(data)
        self.assertEqual(ctx.exception.code, "BAD_FIELD")

    def test_add_remove_waypoint_preserves_route_on_error(self):
        route = Route(name="edit")
        self.assertEqual(route.waypoint_count(), 1)
        self.assertEqual(route.add_waypoint(0, 100), 1)
        before = route.to_dict() if False else None
        with self.assertRaises(RouteValidationError) as ctx:
            route.add_waypoint(0, 149)
        self.assertEqual(ctx.exception.code, "SEGMENT_TOO_SHORT")
        self.assertEqual(len(route.waypoints), 2)
        with self.assertRaises(RouteValidationError) as ctx:
            route.add_waypoint(2500, 0)
        self.assertEqual(ctx.exception.code, "RANGE")
        self.assertEqual(len(route.waypoints), 2)
        with self.assertRaises(RouteValidationError) as ctx:
            route.remove_waypoint(0)
        self.assertEqual(ctx.exception.code, "BAD_FIELD")
        route.add_waypoint(0, 300)
        self.assertEqual(len(route.waypoints), 3)
        removed = route.remove_waypoint(1)
        self.assertEqual((removed.x_mm, removed.y_mm), (0, 100))
        self.assertEqual(len(route.waypoints), 2)
        route.validate()

    def test_remove_middle_short_segment_rejected(self):
        route = Route(name="del")
        route.add_waypoint(20, 60)  # dist from (0,0) ~63mm
        route.add_waypoint(40, 0)   # dist from (20,60) ~63mm
        route.validate()
        with self.assertRaises(RouteValidationError) as ctx:
            route.remove_waypoint(1)  # would leave 40mm segment
        self.assertEqual(ctx.exception.code, "SEGMENT_TOO_SHORT")
        self.assertEqual(len(route.waypoints), 3)

    def test_json_roundtrip_preserves_all_fields(self):
        route = self.sample_route()
        route.sample_failure_policy = "stop"
        route.waypoints[0].sample = True
        route.waypoints[0].dwell_ms = 250
        text = route.to_json_text()
        restored = Route.from_json_text(text)
        self.assertEqual(restored.to_dict(), route.to_dict())
        self.assertIn('"sample_failure_policy": "stop"', text)

    def test_route_crc_matches_canonical_bytes_and_crc(self):
        route = self.sample_route()
        route_id = 0x01020304
        canonical = (
            struct.pack(
                "<IHHIB",
                route_id,
                len(route.waypoints),
                route.speed_mm_s,
                route.turn_rate_mdeg_s,
                0,
            )
            + b"".join(
                struct.pack(
                    "<iiBH", wp.x_mm, wp.y_mm, 1 if wp.sample else 0, wp.dwell_ms
                )
                for wp in route.waypoints
            )
        )
        expected = crc16_ccitt_false(canonical)
        self.assertEqual(route.route_crc(route_id), expected)
        self.assertEqual(compute_route_crc(route_id, route), expected)
        self.assertEqual(route.route_crc_hex(route_id), f"{expected:04X}")
        route.sample_failure_policy = "stop"
        canonical_stop = canonical[:12] + bytes([1]) + canonical[13:]
        self.assertEqual(route.route_crc(route_id), crc16_ccitt_false(canonical_stop))
        self.assertEqual(crc16_ccitt_false(b"123456789"), 0x29B1)


if __name__ == "__main__":
    unittest.main()
