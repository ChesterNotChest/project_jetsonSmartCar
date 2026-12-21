#!/usr/bin/env python3
"""Host test for tests/motion/calibration_diag.py and the action core vectors."""
from __future__ import annotations

import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import calibration_diag  # noqa: E402


class CalibrationDiagTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.exe = calibration_diag.build_diag()

    def run_commands(self, commands: list[str]) -> list[str]:
        return calibration_diag.run_diag(self.exe, commands)

    def test_full_sequence_and_field_order(self) -> None:
        commands = [
            "RESET",
            "SET_VERSION 1",
            "SET_MAP 1 2 3 4",
            "SET_SIGNS 1 1 1 1 1 1 1 1",
            "SET_WHEEL 0 5000 200 0 0",
            "SET_WHEEL 1 5000 200 0 0",
            "SET_WHEEL 2 5000 200 0 0",
            "SET_WHEEL 3 5000 200 0 0",
            "SET_TURN 1000 200 1000",
            "SET_LIMITS 200 4000",
            "GET STATUS",
            "GET MAP",
            "GET SIGNS",
            "GET WHEEL 2",
            "GET TURN",
            "GET LIMITS",
            "CHECK",
            "RAW 0 200 100",
            "GET TEST",
            "STOP",
            "GET TEST",
            "WHEEL 1 -100 200",
            "STOP",
            "STRAIGHT 100 100",
            "STOP",
            "TURN -20000 100",
            "STOP",
            "STRAIGHT_DISTANCE 1000 100",
            "STOP",
            "TURN_ANGLE 90000 20000",
            "STOP",
            "TURN_ANGLE -45000 15000",
            "STOP",
            "CLEAR_FAULT",
        ]
        out = self.run_commands(commands)
        for line in out:
            self.assertLessEqual(len(line.encode("utf-8")), 256, line)
        self.assertEqual(out[0], "OK|CALIBRATE|RESET|0")
        self.assertEqual(out[1], "OK|CALIBRATE|SET_VERSION|1|0")
        self.assertEqual(out[2], "OK|CALIBRATE|SET_MAP|1|2|3|4|0")
        self.assertEqual(
            out[3], "OK|CALIBRATE|SET_SIGNS|1|1|1|1|1|1|1|1|0"
        )
        self.assertEqual(out[4], "OK|CALIBRATE|SET_WHEEL|0|5000|200|0|0|0")
        self.assertEqual(out[9], "OK|CALIBRATE|SET_LIMITS|200|4000|0")
        self.assertEqual(
            out[10], "OK|CALIBRATE|GET|STATUS|1|1|0|0|NONE"
        )
        self.assertEqual(out[11], "OK|CALIBRATE|GET|MAP|1|2|3|4")
        self.assertEqual(
            out[12], "OK|CALIBRATE|GET|SIGNS|1|1|1|1|1|1|1|1"
        )
        self.assertEqual(
            out[13], "OK|CALIBRATE|GET|WHEEL|2|5000|200|0|0"
        )
        self.assertEqual(out[14], "OK|CALIBRATE|GET|TURN|1000|200|1000")
        self.assertEqual(out[15], "OK|CALIBRATE|GET|LIMITS|200|4000")
        self.assertEqual(out[16], "OK|CALIBRATE|CHECK|1|1|0")
        self.assertEqual(out[17], "OK|CALIBRATE|RAW|ACCEPTED|100")
        self.assertTrue(out[18].startswith("OK|CALIBRATE|GET|TEST|RUNNING|RAW|0|100|"))
        self.assertEqual(out[19], "OK|CALIBRATE|STOP|1")
        self.assertTrue(out[20].startswith("OK|CALIBRATE|GET|TEST|ABORTED|RAW|0|100|"))
        self.assertTrue(out[20].endswith("|STOPPED"))
        self.assertEqual(out[21], "OK|CALIBRATE|WHEEL|ACCEPTED|200")
        self.assertEqual(out[27], "OK|CALIBRATE|STRAIGHT_DISTANCE|ACCEPTED|30000")
        self.assertEqual(out[29], "OK|CALIBRATE|TURN_ANGLE|ACCEPTED|13500")
        self.assertEqual(out[31], "OK|CALIBRATE|TURN_ANGLE|ACCEPTED|9000")
        self.assertEqual(out[33], "OK|CALIBRATE|CLEAR_FAULT|0")

    def test_persistence_actions_with_real_flash_adapter(self) -> None:
        setup = [
            "RESET",
            "SET_VERSION 1",
            "SET_MAP 1 2 3 4",
            "SET_SIGNS 1 1 1 1 1 1 1 1",
            "SET_WHEEL 0 5000 200 0 0",
            "SET_WHEEL 1 5000 200 0 0",
            "SET_WHEEL 2 5000 200 0 0",
            "SET_WHEEL 3 5000 200 0 0",
            "SET_TURN 1000 200 1000",
            "SET_LIMITS 200 4000",
            "CHECK",
        ]
        commands = setup + [
            "LOAD",
            "SAVE",
            "SAVE",
            "DIAG",
            "DEFAULTS",
            "SAVE",
            "GET STATUS",
            "DIAG",
            "LOAD",
            "GET STATUS",
            "DIAG",
            "SAVE extra",
            "LOAD extra",
            "DEFAULTS extra",
            "DIAG extra",
        ]
        out = self.run_commands(commands)
        for line in out:
            self.assertLessEqual(len(line.encode("utf-8")), 256, line)
        base = len(setup)
        self.assertEqual(out[base + 0], "ERR|CALIBRATE|PERSIST_EMPTY")
        self.assertEqual(out[base + 1], "OK|CALIBRATE|SAVE|1|1")
        self.assertEqual(out[base + 2], "OK|CALIBRATE|SAVE|1|1")
        self.assertRegex(
            out[base + 3],
            r"^OK\|CALIBRATE\|DIAG\|1\|126\|1\|0\|[0-9A-F]{8}"
            r"\|1\|0\|1\|1\|1\|0\|NONE$",
        )
        self.assertEqual(out[base + 3],
                         "OK|CALIBRATE|DIAG|1|126|1|0|FD4BAF1C"
                         "|1|0|1|1|1|0|NONE")
        self.assertEqual(out[base + 4], "OK|CALIBRATE|DEFAULTS|0")
        self.assertEqual(out[base + 5], "ERR|CALIBRATE|NOT_CALIBRATED")
        self.assertEqual(
            out[base + 6], "OK|CALIBRATE|GET|STATUS|0|0|0|0|NONE"
        )
        self.assertRegex(
            out[base + 7],
            r"^OK\|CALIBRATE\|DIAG\|1\|126\|1\|0\|[0-9A-F]{8}"
            r"\|1\|0\|0\|0\|0\|0\|NONE$",
        )
        self.assertEqual(out[base + 8], "OK|CALIBRATE|LOAD|1|1")
        self.assertEqual(
            out[base + 9], "OK|CALIBRATE|GET|STATUS|1|1|1|0|NONE"
        )
        self.assertEqual(
            out[base + 10],
            "OK|CALIBRATE|DIAG|1|126|1|0|FD4BAF1C|1|0|1|1|1|0|NONE",
        )
        for idx in range(base + 11, base + 15):
            self.assertEqual(out[idx], "ERR|CALIBRATE|BAD_FRAME")

    def test_error_vectors(self) -> None:
        commands = [
            "NOPE",
            "RESET extra",
            "SET_VERSION 0",
            "SET_MAP 1 1 3 4",
            "SET_SIGNS 1 1 1 1 1 1 1 0",
            "SET_WHEEL 0 99 200 0 0",
            "SET_WHEEL 0 5000 200 201 0",
            "SET_TURN 1000 200 1000",
            "SET_LIMITS 200 199",
            "GET NOPE",
            "GET WHEEL",
            "GET WHEEL 4",
            "CHECK",
        ]
        out = self.run_commands(commands)
        self.assertEqual(out[0], "ERR|CALIBRATE|BAD_ACTION")
        self.assertEqual(out[1], "ERR|CALIBRATE|BAD_FRAME")
        self.assertEqual(out[2], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[3], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[4], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[5], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[6], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[8], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[9], "ERR|CALIBRATE|BAD_ACTION")
        self.assertEqual(out[10], "ERR|CALIBRATE|BAD_FRAME")
        self.assertEqual(out[11], "ERR|CALIBRATE|RANGE")
        self.assertEqual(out[12], "ERR|CALIBRATE|INCOMPLETE")


if __name__ == "__main__":
    unittest.main(verbosity=2)
