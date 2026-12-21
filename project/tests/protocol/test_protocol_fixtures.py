#!/usr/bin/env python3
"""Validate the shared protocol/mission fixtures with an independent Python
implementation of CRC-16/CCITT-FALSE, frame encoding, route CRC and sensor
formula vectors (C core tests consume the same constants)."""

import json
import pathlib
import struct
import sys


def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            if crc & 0x8000:
                crc = ((crc << 1) ^ 0x1021) & 0xFFFF
            else:
                crc = (crc << 1) & 0xFFFF
    return crc


def encode_frame(session: str, request: int, payload: str) -> str:
    body = f"1|{session}|{request}|{payload}"
    crc = crc16(body.encode("ascii"))
    return f"@{body}|{crc:04X}\n"


def route_crc(route: dict) -> tuple[int, int]:
    policy = 0 if route["policy"] == "CONTINUE" else 1
    data = struct.pack(
        "<IHHIB",
        route["route_id"],
        route["count"],
        route["speed_mm_s"],
        route["turn_rate_mdeg_s"],
        policy,
    )
    for point in route["points"]:
        data += struct.pack(
            "<iiBH",
            point["x_mm"],
            point["y_mm"],
            point["sample"],
            point["dwell_ms"],
        )
    return len(data), crc16(data)


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent
    fixture_path = root / "fixtures" / "protocol_v1.json"
    fixture = json.loads(fixture_path.read_text(encoding="utf-8"))

    assert fixture["schema_version"] == 1
    vector = fixture["crc16"]
    assert vector["vector_ascii"].encode("ascii").hex() == vector["vector_hex"]
    result = crc16(vector["vector_ascii"].encode("ascii"))
    assert f"{result:04X}" == vector["result_hex"]

    frame = fixture["frames"]["status"]
    encoded = encode_frame(frame["session"], frame["request"], frame["payload"])
    assert encoded == frame["line"]
    assert len(encoded.encode("ascii")) <= 256

    route = fixture["route_crc_example"]
    length, crc = route_crc(route)
    assert length == route["canonical_bytes"]
    assert f"{crc:04X}" == route["route_crc_hex"]
    assert crc == route["route_crc_decimal"]

    fields = fixture["response_fields"]
    assert fields["STATUS"][1:] == fixture["summary_fields"][:0] + [
        "state",
        "route_id",
        "run_id",
        "point_index",
        "countdown_ms",
        "fault",
        "calibrated",
    ]
    assert fields["RESULT_SUMMARY_ITEM"][5:] == fixture["summary_fields"]
    assert fields["RESULT_SAMPLES_ITEM"][5:] == fixture["sample_fields"]
    assert fields["RESULT_TRACE_ITEM"][5:] == fixture["trace_fields"]
    assert fields["CALIBRATE_SAVE"] == ["SAVE", "generation", "calibrated"]
    assert fields["CALIBRATE_LOAD"] == ["LOAD", "generation", "calibrated"]
    assert fields["CALIBRATE_DEFAULTS"] == ["DEFAULTS", "0"]

    summary = fixture["summary_example"]
    assert list(summary.keys()) == fixture["summary_fields"]

    formulas = fixture["sample_formulas"]
    for case in formulas["gas_permille"]["cases"]:
        raw = case["raw_adc"]
        if raw < 0:
            assert case["gas_permille"] == -1
            assert case["gas_quality"] == "TIMEOUT"
        else:
            value = (raw * 1000 + 2047) // 4095
            assert value == case["gas_permille"]
            assert case["gas_quality"] == "OK"
    for case in formulas["pm_course_milli"]["cases"]:
        raw = case["raw_adc"]
        if raw < 0:
            assert case["pm_course_milli"] == -1
            assert case["pm_quality"] == "TIMEOUT"
        else:
            value = 170 * raw - 100
            assert value == case["pm_course_milli"]
            expected_quality = "INVALID" if value < 0 else "OK"
            assert case["pm_quality"] == expected_quality
    assert formulas["sample_flags_course"] == ((1 << 1) | (1 << 3))

    assert len(fixture["state_names"]) == 7
    assert "TX_TIMEOUT" in fixture["fault_tokens"]
    assert "FLASH_IO" in fixture["error_codes"]
    assert fixture["limits"]["max_trace_points"] == 256
    assert fixture["limits"]["countdown_ms"] == 2000
    print("test_protocol_fixtures PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
