from pathlib import Path
import sys
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin  # noqa: F401
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import ZERO_SESSION, build_err
from tools.route_editor.run_state import RunState, RunStateStore
from tools.route_editor.serial_client import BaseTransport


class SilentTransport(BaseTransport):
    def __init__(self):
        self._open = False
        self.open_count = 0
        self.close_count = 0

    def open(self) -> None:
        self._open = True
        self.open_count += 1

    def close(self) -> None:
        self._open = False
        self.close_count += 1

    @property
    def is_open(self) -> bool:
        return self._open

    def read(self) -> bytes:
        if not self._open:
            raise RuntimeError("closed")
        return b""

    def write(self, data: bytes) -> None:
        if not self._open:
            raise RuntimeError("closed")


class FirstTimeoutThenHealthyTransport(MockMcuTransport):
    def __init__(self, mcu):
        super().__init__(mcu)
        self.healthy = False
        self.dropped_writes = 0

    def write(self, data: bytes) -> None:
        if not self.healthy:
            self.dropped_writes += 1
            with self._lock:
                self.tx_writes.append(bytes(data))
            return
        super().write(data)


class OpenRaisesTransport(BaseTransport):
    def __init__(self):
        self.close_count = 0

    def open(self) -> None:
        raise RuntimeError("open exploded")

    def close(self) -> None:
        self.close_count += 1

    @property
    def is_open(self) -> bool:
        return False

    def read(self) -> bytes:
        return b""

    def write(self, data: bytes) -> None:
        pass


