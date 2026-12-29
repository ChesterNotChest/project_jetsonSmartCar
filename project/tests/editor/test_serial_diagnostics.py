"""Serial diagnostics tests using mock transports only (no real COM port)."""

from __future__ import annotations

import json
import os
from pathlib import Path
import sys
import threading
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin  # noqa: F401
from tools.route_editor import controller as controller_mod
from tools.route_editor.controller import ControllerError, EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import (
    ZERO_SESSION,
    build_err,
    build_ok,
    decode_frame,
    encode_frame,
)
from tools.route_editor.run_state import RunStateStore
from tools.route_editor.serial_client import (
    BaseTransport,
    MockTransport,
    SerialClient,
    SerialClientError,
    TransportError,
)


class ScriptedTransport(BaseTransport):
    """In-memory transport whose writes trigger scripted RX bytes."""

    def __init__(self, on_write=None):
        self.on_write = on_write
        self._lock = threading.Lock()
        self._rx = bytearray()
        self._open = False
        self.open_count = 0
        self.close_count = 0
        self.tx_writes: list[bytes] = []

    def open(self) -> None:
        with self._lock:
            self._open = True
            self.open_count += 1

    def close(self) -> None:
        with self._lock:
            self._open = False
            self.close_count += 1

    @property
    def is_open(self) -> bool:
        with self._lock:
            return self._open

    def inject(self, data: bytes) -> None:
        with self._lock:
            self._rx.extend(data)

    def read(self) -> bytes:
        with self._lock:
            if not self._open:
                raise TransportError("DISCONNECTED", "模拟串口已关闭")
            if not self._rx:
                return b""
            data = bytes(self._rx)
            self._rx.clear()
            return data

    def write(self, data: bytes) -> None:
        with self._lock:
            if not self._open:
                raise TransportError("DISCONNECTED", "模拟串口已关闭")
            payload = bytes(data)
            self.tx_writes.append(payload)
        callback = self.on_write
        if callback is not None:
            callback(payload)


