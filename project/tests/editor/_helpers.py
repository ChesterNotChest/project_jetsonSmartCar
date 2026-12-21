"""Shared helpers for route editor host tests."""

from __future__ import annotations

import os
from pathlib import Path
import sys
import tempfile
from typing import Any, Optional
from unittest import mock

PROJECT_ROOT = Path(__file__).resolve().parents[2]
if str(PROJECT_ROOT) not in sys.path:
    sys.path.insert(0, str(PROJECT_ROOT))

from tools.route_editor.calibration import Calibration, default_wizard_dict
from tools.route_editor.controller import EditorController
from tools.route_editor.mock_mcu import MockMCU, MockMcuTransport
from tools.route_editor.protocol import FrameDecoder
from tools.route_editor.route_model import Route, Waypoint
from tools.route_editor.run_state import RunStateStore


def make_calibration(**overrides: Any) -> Calibration:
    data = default_wizard_dict("2026-06-01")
    data["firmware_sha256"] = "a" * 64
    data["ground"] = "测试地面"
    data["load"] = "测试负载"
    for key, value in overrides.items():
        if key in data and isinstance(data[key], dict) and isinstance(value, dict):
            data[key].update(value)
        else:
            data[key] = value
    return Calibration.from_dict(data)


def make_route(
    waypoints: Optional[list[tuple[int, int, bool, int]]] = None,
    *,
    name: str = "L-route",
    speed: int = 100,
    turn_rate: int = 20000,
    policy: str = "continue",
) -> Route:
    if waypoints is None:
        waypoints = [
            (0, 0, False, 0),
            (0, 800, True, 200),
            (800, 800, False, 0),
        ]
    route = Route(
        name=name,
        speed_mm_s=speed,
        turn_rate_mdeg_s=turn_rate,
        sample_failure_policy=policy,
        waypoints=[
            Waypoint(x, y, sample, dwell)
            for (x, y, sample, dwell) in waypoints
        ],
    )
    return route


class TempEnvMixin:
    def setUp(self) -> None:  # noqa: D401
        super().setUp()
        self._tmp = tempfile.TemporaryDirectory(prefix="route_editor_test_")
        self.addCleanup(self._tmp.cleanup)
        self.tmp_dir = Path(self._tmp.name)
        patcher = mock.patch.dict(
            os.environ, {"ROUTE_EDITOR_STATE_DIR": str(self.tmp_dir / "state")}
        )
        patcher.start()
        self.addCleanup(patcher.stop)

    def make_controller(
        self,
        mcu: Optional[MockMCU] = None,
        *,
        auto_load_flash_on_connect: bool = False,
        connect: bool = True,
        timeout: float = 0.2,
        max_retries: int = 2,
        state_dir: Optional[Path] = None,
    ) -> tuple[EditorController, Optional[MockMCU], Optional[MockMcuTransport]]:
        if mcu is None:
            mcu = MockMCU(auto_load_flash=False)
        store = RunStateStore((state_dir or (self.tmp_dir / "state")) / "last_run.json")
        ctl = EditorController(
            state_store=store,
            timeout=timeout,
            max_retries=max_retries,
            auto_load_flash_on_connect=auto_load_flash_on_connect,
        )
        transport = None
        if connect:
            transport = MockMcuTransport(mcu)
            ctl.connect_transport(transport, port_label="MOCK")
        return ctl, mcu, transport

    @staticmethod
    def tx_frames(transport: MockMcuTransport) -> list[str]:
        decoder = FrameDecoder()
        frames = []
        for chunk in list(transport.tx_writes):
            for frame in decoder.feed(chunk):
                frames.append(frame.raw)
        return frames

    @staticmethod
    def tx_decoded(transport: MockMcuTransport) -> list:
        decoder = FrameDecoder()
        frames = []
        for chunk in list(transport.tx_writes):
            frames.extend(decoder.feed(chunk))
        return frames

    @staticmethod
    def tx_verbs(transport: MockMcuTransport) -> list[str]:
        return [f.verb for f in TempEnvMixin.tx_decoded(transport)]


def make_hidden_app(
    mcu: Optional[MockMCU] = None,
    *,
    auto_confirm: bool = True,
    initial_route: Optional[Route] = None,
):
    import tkinter as tk
    from tools.route_editor.app import RouteEditorApp

    root = tk.Tk()
    root.withdraw()
    app = RouteEditorApp(
        root,
        mock_mcu=mcu,
        mock_clock=False,
        auto_confirm=auto_confirm,
        auto_poll=False,
        use_mock=True,
        initial_route=initial_route,
    )
    return root, app


def make_app_cleanup(app, root):
    """Return a main-thread cleanup callback that fully releases Tk objects."""
    import gc

    holder = [app, root]

    def cleanup():
        if not holder:
            return
        app_obj, root_obj = holder[0], holder[1]
        try:
            app_obj.on_close()
        except Exception:
            pass
        try:
            root_obj.destroy()
        except Exception:
            pass
        # Break Python-level Tk references and collect on the main thread so
        # Tcl interpreters are never finalized by a background worker thread.
        try:
            app_obj.__dict__.clear()
        except Exception:
            pass
        try:
            root_obj.__dict__.clear()
        except Exception:
            pass
        holder.clear()
        del app_obj, root_obj
        gc.collect()

    return cleanup