class ConnectionCleanupTests(TempEnvMixin, unittest.TestCase):
    def make_controller(self, *, timeout=0.03, max_retries=0, saved=None):
        store_path = self.tmp_dir / "state" / "last_run.json"
        if saved is not None:
            RunStateStore(store_path).save(saved)
        return EditorController(
            state_store=RunStateStore(store_path),
            timeout=timeout,
            max_retries=max_retries,
            auto_load_flash_on_connect=False,
        )

    def saved_state(self):
        return RunState(
            session_token="1122334455667788",
            request_counter=40,
            route_id=3,
            run_id=2,
            route_path=str(self.tmp_dir / "route.json"),
            calibration_path=str(self.tmp_dir / "cal.json"),
        )

    def assert_released(self, ctl, transport):
        self.assertFalse(transport.is_open)
        self.assertGreaterEqual(transport.close_count, 1)
        self.assertFalse(ctl.connected)
        self.assertFalse(ctl.bound)
        self.assertIsNone(ctl.client)

    def test_handshake_timeout_releases_port_and_preserves_session_state(self):
        ctl = self.make_controller(saved=self.saved_state())
        transport = SilentTransport()
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="FAKE")
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assert_released(ctl, transport)
        # Local session and persisted state survive for the next reconnect.
        self.assertEqual(ctl.session_token, "1122334455667788")
        self.assertEqual(ctl.run_state.session_token, "1122334455667788")
        self.assertEqual(ctl.route_path, str(self.tmp_dir / "route.json"))
        self.assertEqual(ctl.calibration_path, str(self.tmp_dir / "cal.json"))
        stored = RunStateStore(self.tmp_dir / "state" / "last_run.json").load()
        self.assertEqual(stored.session_token, "1122334455667788")
        self.assertGreaterEqual(stored.request_counter, 41)
        # Immediate reopen with a fresh working link succeeds.
        mcu = MockMCU(auto_load_flash=False)
        t2 = MockMcuTransport(mcu)
        status = ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertEqual(status.state, "idle")

    def test_handshake_timeout_then_same_transport_reopens(self):
        mcu = MockMCU(auto_load_flash=False)
        transport = FirstTimeoutThenHealthyTransport(mcu)
        ctl = self.make_controller(timeout=0.02, max_retries=0)
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assertGreaterEqual(transport.dropped_writes, 1)
        self.assert_released(ctl, transport)
        # The same transport can be opened again right after the cleanup.
        transport.healthy = True
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(transport.open_count, 2)
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertEqual(status.state, "idle")
        self.assertEqual(mcu.session_token, ctl.session_token)

    def test_open_error_session_busy_releases_port_and_reconnect_works(self):
        class SessionBusyOpenMCU(MockMCU):
            def _cmd_open(self, frame, response_session):
                return build_err(
                    response_session, frame.request, "OPEN", "SESSION_BUSY"
                )

        mcu = SessionBusyOpenMCU(auto_load_flash=False)
        transport = MockMcuTransport(mcu)
        ctl = self.make_controller()
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(ctx.exception.code, "SESSION_BUSY")
        self.assertEqual(ctx.exception.stage, "OPEN")
        self.assert_released(ctl, transport)
        self.assertIsNone(mcu.session_token)
        # Proposed token/request watermark was persisted before OPEN and is
        # retained for the next reconnect attempt.
        stored = RunStateStore(self.tmp_dir / "state" / "last_run.json").load()
        self.assertNotEqual(stored.session_token, ZERO_SESSION)
        self.assertGreaterEqual(stored.request_counter, 3)
        # Subsequent open against a healthy board succeeds using a new token.
        mcu2 = MockMCU(auto_load_flash=False)
        t2 = MockMcuTransport(mcu2)
        status = ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertEqual(status.state, "idle")
        self.assertNotEqual(ctl.session_token, stored.session_token)

    def test_unexpected_handshake_exception_releases_and_can_reopen(self):
        mcu = MockMCU(auto_load_flash=False)
        transport = MockMcuTransport(mcu)
        ctl = self.make_controller()
        with mock.patch.object(
            ctl, "_handshake", side_effect=RuntimeError("boom")
        ):
            with self.assertRaises(ControllerError) as ctx:
                ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(ctx.exception.code, "HANDSHAKE_FAILED")
        self.assertIn("boom", ctx.exception.message)
        self.assert_released(ctl, transport)
        # Retry with the same controller and a new transport works normally.
        t2 = MockMcuTransport(mcu)
        status = ctl.connect_transport(t2, port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertEqual(status.state, "idle")

    def test_open_failure_also_releases_client_and_client_reference(self):
        ctl = self.make_controller(saved=self.saved_state())
        transport = OpenRaisesTransport()
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="FAKE")
        self.assertEqual(ctx.exception.code, "OPEN_FAILED")
        self.assertFalse(ctl.connected)
        self.assertFalse(ctl.bound)
        self.assertIsNone(ctl.client)
        self.assertEqual(ctl.session_token, "1122334455667788")
        # Direct reopen of a working transport succeeds immediately.
        mcu = MockMCU(auto_load_flash=False)
        status = ctl.connect_transport(MockMcuTransport(mcu), port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertEqual(status.state, "idle")

    def test_occupied_other_token_stays_observable_and_preserves_state(self):
        # Normal protocol SESSION_BUSY (non-zero other token) keeps the bound
        # observation path open, preserving the local token for later reset.
        mcu = MockMCU(auto_load_flash=False)
        t_other = MockMcuTransport(mcu)
        other_frames = __import__(
            "tools.route_editor.protocol", fromlist=["encode_frame"]
        ).encode_frame("AAAABBBBCCCCDDDD", 1, "OPEN", [])
        t_other.write(other_frames)
        self.assertEqual(mcu.session_token, "AAAABBBBCCCCDDDD")
        ctl = self.make_controller(saved=self.saved_state())
        transport = MockMcuTransport(mcu)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertFalse(ctl.bound)
        self.assertEqual(ctl.occupied_token, "AAAABBBBCCCCDDDD")
        self.assertEqual(ctl.session_token, "1122334455667788")
        self.assertEqual(status.session_token, "AAAABBBBCCCCDDDD")
        self.assertEqual(ctl.refresh_status().state, "idle")
        # After MCU reset the same controller reconnects and binds a new token.
        ctl.disconnect(silent=True)
        mcu.reset()
        status2 = ctl.connect_transport(MockMcuTransport(mcu), port_label="MOCK")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)
        self.assertNotEqual(ctl.session_token, "1122334455667788")
        self.assertEqual(status2.session_token, ctl.session_token)


if __name__ == "__main__":
    unittest.main()
