import json
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT  # noqa: F401
from tools.route_editor.controller import ResultSummary, SampleRecord
from tools.route_editor.protocol import (
    ERROR_CODES,
    FrameDecoder,
    MAX_FRAME_BYTES,
    ProtocolError,
    ZERO_SESSION,
    build_err,
    build_ok,
    crc16_ccitt_false,
    decode_frame,
    encode_frame,
    parse_int,
    parse_route_crc,
)
from tools.route_editor.route_model import Route, Waypoint


class ProtocolTests(unittest.TestCase):
    def test_reference_crc_and_status_frame_vector(self):
        self.assertEqual(crc16_ccitt_false(b"123456789"), 0x29B1)
        frame = encode_frame("1234567890ABCDEF", 1, "STATUS", [])
        self.assertEqual(frame, b"@1|1234567890ABCDEF|1|STATUS|2E43\n")
        decoded = decode_frame(frame)
        self.assertEqual(decoded.session, "1234567890ABCDEF")
        self.assertEqual(decoded.request, 1)
        self.assertEqual(decoded.verb, "STATUS")
        self.assertEqual(decoded.fields, ())
        self.assertEqual(decoded.crc, "2E43")

    def test_encode_decode_fields_and_crlf(self):
        frame = encode_frame(0x1234, 42, "POINT", [1, 0, -2000, 2000, 1, 10000])
        self.assertEqual(frame[:3], b"@1|")
        decoded = decode_frame(frame[:-1] + b"\r\n")
        self.assertEqual(decoded.fields, ("1", "0", "-2000", "2000", "1", "10000"))
        self.assertEqual(decoded.request, 42)
        self.assertTrue(decoded.session.startswith("000000000000"))

    def test_decode_rejects_bad_crc_frame_version_length_and_width(self):
        frame = encode_frame("0000000000000000", 1, "STATUS", [])
        bad_crc = frame[:-5] + b"0000\n"
        with self.assertRaises(ProtocolError) as ctx:
            decode_frame(bad_crc)
        self.assertEqual(ctx.exception.code, "BAD_CRC")
        with self.assertRaises(ProtocolError) as ctx:
            decode_frame(frame.replace(b"@1|", b"@2|", 1))
        self.assertIn(ctx.exception.code, ("BAD_VERSION", "BAD_CRC"))
        with self.assertRaises(ProtocolError) as ctx:
            decode_frame(b"@1|" + b"A" * 400 + b"|1|STATUS|0000\n")
        self.assertEqual(ctx.exception.code, "OVERFLOW")
        with self.assertRaises(ProtocolError) as ctx:
            decode_frame(encode_frame("0000000000000000", 0, "STATUS", []))
        self.assertEqual(ctx.exception.code, "BAD_FRAME")
        with self.assertRaises(ProtocolError) as ctx:
            encode_frame("0000000000000000", 1, "BEGIN", ["x" * 300])
        self.assertEqual(ctx.exception.code, "OVERFLOW")

    def test_frame_decoder_split_glued_bad_crc_overflow_and_recovery(self):
        decoder = FrameDecoder()
        f1 = encode_frame("0000000000000000", 1, "STATUS", [])
        f2 = encode_frame("0000000000000000", 2, "STATUS", [])
        good_after = encode_frame("0000000000000000", 3, "STATUS", [])
        bad_crc = f1[:-5] + b"0000\n"
        overlong = b"@1|" + b"Z" * 300 + b"|99|STATUS|0000\n"
        stream = f1[:5] + f1[5:] + f2 + bad_crc + overlong + good_after
        frames = []
        for i in range(0, len(stream), 3):
            frames.extend(decoder.feed(stream[i : i + 3]))
        self.assertEqual([f.request for f in frames], [1, 2, 3])
        self.assertEqual(decoder.stats["bad_crc"], 1)
        self.assertEqual(decoder.stats["overflow"], 1)
        self.assertGreaterEqual(len(decoder.issues), 2)

    def test_decoder_overflow_handles_no_newline_then_resync(self):
        decoder = FrameDecoder()
        oversized = b"@" + b"x" * (MAX_FRAME_BYTES + 20)
        good = encode_frame("0000000000000000", 9, "STATUS", [])
        self.assertEqual(decoder.feed(oversized), [])
        self.assertGreaterEqual(decoder.stats["overflow"], 1)
        self.assertEqual(decoder.feed(b"\n" + good)[0].request, 9)

    def test_response_helpers_and_error_parsing(self):
        ok = decode_frame(build_ok("0000000000000000", 5, "BEGIN", [7, 3]))
        self.assertTrue(ok.is_ok)
        self.assertEqual(ok.action, "BEGIN")
        self.assertEqual(ok.payload, ("7", "3"))
        err = decode_frame(build_err("0000000000000000", 6, "COMMIT", "ROUTE_CRC"))
        self.assertTrue(err.is_err)
        self.assertEqual(err.action, "COMMIT")
        self.assertEqual(err.error_code, "ROUTE_CRC")
        event = decode_frame(encode_frame("0000000000000000", 0, "EVENT", ["TELEM", "running"]))
        self.assertTrue(event.is_event)
        self.assertEqual(event.action, "TELEM")

    def test_shared_protocol_fixture_consistency(self):
        fixture_path = PROJECT_ROOT / "tests" / "protocol" / "fixtures" / "protocol_v1.json"
        if not fixture_path.exists():
            self.skipTest("shared protocol fixture not present yet")
        fixture = json.loads(fixture_path.read_text(encoding="utf-8"))
        # CRC vector and status test vector
        vector = fixture["crc16"]["vector_ascii"].encode("ascii")
        self.assertEqual(crc16_ccitt_false(vector), int(fixture["crc16"]["result_hex"], 16))
        status = fixture["frames"]["status"]
        line = encode_frame(
            status["session"], status["request"], "STATUS", []
        ).decode("ascii")
        self.assertEqual(line, status["line"])
        self.assertEqual(decode_frame(line).request, status["request"])
        # route_crc example (decimal wire field + hex display)
        ex = fixture["route_crc_example"]
        route = Route(
            name="fixture",
            speed_mm_s=ex["speed_mm_s"],
            turn_rate_mdeg_s=ex["turn_rate_mdeg_s"],
            sample_failure_policy=ex["policy"].lower(),
            waypoints=[
                Waypoint(p["x_mm"], p["y_mm"], bool(p["sample"]), p["dwell_ms"])
                for p in ex["points"]
            ],
        )
        self.assertEqual(len(route.route_crc_bytes(ex["route_id"])), ex["canonical_bytes"])
        self.assertEqual(route.route_crc(ex["route_id"]), ex["route_crc_decimal"])
        self.assertEqual(route.route_crc_hex(ex["route_id"]), ex["route_crc_hex"])
        self.assertEqual(
            route.route_crc_field(ex["route_id"]), str(ex["route_crc_decimal"])
        )
        # Error code superset and shared response field layouts
        self.assertTrue(set(fixture["error_codes"]).issubset(set(ERROR_CODES)))
        summary_fields = fixture["response_fields"]["RESULT_SUMMARY_ITEM"][5:]
        summary_example = fixture["summary_example"]
        summary = ResultSummary.from_fields([str(summary_example[k]) for k in summary_fields])
        self.assertEqual(summary.state, summary_example["state"])
        self.assertEqual(summary.max_control_interval_us, summary_example["max_control_interval_us"])
        sample_fields = fixture["response_fields"]["RESULT_SAMPLES_ITEM"][5:]
        sample_values = [
            "0", "0", "0", "0", "90000", "2048", "500", "OK",
            "100", "16900", "OK",
        ]
        sample = SampleRecord.from_fields(sample_values)
        self.assertEqual(len(sample_fields), len(sample_values))
        for formula_name, formula in fixture["sample_formulas"].items():
            if not isinstance(formula, dict) or "cases" not in formula:
                continue
            for case in formula["cases"]:
                raw = case["raw_adc"]
                if formula_name == "gas_permille":
                    expected = case["gas_permille"]
                    actual = -1 if raw < 0 else (raw * 1000 + 2047) // 4095
                    self.assertEqual(actual, expected)
                elif formula_name == "pm_course_milli":
                    expected = case["pm_course_milli"]
                    actual = -1 if raw < 0 else 170 * raw - 100
                    self.assertEqual(actual, expected)

    def test_parse_int_and_route_crc_accept_hex_or_decimal(self):
        self.assertEqual(parse_int("-2000", "x", -2000, 2000), -2000)
        with self.assertRaises(ProtocolError) as ctx:
            parse_int("2147483648", "x", minimum=0, maximum=2**31 - 1)
        self.assertEqual(ctx.exception.code, "RANGE")
        with self.assertRaises(ProtocolError):
            parse_int("1.5", "x")
        self.assertEqual(parse_route_crc("29B1"), 0x29B1)  # legacy hex display
        self.assertEqual(parse_route_crc("10673"), 10673)  # contract decimal
        self.assertEqual(parse_route_crc("61443"), 61443)
        self.assertEqual(parse_route_crc("4660"), 4660)  # decimal, not 0x4660
        self.assertEqual(parse_route_crc("F003"), 0xF003)
        self.assertEqual(parse_route_crc(61443), 61443)
        with self.assertRaises(ProtocolError):
            parse_route_crc("70000")


if __name__ == "__main__":
    unittest.main()
