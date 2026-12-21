from pathlib import Path
import sys
import threading
import time
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT  # noqa: F401
from tools.route_editor import serial_client as sc_mod
from tools.route_editor.protocol import (
    FrameDecoder,
    ZERO_SESSION,
    build_err,
    build_event,
    build_ok,
    decode_frame,
    encode_frame,
)
from tools.route_editor.serial_client import (
    MockTransport,
    PyserialTransport,
    SerialClient,
    SerialClientError,
    TransportError,
)


class FakeSerialHandle:
    def __init__(self, events, **kwargs):
        self.events = events
        self.events.append(("init", dict(kwargs)))
        self._port = kwargs.get("port")
        self._dtr = None
        self._rts = None
        self.is_open = False
        self.in_waiting = 0
        self.closed = False
        self.written = []

    @property
    def port(self):
        return self._port

    @port.setter
    def port(self, value):
        self.events.append(("set_port", value))
        self._port = value

    @property
    def dtr(self):
        return self._dtr

    @dtr.setter
    def dtr(self, value):
        self.events.append(("set_dtr", value))
        self._dtr = value

    @property
    def rts(self):
        return self._rts

    @rts.setter
    def rts(self, value):
        self.events.append(("set_rts", value))
        self._rts = value

    def open(self):
        self.events.append(("open", self._port, self._dtr, self._rts))
        self.is_open = True

    def close(self):
        self.events.append(("close", self._port))
        self.is_open = False
        self.closed = True

    def read(self, n=1):
        return b""

    def write(self, data):
        self.written.append(bytes(data))
        return len(data)

    def flush(self):
        self.events.append(("flush",))


class PyserialTransportTests(unittest.TestCase):
    def test_two_phase_open_disables_dtr_rts_before_binding(self):
        events = []

        def factory(**kwargs):
            return FakeSerialHandle(events, **kwargs)

        t = PyserialTransport("COM7", serial_factory=factory)
        t.open()
        names = [e[0] for e in events]
        self.assertEqual(names[:4], ["init", "set_dtr", "set_rts", "set_port"])
        self.assertLess(names.index("set_dtr"), names.index("set_port"))
        self.assertLess(names.index("set_rts"), names.index("set_port"))
        self.assertIn("open", names)
        init_kwargs = events[0][1]
        self.assertIsNone(init_kwargs["port"])
        self.assertEqual(init_kwargs["baudrate"], 115200)
        self.assertEqual(init_kwargs["bytesize"], 8)
        self.assertEqual(init_kwargs["parity"], "N")
        self.assertEqual(init_kwargs["stopbits"], 1)
        self.assertFalse(init_kwargs["xonxoff"])
        self.assertFalse(init_kwargs["rtscts"])
        self.assertFalse(init_kwargs["dsrdtr"])
        self.assertEqual(events[1][1], False)
        self.assertEqual(events[2][1], False)
        open_event = [e for e in events if e[0] == "open"][0]
        self.assertEqual(open_event[1:], ("COM7", False, False))
        t.close()
        self.assertTrue(any(e[0] == "close" for e in events))
        self.assertFalse(t.is_open)

    def test_open_failure_reports_open_failed_and_closes_handle(self):
        created = []

        class FailingHandle(FakeSerialHandle):
            def open(self):
                raise OSError("port busy")

        def factory(**kwargs):
            h = FailingHandle([], **kwargs)
            created.append(h)
            return h

        t = PyserialTransport("COM9", serial_factory=factory)
        with self.assertRaises(TransportError) as ctx:
            t.open()
        self.assertEqual(ctx.exception.code, "OPEN_FAILED")
        self.assertTrue(created[0].closed)
        self.assertFalse(t.is_open)

    def test_missing_pyserial_reports_no_pyserial(self):
        t = PyserialTransport("COM1", serial_module=None, serial_factory=None)
        with mock.patch.object(sc_mod, "_serial_module", None):
            t._serial_module = None
            with self.assertRaises(TransportError) as ctx:
                t.open()
        self.assertEqual(ctx.exception.code, "NO_PYSERIAL")


