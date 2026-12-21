"""Contract probes for cross-component mismatches found by the integration harness.

These tests intentionally assert the documented contract.  Failures here are
diagnostic: each one identifies a real incompatibility between the C firmware,
the Python client/controller, the Python simulator, or a documented invariant.
"""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from interop_helpers import (
    McuSession,
    corrupt_both_flash_slots,
    make_calibration,
    make_line_route,
    write_run_state,
)
from pipe_transport import PipeMcuTransport
from route_editor.controller import EditorController
from route_editor.run_state import RunStateStore
from route_editor.serial_client import SerialClient


class ContractDefectTests(unittest.TestCase):
    def setUp(self) -> None:
        self._tmp = tempfile.TemporaryDirectory(prefix="route_car_defect_")
        self.addCleanup(self._tmp.cleanup)
        self.tmp = Path(self._tmp.name)
        self.flash = self.tmp / "flash.bin"
        self.sessions: list[McuSession] = []

    def tearDown(self) -> None:
        for session in self.sessions:
            session.close()

    def _start(self, env=None, *, handshake=True, token=None) -> McuSession:
        session = McuSession(self.flash, env=env)
        self.sessions.append(session)
        session.start(handshake=handshake, token=token)
        return session

    def test_controller_handshake_uses_monotonic_request_after_zero_status(self) -> None:
        """Fresh EditorController must bind against the real C route service."""
        transport = PipeMcuTransport({"PIPE_MCU_FLASH": str(self.flash)})
        ctl = EditorController(
            state_store=RunStateStore(self.tmp / "state" / "last_run.json"),
            timeout=1.5,
            max_retries=0,
            auto_load_flash_on_connect=False,
        )
        try:
            status = ctl.connect_transport(transport, port_label="PIPE")
        except Exception as exc:  # noqa: BLE001
            self.fail(
                "EditorController.connect_transport failed against real C "
                "empty MCU (handshake request-id incompatibility): "
                f"{type(exc).__name__}: {exc}"
            )
        finally:
            try:
                ctl.disconnect(silent=True)
            except Exception:
                pass
        self.assertEqual(status.session_token, ctl.session_token)

    def test_controller_commit_uses_decimal_route_crc(self) -> None:
        """Controller COMMIT field must follow decimal-number contract."""
        token = "1122334455667788"
        raw = McuSession(self.flash)
        self.sessions.append(raw)
        raw.transport = PipeMcuTransport({"PIPE_MCU_FLASH": str(self.flash)})
        raw.client = SerialClient(
            transport=raw.transport, timeout=1.5, max_retries=0
        )
        raw.client.open()
        raw.request_counter = 0
        raw.handshake(token=token)

        write_run_state(
            self.tmp / "state" / "last_run.json",
            session_token=token,
            request_counter=500,
        )
        # Hand the open transport to the controller without closing the pipe.
        shared_transport = raw.transport
        raw.client.close(release_transport=False)
        raw.client = None
        raw.transport = None

        ctl = EditorController(
            state_store=RunStateStore(self.tmp / "state" / "last_run.json"),
            timeout=1.5,
            max_retries=0,
            auto_load_flash_on_connect=False,
        )
        ctl.connect_transport(shared_transport, port_label="PIPE")
        ctl.upload_calibration(make_calibration(version=7, counts_per_m=6000))
        route = make_line_route(end_y=120, speed=100, sample_final=True)
        route_path = self.tmp / "route.json"
        try:
            outcome = ctl.execute_route(route_path, route)
        except Exception as exc:  # noqa: BLE001
            ctl.disconnect(silent=True)
            self.fail(
                "EditorController.execute_route failed at COMMIT against real "
                f"C (route_crc encoding mismatch?): {type(exc).__name__}: {exc}"
            )
        ctl.disconnect(silent=True)
        self.assertTrue(outcome.accepted)

    def test_persistence_actions_reject_extra_arguments(self) -> None:
        session = self._start()
        session.upload_calibration(make_calibration())
        session.must_ok("CALIBRATE", ["CHECK"])
        actual = {}
        for action in ("SAVE", "LOAD", "DEFAULTS", "DIAG"):
            response = session.call("CALIBRATE", [action, "extra"]).response
            self.assertIsNotNone(response, action)
            actual[action] = (
                response.verb,
                response.fields[0],
                response.fields[1] if len(response.fields) > 1 else "",
            )
        # Contract: SAVE/LOAD/DEFAULTS/DIAG take zero arguments.
        self.assertEqual(
            actual,
            {
                "SAVE": ("ERR", "CALIBRATE", "BAD_FRAME"),
                "LOAD": ("ERR", "CALIBRATE", "BAD_FRAME"),
                "DEFAULTS": ("ERR", "CALIBRATE", "BAD_FRAME"),
                "DIAG": ("ERR", "CALIBRATE", "BAD_FRAME"),
            },
        )

    def test_corrupt_both_flash_pages_load_reports_flash_io(self) -> None:
        session = self._start()
        session.upload_calibration(make_calibration())
        session.must_ok("CALIBRATE", ["SAVE"])
        session.close()
        corrupt_both_flash_slots(self.flash)

        session2 = self._start(token="2233445566778899")
        diag = session2.must_ok("CALIBRATE", ["DIAG"]).response
        self.assertEqual(diag.fields[7:9], ("0", "0"))
        loaded = session2.call("CALIBRATE", ["LOAD"]).response
        self.assertIsNotNone(loaded)
        # Contract: record checksum/read failure with no valid page => FLASH_IO.
        self.assertEqual(loaded.fields, ("CALIBRATE", "FLASH_IO"))

    def test_foreign_open_cannot_poison_active_session_request_highwater(self) -> None:
        session = self._start(token="1122334455667788")
        foreign = session.client.exchange(
            "OPEN",
            [],
            session="AAAABBBBCCCCDDDD",
            expected_session=None,
            request_id=1000,
            max_retries=0,
        )
        self.assertIsNotNone(foreign.response)
        self.assertEqual(foreign.response.fields, ("OPEN", "SESSION_BUSY"))
        active = session.call(
            "CALIBRATE", ["GET", "STATUS"], request_id=session.alloc_request()
        )
        self.assertIsNotNone(active.response)
        self.assertTrue(active.response.is_ok, active.response)

    def test_mock_mcu_persistence_shapes_match_real_contract(self) -> None:
        from route_editor.mock_mcu import MockMCU, MockMcuTransport
        from route_editor.calibration import build_upload_actions

        mcu = MockMCU(auto_load_flash=False)
        client = SerialClient(
            transport=MockMcuTransport(mcu), timeout=1.0, max_retries=0
        )
        client.open()
        problems: list[str] = []
        next_req = 0

        def exch(verb, fields, session, expected):
            nonlocal next_req
            next_req += 1
            res = client.exchange(
                verb, fields, session=session, expected_session=expected,
                request_id=next_req, max_retries=0,
            )
            return res.response

        try:
            token = "1122334455667788"
            exch("STATUS", [], "0000000000000000", None)
            exch("OPEN", [], token, token)
            for action in build_upload_actions(make_calibration()):
                response = exch("CALIBRATE", action.fields, token, token)
                if response is None or not response.is_ok:
                    problems.append(f"upload {action.action}: {response}")
                    break
            save = exch("CALIBRATE", ["SAVE"], token, token)
            diag = exch("CALIBRATE", ["DIAG"], token, token)
            defaults = exch("CALIBRATE", ["DEFAULTS"], token, token)
            if save is None or save.fields[0] != "CALIBRATE" or len(save.fields) != 4:
                problems.append(f"SAVE shape: {save.fields if save else None}")
            if diag is None or diag.fields[:2] != ("CALIBRATE", "DIAG"):
                problems.append(f"DIAG shape: {diag.fields if diag else None}")
            if defaults is None or defaults.fields != ("CALIBRATE", "DEFAULTS", "0"):
                problems.append(
                    f"DEFAULTS shape: {defaults.fields if defaults else None}"
                )
        finally:
            client.close()
        self.assertEqual(problems, [])


if __name__ == "__main__":
    unittest.main()
