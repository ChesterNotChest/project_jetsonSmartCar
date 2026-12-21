#!/usr/bin/env python3
"""Cross-validate the shared fixed vectors in fixtures/integrated_vectors.json.

The expected bytes/CRC values in the fixture are fixed constants.  This test
recomputes them independently from the contract layout (CRC-16/CCITT-FALSE,
CRC-32, little-endian record layouts and wire field order) and compares both
PROTOCOL_V1 (route CRC example) and integrated fixture constants.  The C side
tests/routes/test_shared_vectors.c reads the same fixture and compares the
real firmware core output against those fixed constants.
"""

import json
import pathlib
import struct
import sys
import zlib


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


def check_fixed_line(line: str, session: str, request: int, payload: str) -> None:
    encoded = encode_frame(session, request, payload)
    assert line == encoded, (line, encoded)
    assert line.endswith("\n")
    assert len(line.encode("ascii")) <= 256
    body, crc_text = line[1:-1].rsplit("|", 1)
    assert len(crc_text) == 4
    assert int(crc_text, 16) == crc16(body.encode("ascii"))


def route_canonical(route: dict) -> bytes:
    policy = 0 if route["policy"] == "CONTINUE" else 1
    assert route["policy_code"] == policy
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
    return data


def build_cal1_payload(state: dict) -> bytes:
    payload = bytearray()
    payload += struct.pack("<I", state["version"])
    payload += bytes(state["wheel_map"])
    payload += struct.pack("<4b", *state["encoder_sign"])
    payload += struct.pack("<4b", *state["motor_sign"])
    payload += struct.pack("<4I", *state["counts_per_m"])
    payload += struct.pack("<4H", *state["pwm_start"])
    payload += struct.pack("<4H", *state["pwm_deadzone"])
    payload += struct.pack("<4H", *state["speed_deadzone_mm_s"])
    payload += struct.pack(
        "<HHHHH",
        state["forward_scale_permille"],
        state["turn_effective_track_mm"],
        state["turn_scale_permille"],
        state["max_speed_mm_s"],
        state["pwm_max"],
    )
    payload += bytes(
        [
            state["complete"],
            state["verified_mask"],
            state["calibrated"],
            state["fault"],
        ]
    )
    payload += struct.pack("<I", state["reserved0"])
    payload += bytes(
        [
            state["test_state"],
            state["test_action"],
            state["test_fault"],
            state["test_reserved0"],
        ]
    )
    payload += struct.pack("<i", state["test_wheel"])
    payload += struct.pack("<II", state["test_duration_ms"], state["test_elapsed_ms"])
    payload += struct.pack("<4i", *state["test_enc"])
    payload += struct.pack(
        "<ii", state["test_distance_mm"], state["test_heading_delta_mdeg"]
    )
    assert len(payload) == 114
    return bytes(payload)