class SerialDiagnosticsTests(TempEnvMixin, unittest.TestCase):
    def make_controller(
        self,
        *,
        timeout: float = 0.03,
        max_retries: int = 0,
        debug_dir=None,
        on_log=None,
        auto_load_flash_on_connect: bool = False,
    ) -> EditorController:
        store_path = self.tmp_dir / "state" / "last_run.json"
        return EditorController(
            state_store=RunStateStore(store_path),
            timeout=timeout,
            max_retries=max_retries,
            auto_load_flash_on_connect=auto_load_flash_on_connect,
            debug_dir=(
                self.tmp_dir / "debug" if debug_dir is None else debug_dir
            ),
            on_log=on_log,
        )

    def debug_dir(self) -> Path:
        return self.tmp_dir / "debug"

    def test_zero_rx_timeout_writes_diagnostic_and_survives_disconnect(self):
        logs = []
        ctl = self.make_controller(
            timeout=0.025, max_retries=1, on_log=logs.append
        )
        transport = ScriptedTransport()
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="COM9")
        error = ctx.exception
        self.assertEqual(error.code, "TIMEOUT")
        self.assertEqual(error.stage, "HANDSHAKE")
        self.assertIn("STATUS 探测无响应", error.message)
        self.assertFalse(ctl.connected)
        self.assertFalse(ctl.bound)
        self.assertIsNone(ctl.client)
        self.assertFalse(transport.is_open)
        self.assertGreaterEqual(transport.close_count, 1)
        self.assertEqual(len(transport.tx_writes), 2)

        diag = ctl.get_diagnostics()
        failure = diag["last_connection_failure"]
        self.assertIsNotNone(failure)
        self.assertEqual(failure["code"], "TIMEOUT")
        self.assertEqual(failure["stage"], "HANDSHAKE")
        self.assertIn("STATUS 探测无响应", failure["message"])
        self.assertIn("ZERO_RX", failure["observation_codes"])
        self.assertEqual(failure["serial"]["tx_frames"], 2)
        self.assertEqual(failure["serial"]["tx_bytes"], len(transport.tx_writes[0]) * 2)
        self.assertEqual(failure["serial"]["rx_bytes"], 0)
        tx_entries = [
            entry
            for entry in failure["serial_trace"]
            if entry["direction"] == "TX"
        ]
        self.assertEqual(len(tx_entries), 2)
        for entry in tx_entries:
            self.assertRegex(entry["time"], r"Z$")
            self.assertEqual(entry["direction"], "TX")
            self.assertEqual(entry["hex"], transport.tx_writes[0].hex())
            self.assertIn("STATUS", entry["text"])
            self.assertEqual(entry["length"], len(transport.tx_writes[0]))
        self.assertFalse(
            any(
                entry["direction"] == "RX"
                for entry in failure["serial_trace"]
            )
        )

        path = Path(failure["diagnostic_path"])
        self.assertTrue(path.is_absolute())
        self.assertTrue(path.is_file())
        self.assertEqual(
            path.parent.resolve(), self.debug_dir().resolve()
        )
        payload = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(payload["failure"]["code"], "TIMEOUT")
        self.assertEqual(payload["failure"]["message"], "STATUS 探测无响应")
        self.assertEqual(payload["failure"]["stage"], "HANDSHAKE")
        self.assertIn("ZERO_RX", payload["failure"]["observation_codes"])
        self.assertTrue(payload["failure"]["serial_trace"])
        self.assertIn("controller", payload)

        log_text = "\n".join(entry.format() for entry in logs)
        self.assertIn(str(path), log_text)

        ctl.disconnect()
        diag_after = ctl.get_diagnostics()
        self.assertEqual(
            diag_after["last_connection_failure"]["code"], "TIMEOUT"
        )
        self.assertEqual(
            diag_after["last_connection_failure"]["diagnostic_path"],
            str(path),
        )
        self.assertTrue(diag_after["serial_trace"])
        self.assertEqual(diag_after["last_diagnostics_path"], str(path))

    def test_plain_boot_text_rx_is_distinguished_from_bad_protocol_frames(self):
        transport = ScriptedTransport()
        injected = [False]
        boot_text = b"BOOT route_car ready\r\n"

        def respond(data: bytes) -> None:
            if not injected[0]:
                injected[0] = True
                transport.inject(boot_text)

        transport.on_write = respond
        ctl = self.make_controller(timeout=0.03, max_retries=0)
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="COM9")
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assertEqual(ctx.exception.stage, "HANDSHAKE")

        diag = ctl.get_diagnostics()
        failure = diag["last_connection_failure"]
        self.assertIn("PLAIN_TEXT_RX", failure["observation_codes"])
        self.assertNotIn("ZERO_RX", failure["observation_codes"])
        self.assertNotIn("BAD_FRAME_RX", failure["observation_codes"])
        self.assertEqual(failure["serial"]["rx_bytes"], len(boot_text))
        self.assertEqual(failure["serial"]["frames"], 0)
        self.assertEqual(failure["serial"]["rx_frames"], 0)
        self.assertGreaterEqual(failure["serial"]["bad_frame"], 1)
        rx_entries = [
            entry
            for entry in failure["serial_trace"]
            if entry["direction"] == "RX"
        ]
        self.assertEqual(len(rx_entries), 1)
        rx = rx_entries[0]
        self.assertEqual(rx["hex"], boot_text.hex())
        self.assertIn("BOOT route_car ready", rx["text"])
        self.assertIn("\\r\\n", rx["text"])
        self.assertRegex(rx["time"], r"Z$")
        self.assertTrue(Path(failure["diagnostic_path"]).is_file())

    def test_bad_crc_frame_is_retained_in_trace_and_recent_issues(self):
        transport = ScriptedTransport()

        def respond(data: bytes) -> None:
            frame = decode_frame(data)
            good = build_ok(
                frame.session,
                frame.request,
                "STATUS",
                ["idle", 0, 0, -1, 0, "NONE", 0],
            )
            bad_crc = b"0000" if good[-5:-1] != b"0000" else b"FFFF"
            transport.inject(good[:-5] + bad_crc + b"\n")

        transport.on_write = respond
        ctl = self.make_controller(timeout=0.04, max_retries=1)
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="COM9")
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assertEqual(ctx.exception.stage, "HANDSHAKE")

        diag = ctl.get_diagnostics()
        failure = diag["last_connection_failure"]
        self.assertIn("BAD_CRC_FRAMES", failure["observation_codes"])
        self.assertGreaterEqual(failure["serial"]["bad_crc"], 1)
        rx_entries = [
            entry
            for entry in failure["serial_trace"]
            if entry["direction"] == "RX"
        ]
        self.assertGreaterEqual(len(rx_entries), 1)
        self.assertEqual(
            failure["serial"]["rx_bytes"],
            sum(entry["length"] for entry in rx_entries),
        )
        self.assertTrue(failure["serial_issues"])
        bad_crc_issues = [
            issue
            for issue in failure["serial_issues"]
            if issue["code"] == "BAD_CRC"
        ]
        self.assertTrue(bad_crc_issues)
        issue = bad_crc_issues[0]
        self.assertRegex(issue["time"], r"Z$")
        self.assertTrue(issue["hex"])
        self.assertIn("@1|", issue["text"])
        self.assertTrue(Path(failure["diagnostic_path"]).is_file())

    def test_err_response_frame_is_recorded(self):
        transport = ScriptedTransport()

        def respond(data: bytes) -> None:
            frame = decode_frame(data)
            transport.inject(
                build_err(frame.session, frame.request, "STATUS", "BAD_SESSION")
            )

        transport.on_write = respond
        ctl = self.make_controller(timeout=0.04, max_retries=0)
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="COM9")
        self.assertEqual(ctx.exception.code, "BAD_SESSION")
        self.assertEqual(ctx.exception.stage, "HANDSHAKE")
        self.assertFalse(ctl.connected)
        self.assertIsNone(ctl.client)

        failure = ctl.get_diagnostics()["last_connection_failure"]
        self.assertEqual(failure["code"], "BAD_SESSION")
        self.assertIn("ERROR_FRAME_RX", failure["observation_codes"])
        self.assertEqual(failure["serial"]["rx_err_frames"], 1)
        self.assertEqual(failure["serial"]["rx_frames"], 1)
        rx_entries = [
            entry
            for entry in failure["serial_trace"]
            if entry["direction"] == "RX"
        ]
        self.assertTrue(rx_entries)
        self.assertIn("ERR|STATUS|BAD_SESSION", rx_entries[0]["text"])
        self.assertTrue(Path(failure["diagnostic_path"]).is_file())

    def test_mismatched_session_response_is_distinguished(self):
        transport = ScriptedTransport()

        def respond(data: bytes) -> None:
            frame = decode_frame(data)
            if frame.verb == "STATUS":
                transport.inject(
                    build_ok(
                        ZERO_SESSION,
                        frame.request,
                        "STATUS",
                        ["idle", 0, 0, -1, 0, "NONE", 0],
                    )
                )
            elif frame.verb == "OPEN":
                transport.inject(
                    build_ok(
                        "DEADBEEFCAFEBABE",
                        frame.request,
                        "OPEN",
                        ["idle", 0, 0, 0],
                    )
                )

        transport.on_write = respond
        ctl = self.make_controller(timeout=0.03, max_retries=1)
        with self.assertRaises(ControllerError) as ctx:
            ctl.connect_transport(transport, port_label="COM9")
        self.assertEqual(ctx.exception.code, "TIMEOUT")
        self.assertEqual(ctx.exception.stage, "OPEN")
        self.assertFalse(ctl.connected)
        self.assertIsNone(ctl.client)

        failure = ctl.get_diagnostics()["last_connection_failure"]
        self.assertEqual(failure["code"], "TIMEOUT")
        self.assertEqual(failure["stage"], "OPEN")
        self.assertIn("RESPONSE_MISMATCH", failure["observation_codes"])
        self.assertGreaterEqual(failure["serial"]["bad_session"], 1)
        self.assertGreaterEqual(failure["serial"]["frames"], 2)
        self.assertEqual(failure["request"]["verb"], "OPEN")
        self.assertGreaterEqual(
            len(
                [
                    entry
                    for entry in failure["serial_trace"]
                    if entry["direction"] == "RX"
                ]
            ),
            2,
        )
        self.assertTrue(Path(failure["diagnostic_path"]).is_file())

    def test_successful_handshake_has_clean_trace_and_no_failure_file(self):
        mcu = MockMCU(auto_load_flash=False)
        ctl = self.make_controller(
            timeout=0.3,
            max_retries=0,
            auto_load_flash_on_connect=False,
        )
        transport = MockMcuTransport(mcu)
        status = ctl.connect_transport(transport, port_label="MOCK")
        self.assertEqual(status.state, "idle")
        self.assertTrue(ctl.connected)
        self.assertTrue(ctl.bound)

        diag = ctl.get_diagnostics()
        self.assertIsNone(diag["last_connection_failure"])
        self.assertIsNone(diag["last_diagnostics_path"])
        stats = diag["serial"]
        self.assertGreater(stats["tx_frames"], 0)
        self.assertGreater(stats["tx_bytes"], 0)
        self.assertGreater(stats["rx_bytes"], 0)
        self.assertGreater(stats["frames"], 0)
        self.assertGreater(stats["rx_ok_frames"], 0)
        trace = diag["serial_trace"]
        self.assertTrue(any(entry["direction"] == "TX" for entry in trace))
        self.assertTrue(any(entry["direction"] == "RX" for entry in trace))
        for entry in trace:
            self.assertRegex(entry["time"], r"Z$")
            self.assertIn(entry["direction"], ("TX", "RX"))
            self.assertIn("hex", entry)
            self.assertIn("text", entry)
            self.assertEqual(
                len(bytes.fromhex(entry["hex"])),
                min(entry["length"], 256),
            )
        self.assertFalse(
            list(self.debug_dir().glob("serial_failure_*.json"))
        )
        ctl.disconnect()
        diag_after = ctl.get_diagnostics()
        self.assertFalse(diag_after["connected"])
        self.assertIsNone(diag_after["last_connection_failure"])
        self.assertTrue(diag_after["serial_trace"])

    def test_diagnostic_write_failure_keeps_original_failure_visible(self):
        logs = []
        ctl = self.make_controller(
            timeout=0.02, max_retries=0, on_log=logs.append
        )
        transport = ScriptedTransport()
        with mock.patch.object(
            controller_mod,
            "atomic_write_text",
            side_effect=OSError("disk full"),
        ):
            with self.assertRaises(ControllerError) as ctx:
                ctl.connect_transport(transport, port_label="COM9")
        error = ctx.exception
        self.assertEqual(error.code, "TIMEOUT")
        self.assertEqual(error.stage, "HANDSHAKE")
        self.assertIn("STATUS 探测无响应", error.message)
        self.assertFalse(ctl.connected)
        self.assertIsNone(ctl.client)
        self.assertFalse(transport.is_open)

        failure = ctl.get_diagnostics()["last_connection_failure"]
        self.assertEqual(failure["code"], "TIMEOUT")
        self.assertEqual(failure["message"], "STATUS 探测无响应")
        self.assertEqual(failure["stage"], "HANDSHAKE")
        self.assertIsNone(failure["diagnostic_path"])
        self.assertIn("disk full", failure["diagnostic_save_error"])
        attempt = Path(failure["diagnostic_attempt_path"])
        self.assertTrue(attempt.is_absolute())
        self.assertEqual(
            attempt.parent.resolve(), self.debug_dir().resolve()
        )
        self.assertFalse(attempt.exists())
        self.assertFalse(
            list(self.debug_dir().glob("serial_failure_*.json"))
        )
        log_text = "\n".join(entry.format() for entry in logs)
        self.assertIn("TIMEOUT", log_text)
        self.assertIn("STATUS 探测无响应", log_text)
        self.assertIn("保存失败", log_text)
        self.assertIn(str(attempt), log_text)
        self.assertIn("disk full", log_text)

    def test_default_diagnostics_dir_uses_localappdata_route_editor_debug(self):
        local = self.tmp_dir / "localappdata"
        with mock.patch.dict(
            os.environ,
            {
                "LOCALAPPDATA": str(local),
                "ROUTE_EDITOR_DEBUG_DIR": "",
            },
        ):
            self.assertEqual(
                controller_mod.default_diagnostics_dir(),
                local / "RouteEditor" / "debug",
            )
            ctl = EditorController(
                state_store=RunStateStore(
                    self.tmp_dir / "state" / "default.json"
                ),
                timeout=0.02,
                max_retries=0,
                auto_load_flash_on_connect=False,
            )
            transport = ScriptedTransport()
            with self.assertRaises(ControllerError):
                ctl.connect_transport(transport, port_label="COM9")
            failure = ctl.get_diagnostics()["last_connection_failure"]
            path = Path(failure["diagnostic_path"])
            self.assertTrue(path.is_file())
            self.assertEqual(
                path.parent.resolve(),
                (local / "RouteEditor" / "debug").resolve(),
            )

    def test_raw_trace_is_bounded_and_entries_are_truncated(self):
        transport = MockTransport()

        def respond(data: bytes) -> None:
            frame = decode_frame(data)
            transport.inject(
                build_ok(frame.session, frame.request, "STATUS", ["ready"])
            )

        transport.on_write = respond
        client = SerialClient(
            transport,
            timeout=0.1,
            max_retries=0,
            trace_limit=4,
            trace_entry_bytes=8,
        )
        client.open()
        self.addCleanup(client.close)
        for _ in range(3):
            result = client.exchange("STATUS", [], "1234567890ABCDEF")
            self.assertTrue(result.ok)
        diag = client.get_diagnostics()
        self.assertEqual(diag["trace_limit"], 4)
        self.assertEqual(diag["trace_entry_bytes_limit"], 8)
        self.assertEqual(len(diag["trace"]), 4)
        self.assertGreaterEqual(diag["trace_dropped"], 2)
        self.assertEqual(
            diag["stats"]["trace_dropped"], diag["trace_dropped"]
        )
        for entry in diag["trace"]:
            self.assertIn(entry["direction"], ("TX", "RX"))
            self.assertRegex(entry["time"], r"Z$")
            self.assertLessEqual(len(entry["hex"]), 16)
        self.assertTrue(
            any(
                entry["truncated"] and entry["length"] > 8
                for entry in diag["trace"]
            )
        )

    def test_decode_exception_is_recorded_and_reader_recovers(self):
        transport = MockTransport()

        def respond(data: bytes) -> None:
            frame = decode_frame(data)
            transport.inject(
                build_ok(frame.session, frame.request, "STATUS", ["ready"])
            )

        transport.on_write = respond
        client = SerialClient(transport, timeout=0.06, max_retries=1)
        client.open()
        self.addCleanup(client.close)
        original_feed = client._decoder.feed
        state = {"failed": False}

        def flaky_feed(data):
            if not state["failed"]:
                state["failed"] = True
                raise RuntimeError("decode boom")
            return original_feed(data)

        with mock.patch.object(
            client._decoder, "feed", side_effect=flaky_feed
        ):
            result = client.exchange("STATUS", [], "1234567890ABCDEF")
        self.assertTrue(result.ok)
        self.assertEqual(result.attempts, 2)
        diag = client.get_diagnostics()
        self.assertEqual(diag["stats"]["decode_errors"], 1)
        self.assertTrue(
            any(
                issue["code"] == "DECODE_EXCEPTION"
                and "decode boom" in issue["message"]
                for issue in diag["recent_issues"]
            )
        )
        self.assertIn("decode boom", diag["last_error"] or "")
        rx_entries = [
            entry
            for entry in diag["trace"]
            if entry["direction"] == "RX"
        ]
        self.assertGreaterEqual(len(rx_entries), 2)

    def test_io_disconnect_keeps_reason_and_error_stats(self):
        transport = MockTransport()

        def drop_on_write(data: bytes) -> None:
            transport.disconnect()

        transport.on_write = drop_on_write
        client = SerialClient(transport, timeout=0.05, max_retries=0)
        client.open()
        self.addCleanup(client.close)
        with self.assertRaises(SerialClientError) as ctx:
            client.exchange("STATUS", [], "1234567890ABCDEF")
        self.assertEqual(ctx.exception.code, "DISCONNECTED")
        diag = client.get_diagnostics()
        self.assertGreaterEqual(diag["stats"]["io_errors"], 1)
        self.assertIn("模拟串口已断开", diag["last_error"] or "")
        self.assertIn("模拟串口已断开", diag["last_disconnect_reason"] or "")
        self.assertTrue(
            any(
                entry["direction"] == "TX" for entry in diag["trace"]
            )
        )
        self.assertFalse(diag["connected"])


if __name__ == "__main__":
    unittest.main()