class SerialClientTests(unittest.TestCase):
    def open_client(self, transport, **kwargs):
        timeout = kwargs.pop("timeout", 0.06)
        max_retries = kwargs.pop("max_retries", 2)
        client = SerialClient(
            transport, timeout=timeout, max_retries=max_retries, **kwargs
        )
        client.open()
        self.addCleanup(client.close)
        return client

    def test_single_request_and_decoder_handles_fragment_and_glue(self):
        transport = MockTransport(fragment_size=1)
        received = []

        def on_write(data):
            frame = decode_frame(data)
            received.append(frame)
            resp = build_ok(frame.session, frame.request, "STATUS", ["ready", 1, 2, -1, 0, "NONE", 1])
            transport.inject(resp)

        transport.on_write = on_write
        client = self.open_client(transport)
        res = client.exchange("STATUS", [], "1234567890ABCDEF")
        self.assertFalse(res.timed_out)
        self.assertTrue(res.ok)
        self.assertEqual(res.response.fields[0], "STATUS")
        self.assertEqual(res.attempts, 1)
        self.assertEqual(received[0].request, 1)

    def test_bad_crc_and_oversize_and_bad_session_are_ignored_then_retry_succeeds(self):
        transport = MockTransport()
        writes = []
        good = encode_frame("1234567890ABCDEF", 1, "OK", ["STATUS", "ready"])  # wrong request later

        def on_write(data):
            frame = decode_frame(data)
            writes.append(frame)
            attempt = len(writes)
            if attempt == 1:
                bad_crc = encode_frame(
                    frame.session, frame.request, "OK", ["STATUS", "ready"]
                )[:-5] + b"0000\n"
                transport.inject(bad_crc)
            elif attempt == 2:
                transport.inject(b"@1|" + b"A" * 300 + b"|9|STATUS|0000\n")
                transport.inject(encode_frame("FEDCBA9876543210", frame.request, "OK", ["STATUS", "ready"]))
                transport.inject(encode_frame("1234567890ABCDEF", 999, "OK", ["STATUS", "ready"]))
            else:
                transport.inject(encode_frame(frame.session, frame.request, "OK", ["STATUS", "ready"]))

        transport.on_write = on_write
        client = self.open_client(transport)
        res = client.exchange("STATUS", [], "1234567890ABCDEF")
        self.assertTrue(res.ok)
        self.assertEqual(res.attempts, 3)
        self.assertEqual(len(writes), 3)
        self.assertEqual(len({w.raw for w in writes}), 1)
        stats = client.get_stats()
        self.assertGreaterEqual(stats["bad_crc"], 1)
        self.assertGreaterEqual(stats["overflow"], 1)
        self.assertGreaterEqual(stats["bad_session"], 1)
        self.assertGreaterEqual(stats["retries"], 2)

    def test_ack_lost_three_times_retries_same_frame_then_succeeds(self):
        transport = MockTransport()
        sent = []

        def on_write(data):
            frame = decode_frame(data)
            sent.append(data)
            if len(sent) >= 4:
                transport.inject(build_ok(frame.session, frame.request, "EXECUTE", [1, 2, "countdown", 2000]))

        transport.on_write = on_write
        client = SerialClient(transport, timeout=0.04, max_retries=3)
        client.open()
        self.addCleanup(client.close)
        res = client.exchange("EXECUTE", [1, 2], "1234567890ABCDEF")
        self.assertTrue(res.ok)
        self.assertEqual(res.attempts, 4)
        self.assertEqual(len(sent), 4)
        self.assertEqual(len(set(sent)), 1)
        frame = decode_frame(sent[0])
        self.assertEqual(frame.request, 1)
        self.assertEqual(frame.verb, "EXECUTE")
        self.assertEqual(frame.fields, ("1", "2"))
        stats = client.get_stats()
        self.assertEqual(stats["retries"], 3)
        self.assertEqual(stats["timeouts"], 3)

    def test_timeout_after_retries_queries_new_status_request(self):
        transport = MockTransport()
        sent = []

        def on_write(data):
            frame = decode_frame(data)
            sent.append(frame)
            if frame.verb == "STATUS":
                transport.inject(build_ok("AABBCCDDEEFF0011", frame.request, "STATUS", ["running", 1, 2, 0, 0, "NONE", 1]))

        transport.on_write = on_write
        ids = iter([10, 11])
        client = SerialClient(
            transport,
            timeout=0.03,
            max_retries=2,
            request_id_provider=lambda: next(ids),
        )
        client.open()
        self.addCleanup(client.close)
        res = client.exchange("EXECUTE", [1, 2], "1234567890ABCDEF")
        self.assertTrue(res.timed_out)
        self.assertIsNone(res.response)
        self.assertEqual(res.attempts, 3)
        self.assertIsNotNone(res.fallback_status)
        self.assertEqual(res.fallback_status.verb, "OK")
        self.assertEqual(res.fallback_status.session, "AABBCCDDEEFF0011")
        self.assertEqual([f.verb for f in sent], ["EXECUTE", "EXECUTE", "EXECUTE", "STATUS"])
        self.assertEqual({f.request for f in sent[:3]}, {10})
        self.assertEqual(sent[3].request, 11)
        self.assertEqual(sent[3].fields, ())

    def test_result_multiframe_collection(self):
        transport = MockTransport()

        def on_write(data):
            frame = decode_frame(data)
            transport.inject(
                build_ok(frame.session, frame.request, "RESULT", [5, "TRACE", "ITEM", 0, 0, 0, 0, 90000])
                + build_ok(frame.session, frame.request, "RESULT", [5, "TRACE", "ITEM", 1, 100, 10, 20, 90000])
                + build_ok(frame.session, frame.request, "RESULT", [5, "TRACE", "END", 2, 2])
            )

        transport.on_write = on_write
        client = self.open_client(transport)
        res = client.exchange("RESULT", [5, "TRACE", 0, 8], "1234567890ABCDEF")
        self.assertTrue(res.ok)
        self.assertEqual(len(res.responses), 3)
        self.assertEqual(res.response.fields[3], "END")
        self.assertEqual(res.response.fields[4:], ("2", "2"))

    def test_disconnect_mid_request_raises_and_fires_callback(self):
        transport = MockTransport()
        disconnected = []
        fired = threading.Event()

        def on_write(data):
            transport.disconnect()

        def on_disconnect(msg):
            disconnected.append(msg)
            fired.set()

        transport.on_write = on_write
        client = self.open_client(transport, on_disconnect=on_disconnect, max_retries=0)
        with self.assertRaises(SerialClientError) as ctx:
            client.exchange("STATUS", [], "1234567890ABCDEF")
        self.assertEqual(ctx.exception.code, "DISCONNECTED")
        self.assertTrue(fired.wait(1.0))
        self.assertGreaterEqual(len(disconnected), 1)
        self.assertFalse(client.is_connected)

    def test_error_frame_returned_and_event_dispatched(self):
        transport = MockTransport()
        events = []

        def on_write(data):
            frame = decode_frame(data)
            transport.inject(
                build_event(frame.session, "TELEM", ["running", 1])
                + build_err(frame.session, frame.request, "COMMIT", "ROUTE_CRC")
            )

        transport.on_write = on_write
        client = self.open_client(transport, on_event=lambda f: events.append(f))
        res = client.exchange("COMMIT", [1, "0000"], "1234567890ABCDEF")
        self.assertTrue(res.err)
        self.assertEqual(res.error_code, "ROUTE_CRC")
        time.sleep(0.02)
        self.assertTrue(events or client.drain_events())
        drained = client.drain_events()
        if not events:
            events.extend(drained)
        self.assertTrue(any(e.is_event and e.action == "TELEM" for e in events))


if __name__ == "__main__":
    unittest.main()