def main() -> int:
    root = pathlib.Path(__file__).resolve().parent
    fixture = json.loads(
        (root / "fixtures" / "integrated_vectors.json").read_text(encoding="utf-8")
    )
    protocol = json.loads(
        (root / "fixtures" / "protocol_v1.json").read_text(encoding="utf-8")
    )

    assert fixture["schema_version"] == 1

    # Route CRC vector: independently recompute the canonical little-endian
    # bytes and compare the fixed constants with the existing protocol fixture.
    route = protocol["route_crc_example"]
    canonical = route_canonical(route)
    route_crc = crc16(canonical)
    assert len(canonical) == fixture["route_canonical_bytes"]
    assert len(canonical) == route["canonical_bytes"]
    assert canonical.hex() == fixture["route_canonical_hex"]
    assert f"{route_crc:04X}" == fixture["route_crc_hex"]
    assert route_crc == fixture["route_crc_decimal"]
    assert route_crc == route["route_crc_decimal"]
    assert route_crc == int(route["route_crc_hex"], 16)
    assert fixture["route_crc_hex"] == "F003"

    session = fixture["session_hex"]
    assert session == protocol["frames"]["status"]["session"]
    req_summary = fixture["request_summary"]
    req_trace = fixture["request_trace"]
    req_samples = fixture["request_samples"]
    req_diag = fixture["request_diag"]

    # SUMMARY fixed record bytes and wire fields.
    summary_payload = struct.pack(
        "<IIIiiHHHBxIIIIIBxxx",
        fixture["summary_run_id"],
        fixture["summary_route_id"],
        fixture["summary_route_crc"],
        fixture["summary_state_code"],
        fixture["summary_fault_code"],
        fixture["summary_reached_count"],
        fixture["summary_sample_count"],
        fixture["summary_trace_count"],
        fixture["summary_records_truncated"],
        fixture["summary_trace_interval_ms"],
        fixture["summary_rx_overflow"],
        fixture["summary_tx_dropped"],
        fixture["summary_max_control_interval_us"],
        fixture["summary_calibration_version"],
        fixture["summary_valid"],
    )
    assert len(summary_payload) == 52
    assert summary_payload.hex() == fixture["summary_bytes_hex"]
    assert fixture["summary_state_name"] == protocol["state_names"][fixture["summary_state_code"]]
    assert fixture["summary_fault_name"] == protocol["fault_tokens"][fixture["summary_fault_code"]]
    assert fixture["summary_fault_name"] == "NONE"
    assert fixture["summary_max_control_interval_us"] == 12345

    summary_fields = [
        fixture["summary_state_name"],
        fixture["summary_fault_name"],
        fixture["summary_reached_count"],
        fixture["summary_sample_count"],
        fixture["summary_trace_count"],
        fixture["summary_records_truncated"],
        fixture["summary_trace_interval_ms"],
        fixture["summary_rx_overflow"],
        fixture["summary_tx_dropped"],
        fixture["summary_max_control_interval_us"],
        fixture["summary_calibration_version"],
    ]
    assert len(summary_fields) == len(protocol["summary_fields"])
    summary_item_payload = (
        f"OK|RESULT|{fixture['summary_run_id']}|SUMMARY|ITEM|0|"
        + "|".join(str(value) for value in summary_fields)
    )
    assert summary_item_payload.split("|")[3:] == [
        "SUMMARY", "ITEM", "0"
    ] + [str(value) for value in summary_fields]
    check_fixed_line(
        fixture["summary_item_line"], session, req_summary, summary_item_payload
    )
    summary_end_payload = (
        f"OK|RESULT|{fixture['summary_run_id']}|SUMMARY|END|1|1"
    )
    check_fixed_line(fixture["summary_end_line"], session, req_summary, summary_end_payload)
    assert protocol["response_fields"]["RESULT_SUMMARY_ITEM"][5:] == protocol["summary_fields"]
    assert protocol["response_fields"]["RESULT_SUMMARY_ITEM"][:5] == [
        "RESULT", "run_id", "SUMMARY", "ITEM", "index"
    ]

    # TRACE fixed record bytes and 8-record pagination wire vectors.
    trace_count = fixture["trace_count"]
    assert trace_count == 8
    trace_timestamps = []
    for index in range(trace_count):
        ts = fixture[f"trace_{index}_timestamp_ms"]
        x = fixture[f"trace_{index}_x_mm"]
        y = fixture[f"trace_{index}_y_mm"]
        heading = fixture[f"trace_{index}_heading_mdeg"]
        trace_timestamps.append(ts)
        record_bytes = struct.pack("<Iiii", ts, x, y, heading)
        assert len(record_bytes) == 16
        assert record_bytes.hex() == fixture[f"trace_{index}_bytes_hex"]
        trace_fields = [str(ts), str(x), str(y), str(heading)]
        assert len(trace_fields) == len(protocol["trace_fields"])
        payload = (
            f"OK|RESULT|{fixture['summary_run_id']}|TRACE|ITEM|{index}|"
            + "|".join(trace_fields)
        )
        check_fixed_line(fixture[f"trace_{index}_line"], session, req_trace, payload)
    assert trace_timestamps == sorted(trace_timestamps)
    assert len(set(trace_timestamps)) == trace_count
    assert any(fixture[f"trace_{i}_x_mm"] < 0 or fixture[f"trace_{i}_y_mm"] < 0
               for i in range(trace_count))
    trace_end_payload = (
        f"OK|RESULT|{fixture['summary_run_id']}|TRACE|END|{trace_count}|{trace_count}"
    )
    check_fixed_line(fixture["trace_end_line"], session, req_trace, trace_end_payload)

    # SAMPLES complete 36-byte record and wire vector.
    sample_record = struct.pack(
        "<IIiiiihhhBBBBBB",
        fixture["sample_run_id"],
        fixture["sample_timestamp_ms"],
        fixture["sample_x_mm"],
        fixture["sample_y_mm"],
        fixture["sample_heading_mdeg"],
        fixture["sample_pm_course_milli"],
        fixture["sample_gas_adc"],
        fixture["sample_gas_permille"],
        fixture["sample_pm_adc"],
        fixture["sample_point_index"],
        fixture["sample_gas_quality"],
        fixture["sample_pm_quality"],
        fixture["sample_flags"],
        fixture["sample_reserved0"],
        fixture["sample_reserved1"],
    )
    assert len(sample_record) == 36
    assert sample_record.hex() == fixture["sample_bytes_hex"]
    assert fixture["sample_flags"] == protocol["sample_formulas"]["sample_flags_course"]
    gas_quality = protocol["sample_qualities"][fixture["sample_gas_quality"]]
    pm_quality = protocol["sample_qualities"][fixture["sample_pm_quality"]]
    sample_fields = [
        fixture["sample_point_index"],
        fixture["sample_timestamp_ms"],
        fixture["sample_x_mm"],
        fixture["sample_y_mm"],
        fixture["sample_heading_mdeg"],
        fixture["sample_gas_adc"],
        fixture["sample_gas_permille"],
        gas_quality,
        fixture["sample_pm_adc"],
        fixture["sample_pm_course_milli"],
        pm_quality,
    ]
    assert len(sample_fields) == len(protocol["sample_fields"])
    sample_payload = (
        f"OK|RESULT|{fixture['summary_run_id']}|SAMPLES|ITEM|0|"
        + "|".join(str(value) for value in sample_fields)
    )
    check_fixed_line(fixture["sample_item_line"], session, req_samples, sample_payload)
    sample_end_payload = (
        f"OK|RESULT|{fixture['summary_run_id']}|SAMPLES|END|1|1"
    )
    check_fixed_line(fixture["sample_end_line"], session, req_samples, sample_end_payload)
    assert protocol["response_fields"]["RESULT_SAMPLES_ITEM"][5:] == protocol["sample_fields"]

    # CAL1 126-byte blob and CRC-32.
    state = fixture["cal1_state"]
    assert sorted(state["wheel_map"]) == [1, 2, 3, 4]
    assert all(sign in (1, -1) for sign in state["encoder_sign"])
    assert all(sign in (1, -1) for sign in state["motor_sign"])
    payload = build_cal1_payload(state)
    cal1_crc = zlib.crc32(payload) & 0xFFFFFFFF
    assert f"{cal1_crc:08X}" == fixture["cal1_crc32_hex"]
    blob = struct.pack("<IHH", 0x314C4143, 1, 114) + payload + struct.pack("<I", cal1_crc)
    assert len(blob) == 126
    assert blob[:4] == b"CAL1"
    assert payload.hex() == fixture["cal1_payload_hex"]
    assert blob.hex() == fixture["cal1_blob_hex"]

    # Flash generation/slot layout: 24-byte header, CAL1 payload, commit word.
    generation = fixture["flash_generation"]
    length = fixture["flash_length"]
    assert generation == 1 and fixture["flash_slot"] == 0 and length == 126
    header_prefix = struct.pack("<IIII", 0x52434346, 1, length, generation)
    flash_crc = zlib.crc32(header_prefix + blob) & 0xFFFFFFFF
    assert f"{flash_crc:08X}" == fixture["flash_crc_hex"]
    header = header_prefix + struct.pack("<II", flash_crc, 0xC011CA1B)
    assert len(header) == 24
    assert header.hex() == fixture["flash_header_hex"]
    assert header[20:24].hex().upper() == fixture["flash_commit_hex"]
    page0 = header + blob + b"\xff" * (2048 - len(header) - len(blob))
    assert len(page0) == 2048
    assert page0[:152].hex() == fixture["flash_page0_prefix_hex"]
    assert page0[150:152] == b"\xff\xff"
    diag_payload = (
        f"1|{length}|{generation}|{fixture['flash_slot']}|{flash_crc:08X}|"
        f"1|0|{state['version']}|{state['complete']}|{state['calibrated']}|"
        f"{state['verified_mask']}|{protocol['fault_tokens'][0]}"
    )
    assert diag_payload == fixture["diag_payload"]
    check_fixed_line(
        fixture["diag_line"],
        session,
        req_diag,
        f"OK|CALIBRATE|DIAG|{diag_payload}",
    )

    print("test_shared_vectors PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
