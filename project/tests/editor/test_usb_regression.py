from pathlib import Path
import sys
import time
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from _helpers import PROJECT_ROOT, TempEnvMixin, make_calibration, make_route  # noqa: F401
from tools.route_editor.controller import ControllerError
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import ZERO_SESSION
from tools.route_editor.run_state import RunStateStore
from tools.route_editor.serial_client import PyserialTransport


class FakeSerial:
    def __init__(self, events, **kwargs):
        self.events = events
        self.events.append(("init", dict(kwargs)))
        self._port = kwargs.get("port")
        self.is_open = False
        self.in_waiting = 0
        self.closed = False

    @property
    def port(self):
        return self._port

    @port.setter
    def port(self, value):
        self.events.append(("port", value))
        self._port = value

    @property
    def dtr(self):
        return self._dtr

    @dtr.setter
    def dtr(self, value):
        self.events.append(("dtr", value))
        self._dtr = value

    @property
    def rts(self):
        return self._rts

    @rts.setter
    def rts(self, value):
        self.events.append(("rts", value))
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
        return len(data)

    def flush(self):
        pass


class UsbRegressionTests(TempEnvMixin, unittest.TestCase):
    def ready_controller(self, *, mcu=None, auto_load=False):
        mcu = mcu or MockMCU(auto_load_flash=False)
        store = RunStateStore(self.tmp_dir / "state" / "last_run.json")
        from tools.route_editor.controller import EditorController

        ctl = EditorController(
            state_store=store, timeout=0.15, max_retries=2,
            auto_load_flash_on_connect=False,
        )
        transport = MockMcuTransport(mcu)
        ctl.connect_transport(transport, port_label="COM_TEST")
        cal_path = self.tmp_dir / "cal.json"
        cal_path.write_text(make_calibration().to_json_text(), encoding="utf-8")
        ctl.load_calibration_file(cal_path)
        res = ctl.upload_calibration(save_flash=True)
        self.assertTrue(res.success, res)
        return ctl, mcu, transport, cal_path

    def test_dtr_rts_level_combinations_and_repeated_open_close(self):
        for dtr_rts_events in range(3):
            events = []
            t = PyserialTransport(
                f"COM{dtr_rts_events + 1}",
                serial_factory=lambda **kw: FakeSerial(events, **kw),
            )
            t.open()
            init_kwargs = events[0][1]
            self.assertIsNone(init_kwargs["port"])
            self.assertFalse(init_kwargs["dsrdtr"])
            self.assertFalse(init_kwargs["rtscts"])
            self.assertFalse(init_kwargs["xonxoff"])
            names = [e[0] for e in events]
            self.assertLess(names.index("dtr"), names.index("port"))
            self.assertLess(names.index("rts"), names.index("port"))
            self.assertLess(names.index("port"), names.index("open"))
            self.assertEqual([e for e in events if e[0] == "dtr"][0][1], False)
            self.assertEqual([e for e in events if e[0] == "rts"][0][1], False)
            open_evt = [e for e in events if e[0] == "open"][0]
            self.assertEqual(open_evt[2:], (False, False))
            t.close()
            self.assertTrue(any(e[0] == "close" for e in events))
            self.assertFalse(t.is_open)
            # Re-opening a fresh transport works the same way.
            events2 = []
            t2 = PyserialTransport(
                f"COM{dtr_rts_events + 1}",
                serial_factory=lambda **kw: FakeSerial(events2, **kw),
            )
            t2.open()
            t2.close()
            self.assertTrue(any(e[0] == "close" for e in events2))

    def test_default_usb_connection_completes_route_and_result(self):
        ctl, mcu, transport, _ = self.ready_controller()
        route = make_route()
        path = self.tmp_dir / "route.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        self.assertTrue(ctl.connected)
        mcu.advance(30000)
        st = ctl.refresh_status()
        self.assertEqual(st.state, "completed")
        snap = ctl.fetch_results(outcome.run_id)
        self.assertEqual(snap.summary.state, "completed")
        self.assertEqual(mcu.current_run_id, outcome.run_id)
        # No retry/fallback/disconnect occurred on the default kept-USB path.
        stats = ctl.client.get_stats()
        self.assertEqual(stats["disconnects"], 0)
        self.assertEqual(stats["fallbacks"], 0)
        self.assertEqual(stats["retries"], 0)
        self.assertEqual(mcu.run_high_water, outcome.run_id)

    def test_optional_unplug_during_countdown_reconnect_reads_same_run(self):
        ctl, mcu, transport, _ = self.ready_controller()
        route = make_route()
        path = self.tmp_dir / "route.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        mcu.advance(500)
        token = ctl.session_token
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        self.assertFalse(ctl.connected)
        self.assertEqual(ctl.run_state.run_id, outcome.run_id)
        # Optional battery execution while unplugged.
        mcu.advance(30000)
        t2 = MockMcuTransport(mcu)
        ctl.connect_transport(t2, port_label="COM_TEST")
        self.assertTrue(ctl.bound)
        self.assertEqual(ctl.session_token, token)
        self.assertEqual(ctl.status.state, "completed")
        self.assertIsNotNone(ctl.last_result)
        self.assertEqual(ctl.last_result.run_id, outcome.run_id)
        self.assertNotIn("EXECUTE", [f.verb for f in self.tx_decoded(t2)])
        self.assertEqual(mcu.run_high_water, outcome.run_id)

    def test_mcu_reset_clears_route_but_flash_autoloads_calibration(self):
        mcu = MockMCU(auto_load_flash=True)
        ctl, mcu, transport, _ = self.ready_controller(mcu=mcu)
        route = make_route()
        path = self.tmp_dir / "route.json"
        outcome = ctl.execute_route(path, route)
        self.assertTrue(outcome.accepted)
        mcu.advance(1000)
        token_before = ctl.session_token
        flash_gen = mcu.flash.get("generation")
        # MCU resets while USB remains connected.
        mcu.reset()
        self.assertIsNone(mcu.session_token)
        self.assertEqual(mcu.mission_state, "idle")
        self.assertEqual(mcu.active_route_id, 0)
        self.assertIsNone(mcu.result)
        self.assertEqual(mcu.cal_calibrated, 1)
        self.assertEqual(mcu.flash.get("generation"), flash_gen)
        ctl.disconnect()
        t2 = MockMcuTransport(mcu)
        ctl2, _, _ = self.make_controller(mcu, connect=False)
        status = ctl2.connect_transport(t2, port_label="COM_TEST")
        self.assertTrue(ctl2.bound)
        self.assertNotEqual(ctl2.session_token, token_before)
        self.assertEqual(status.state, "idle")
        self.assertEqual(status.route_id, 0)
        self.assertEqual(status.run_id, 0)
        self.assertEqual(status.calibrated, 1)
        self.assertEqual(ctl2.calibration_status.calibrated, 1)
        self.assertGreaterEqual(ctl2.calibration_status.cal_ver, 1)
        self.assertEqual(ctl2.calibration_diag.get("length"), 126)
        self.assertEqual(ctl2.calibration_diag.get("generation"), flash_gen)
        frames = self.tx_decoded(t2)
        actions = [f.fields[0] for f in frames if f.verb == "CALIBRATE"]
        self.assertNotIn("RESET", actions)
        self.assertNotIn("SET_WHEEL", actions)
        self.assertNotIn("LOAD", actions)
        self.assertNotIn("SAVE", actions)
        self.assertIn("DIAG", actions)
        # Route was cleared: a new route can be uploaded and executed without
        # re-uploading calibration because Flash auto-load restored calibrated=1.
        outcome2 = ctl2.execute_route(self.tmp_dir / "route2.json", route)
        self.assertTrue(outcome2.accepted)
        self.assertEqual(outcome2.route_id, 1)
        self.assertEqual(outcome2.run_id, 1)
        mcu.advance(30000)
        self.assertEqual(ctl2.refresh_status().state, "completed")

    def test_usb_plug_event_detection_preserves_run_state(self):
        ctl, mcu, transport, _ = self.ready_controller()
        outcome = ctl.execute_route(self.tmp_dir / "route.json", make_route())
        self.assertTrue(outcome.accepted)
        transport.disconnect()
        deadline = time.time() + 1.5
        while ctl.connected and time.time() < deadline:
            time.sleep(0.01)
        self.assertFalse(ctl.connected)
        self.assertIn("DISCONNECTED", (ctl.disconnect_reason or "") + str(
            [e.message for e in ctl.get_log_entries()]
        ))
        self.assertEqual(ctl.run_state.run_id, outcome.run_id)
        self.assertEqual(mcu.mission_state, "countdown")
        # MCU still keeps its countdown while USB is unplugged.
        mcu.advance(2000)
        self.assertEqual(mcu.mission_state, "running")


if __name__ == "__main__":
    unittest.main()
