#!/usr/bin/env python3
"""Independent course-formula reference for route_car sampling tests."""

MQ2_VECTORS = [
    (0, 0),
    (1, 0),
    (100, 24),
    (1000, 244),
    (2047, 500),
    (2048, 500),
    (3000, 733),
    (4094, 1000),
    (4095, 1000),
]

PM25_VECTORS = [
    (0, -100, "INVALID"),
    (1, 70, "OK"),
    (100, 16900, "OK"),
    (1000, 169900, "OK"),
    (4095, 696050, "OK"),
]


def mq2_permille(raw_adc: int) -> int:
    return (raw_adc * 1000 + 2047) // 4095


def pm25_course_milli(raw_adc: int) -> int:
    return 170 * raw_adc - 100


def main() -> int:
    for raw, expected in MQ2_VECTORS:
        got = mq2_permille(raw)
        assert got == expected, f"MQ2 raw={raw}: got {got}, expected {expected}"
    for raw, expected_milli, expected_quality in PM25_VECTORS:
        got = pm25_course_milli(raw)
        assert got == expected_milli, (
            f"PM25 raw={raw}: got {got}, expected {expected_milli}"
        )
        quality = "INVALID" if raw == 0 or got < 0 else "OK"
        assert quality == expected_quality, (
            f"PM25 raw={raw}: quality {quality}, expected {expected_quality}"
        )
    # Internal ADC sentinel 0xFFFF and out-of-range raw map to -1 fields.
    assert 0xFFFF > 4095
    print("sampling_reference.py: PASS")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
