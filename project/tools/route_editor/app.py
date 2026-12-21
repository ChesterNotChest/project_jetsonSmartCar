"""Tkinter desktop UI for route editing, execution, results and calibration."""

from __future__ import annotations

import json
import hashlib
import math
import os
from pathlib import Path
import queue
import threading
import time
from typing import Any, Callable, Optional, Sequence, Union

import tkinter as tk
from tkinter import filedialog, messagebox, scrolledtext, ttk

from . import calibration as cal_mod
from .calibration import (
    Calibration,
    CalibrationValidationError,
    CalibrationWizard,
    WHEEL_LABELS,
    WHEEL_NAMES,
    default_wizard_dict,
    parse_get_test,
)
from .controller import (
    CalibrationStatusInfo,
    CalibrationUploadResult,
    ControllerError,
    EditorController,
    ExecutionOutcome,
    LogEntry,
    ResultSnapshot,
    SampleRecord,
    StatusInfo,
    TestStatus,
    TracePoint,
)
from .route_model import (
    DWELL_MAX_MS,
    DWELL_MIN_MS,
    MAX_POINTS,
    MIN_POINTS,
    Route,
    RouteValidationError,
    SPEED_MAX_MM_S,
    SPEED_MIN_MM_S,
    START_HEADING_MDEG,
    TURN_RATE_MAX_MDEG_S,
    TURN_RATE_MIN_MDEG_S,
    VALID_POLICIES,
    WAYPOINT_FIELDS,
    Waypoint,
    X_MAX_MM,
    X_MIN_MM,
    Y_MAX_MM,
    Y_MIN_MM,
    mm_to_m,
    m_to_mm,
    round_half_away,
)
from .run_state import default_state_path

try:  # pyserial is optional for --mock mode
    from serial.tools import list_ports as _list_ports  # type: ignore
except Exception:  # pragma: no cover
    _list_ports = None

APP_TITLE = "AT32F403A 路线小车控制台"
FONT = ("Microsoft YaHei UI", 9)
FONT_BOLD = ("Microsoft YaHei UI", 9, "bold")
FONT_SMALL = ("Consolas", 8)
COLORS = {
    "bg": "#f5f6fa",
    "grid_minor": "#e3e7ef",
    "grid_major": "#b9c2d6",
    "axis": "#55607a",
    "route": "#1f5fbf",
    "route_point": "#1f5fbf",
    "sample": "#1b8a5a",
    "trace": "#d35400",
    "trace_marker": "#d35400",
    "heading": "#7d3c98",
    "error": "#b00020",
    "warn": "#b26a00",
    "ok": "#1b5e20",
    "plan_legend_bg": "#ffffff",
}


def list_com_ports() -> list[dict[str, str]]:
    """Scan COM ports without opening any of them."""
    ports: list[dict[str, str]] = []
    if _list_ports is None:
        return ports
    try:
        for info in _list_ports.comports():
            ports.append(
                {
                    "device": str(getattr(info, "device", "")),
                    "description": str(getattr(info, "description", "") or ""),
                    "hwid": str(getattr(info, "hwid", "") or ""),
                }
            )
    except Exception:
        return ports
    ports.sort(key=lambda p: p["device"])
    return ports


class MetricCanvas(tk.Canvas):
    """Metric grid canvas with world <-> pixel transforms and draw metadata."""

    def __init__(
        self,
        master: tk.Misc,
        app: "RouteEditorApp",
        *,
        role: str = "edit",
        width: int = 660,
        height: int = 600,
    ) -> None:
        super().__init__(
            master,
            width=width,
            height=height,
            bg="#fcfcfe",
            highlightthickness=1,
            highlightbackground="#cfd5e3",
        )
        self.app = app
        self.role = role
        self.scale_px_per_m = 130.0
        self.origin_x = width / 2.0
        self.origin_y = height / 2.0
        self.auto_scale = True
        self.auto_origin = True
        self.last_draw_records: list[dict[str, Any]] = []
        self.bind("<Configure>", self._on_configure)
        self.bind("<Button-1>", self._on_click)

    def _on_configure(self, event: tk.Event) -> None:
        self.redraw()

    def _on_click(self, event: tk.Event) -> None:
        x_mm, y_mm = self.canvas_to_world(event.x, event.y)
        if self.role == "edit":
            self.app.add_waypoint_at_mm(x_mm, y_mm)
        else:
            self.app.on_result_canvas_click(x_mm, y_mm)

    def world_to_canvas(self, x_mm: int, y_mm: int) -> tuple[float, float]:
        scale = self.scale_px_per_m / 1000.0
        return (
            self.origin_x + x_mm * scale,
            self.origin_y - y_mm * scale,
        )

    def canvas_to_world(self, cx: float, cy: float) -> tuple[int, int]:
        scale = self.scale_px_per_m / 1000.0
        if scale <= 0:
            return 0, 0
        x_mm = round_half_away((cx - self.origin_x) / scale)
        y_mm = round_half_away((self.origin_y - cy) / scale)
        return int(x_mm), int(y_mm)

    def _record(self, kind: str, **data: Any) -> None:
        record = {"type": kind}
        record.update(data)
        self.last_draw_records.append(record)

    def redraw(
        self,
        *,
        route: Optional[Route] = None,
        result: Optional[ResultSnapshot] = None,
        show_plan: bool = True,
    ) -> None:
        self.delete("all")
        self.last_draw_records = []
        width = max(int(self.winfo_width()), 200)
        height = max(int(self.winfo_height()), 200)
        if width <= 220:
            width = int(self["width"])
        if height <= 220:
            height = int(self["height"])
        if self.auto_scale:
            self.scale_px_per_m = max(48.0, min(155.0, min((width - 90) / 4.4, (height - 90) / 4.4)))
        if self.auto_origin:
            self.origin_x = width / 2.0
            self.origin_y = height / 2.0
        self._last_canvas_height = height
        self._last_canvas_width = width
        self._draw_grid(width, height)
        if route is None and show_plan:
            route = self.app.route
        if route is not None and show_plan:
            self._draw_route(route)
        if result is None:
            result = self.app.controller.last_result
        if result is not None:
            self._draw_trace(result.trace)
            self._draw_sample_positions(result.samples)
        self._draw_legend()
        self._draw_scale_label()

    def _draw_grid(self, width: int, height: int) -> None:
        # 100 mm subgrid and 1 m major grid across [-2000, 2000] mm.
        for coord in range(-2000, 2001, 100):
            major = coord % 1000 == 0
            if coord == 0:
                continue
            x1, y1 = self.world_to_canvas(coord, 2000)
            x2, y2 = self.world_to_canvas(coord, -2000)
            self.create_line(
                x1, y1, x2, y2,
                fill=COLORS["grid_major"] if major else COLORS["grid_minor"],
                width=1,
            )
            self._record("grid_v", mm=coord, major=major)
        for coord in range(-2000, 2001, 100):
            major = coord % 1000 == 0
            if coord == 0:
                continue
            x1, y1 = self.world_to_canvas(-2000, coord)
            x2, y2 = self.world_to_canvas(2000, coord)
            self.create_line(
                x1, y1, x2, y2,
                fill=COLORS["grid_major"] if major else COLORS["grid_minor"],
                width=1,
            )
            self._record("grid_h", mm=coord, major=major)
        # Axes through origin.
        ox1, oy1 = self.world_to_canvas(-2000, 0)
        ox2, oy2 = self.world_to_canvas(2000, 0)
        self.create_line(ox1, oy1, ox2, oy2, fill=COLORS["axis"], width=2)
        ax1, ay1 = self.world_to_canvas(0, -2000)
        ax2, ay2 = self.world_to_canvas(0, 2000)
        self.create_line(ax1, ay1, ax2, ay2, fill=COLORS["axis"], width=2)
        self._record("axis", name="X", direction="+X向右")
        self._record("axis", name="Y", direction="+Y向上")
        # Tick labels in meters.
        for meter in range(-2, 3):
            cx, cy = self.world_to_canvas(meter * 1000, 0)
            label = f"{meter:.1f} m" if meter != 0 else "0"
            self.create_text(cx, cy + 14, text=label, fill="#43506a", font=FONT_SMALL)
            self._record("tick_label", axis="X", meters=meter, text=label)
            cx2, cy2 = self.world_to_canvas(0, meter * 1000)
            if meter != 0:
                self.create_text(
                    cx2 - 34, cy2, text=f"{meter:.1f} m", fill="#43506a", font=FONT_SMALL
                )
            self._record("tick_label", axis="Y", meters=meter, text=f"{meter:.1f} m")
        # Axis direction arrows and labels.
        px, py = self.world_to_canvas(0, 0)
        self.create_line(px, py, px + 70, py, arrow=tk.LAST, fill=COLORS["axis"], width=2)
        self.create_text(px + 86, py, text="+X", fill=COLORS["axis"], font=FONT_BOLD)
        self.create_line(px, py, px, py - 70, arrow=tk.LAST, fill=COLORS["axis"], width=2)
        self.create_text(px, py - 84, text="+Y", fill=COLORS["axis"], font=FONT_BOLD)
        # Fixed origin / start heading arrow (90000 mdeg => +Y).
        self.create_oval(px - 5, py - 5, px + 5, py + 5, fill="#222222", outline="")
        self.create_line(
            px, py, px, py - 48,
            arrow=tk.LAST, fill=COLORS["heading"], width=2, dash=(4, 2),
        )
        self.create_text(
            px - 78, py - 58,
            text="起点 (0,0) 朝向 90000 mdeg (+Y)",
            fill=COLORS["heading"],
            font=FONT_SMALL,
        )
        self._record(
            "origin_heading",
            x_mm=0,
            y_mm=0,
            heading_mdeg=START_HEADING_MDEG,
            text="起点 (0,0) 朝向 90000 mdeg (+Y)",
        )

    def _draw_route(self, route: Route) -> None:
        points = route.waypoints
        if not points:
            return
        coords: list[float] = []
        for wp in points:
            cx, cy = self.world_to_canvas(wp.x_mm, wp.y_mm)
            coords.extend([cx, cy])
        if len(points) >= 2:
            self.create_line(*coords, fill=COLORS["route"], width=3)
        self._record(
            "planned_route",
            label="计划路线",
            color=COLORS["route"],
            dash=None,
            width=3,
            points=[(wp.x_mm, wp.y_mm) for wp in points],
        )
        for index, wp in enumerate(points):
            cx, cy = self.world_to_canvas(wp.x_mm, wp.y_mm)
            if wp.sample:
                self.create_polygon(
                    cx, cy - 7, cx + 7, cy, cx, cy + 7, cx - 7, cy,
                    fill="#eafaf1", outline=COLORS["sample"], width=2,
                )
                self.create_text(cx, cy, text=str(index), fill=COLORS["sample"], font=FONT_SMALL)
                self._record(
                    "sample_waypoint",
                    label="采样点",
                    index=index,
                    x_mm=wp.x_mm,
                    y_mm=wp.y_mm,
                    dwell_ms=wp.dwell_ms,
                )
            else:
                self.create_oval(
                    cx - 5, cy - 5, cx + 5, cy + 5,
                    fill="#ffffff", outline=COLORS["route_point"], width=2,
                )
                self.create_text(cx, cy, text=str(index), fill=COLORS["route_point"], font=FONT_SMALL)
            self.create_text(
                cx + 16, cy - 10,
                text=f"#{index} ({mm_to_m(wp.x_mm):.2f}, {mm_to_m(wp.y_mm):.2f}) m"
                + (f" dwell={wp.dwell_ms}ms" if wp.dwell_ms else ""),
                fill="#34405a",
                font=FONT_SMALL,
                anchor="w",
            )
            self._record(
                "waypoint",
                index=index,
                x_mm=wp.x_mm,
                y_mm=wp.y_mm,
                sample=wp.sample,
                dwell_ms=wp.dwell_ms,
            )

    def _draw_trace(self, trace: Sequence[TracePoint]) -> None:
        if not trace:
            return
        coords: list[float] = []
        for pt in trace:
            cx, cy = self.world_to_canvas(pt.x_mm, pt.y_mm)
            coords.extend([cx, cy])
        if len(trace) >= 2:
            self.create_line(
                *coords, fill=COLORS["trace"], width=2, dash=(6, 4)
            )
        # Direction/time markers at start/end and a few sampled points.
        step = max(1, len(trace) // 6)
        for idx in range(0, len(trace), step):
            pt = trace[idx]
            cx, cy = self.world_to_canvas(pt.x_mm, pt.y_mm)
            self.create_oval(cx - 3, cy - 3, cx + 3, cy + 3, fill=COLORS["trace_marker"], outline="")
        end = trace[-1]
        ex, ey = self.world_to_canvas(end.x_mm, end.y_mm)
        self.create_oval(ex - 5, ey - 5, ex + 5, ey + 5, outline=COLORS["trace"], width=2)
        self.create_text(
            ex + 10, ey + 12,
            text=f"终点估计 ({mm_to_m(end.x_mm):.2f}, {mm_to_m(end.y_mm):.2f}) m",
            fill=COLORS["trace"],
            font=FONT_SMALL,
            anchor="w",
        )
        self._record(
            "estimated_trace",
            label="编码器估计轨迹",
            color=COLORS["trace"],
            dash=(6, 4),
            width=2,
            points=[(p.timestamp_ms, p.x_mm, p.y_mm, p.heading_mdeg) for p in trace],
        )

    def _draw_sample_positions(self, samples: Sequence[SampleRecord]) -> None:
        for sample in samples:
            cx, cy = self.world_to_canvas(sample.x_mm, sample.y_mm)
            self.create_rectangle(
                cx - 5, cy - 5, cx + 5, cy + 5,
                outline="#8e44ad", width=2,
            )
            if sample.gas_quality != "OK" or sample.pm_quality != "OK":
                self.create_text(
                    cx + 8, cy + 8,
                    text=f"!{sample.point_index}",
                    fill=COLORS["error"],
                    font=FONT_SMALL,
                    anchor="w",
                )
            self._record(
                "sample_position",
                point_index=sample.point_index,
                x_mm=sample.x_mm,
                y_mm=sample.y_mm,
                gas_quality=sample.gas_quality,
                pm_quality=sample.pm_quality,
            )

    def _draw_legend(self) -> None:
        x0, y0 = 12, 12
        x1, y1 = 240, 92
        self.create_rectangle(x0, y0, x1, y1, fill=COLORS["plan_legend_bg"], outline="#c6ccda")
        self.create_line(x0 + 10, y0 + 18, x0 + 46, y0 + 18, fill=COLORS["route"], width=3)
        self.create_text(x0 + 54, y0 + 18, text="计划路线", anchor="w", font=FONT)
        self.create_line(
            x0 + 10, y0 + 42, x0 + 46, y0 + 42,
            fill=COLORS["trace"], width=2, dash=(6, 4),
        )
        self.create_text(x0 + 54, y0 + 42, text="编码器估计轨迹", anchor="w", font=FONT)
        self.create_polygon(
            x0 + 28, y0 + 58, x0 + 36, y0 + 66, x0 + 28, y0 + 74, x0 + 20, y0 + 66,
            fill="#eafaf1", outline=COLORS["sample"],
        )
        self.create_text(x0 + 54, y0 + 66, text="采样点", anchor="w", font=FONT)
        self._record(
            "legend",
            labels=["计划路线", "编码器估计轨迹", "采样点"],
        )

    def _draw_scale_label(self) -> None:
        text = f"比例：1 m = {self.scale_px_per_m:.0f} px | +X 向右，+Y 向上 | 单位：m"
        height = getattr(self, "_last_canvas_height", 600)
        self.create_text(
            12, max(20, int(height) - 10),
            text=text, anchor="sw", fill="#43506a", font=FONT_SMALL,
        )
        self._record("scale_label", text=text)


class RouteEditorApp:
    """Complete Windows Tkinter application."""

    def __init__(
        self,
        root: Optional[tk.Tk] = None,
        *,
        controller: Optional[EditorController] = None,
        mock_mcu: Any = None,
        mock_clock: bool = True,
        auto_confirm: bool = False,
        auto_connect_mock: bool = False,
        auto_poll: bool = True,
        initial_route: Optional[Route] = None,
        initial_calibration_path: Optional[str] = None,
        use_mock: bool = False,
    ) -> None:
        self._owns_root = root is None
        self.root = root if root is not None else tk.Tk()
        self.root.title(APP_TITLE)
        try:
            self.root.geometry("1320x900")
            self.root.minsize(1080, 720)
        except Exception:
            pass
        self.mock_mcu = mock_mcu
        self.use_mock = use_mock or mock_mcu is not None
        self.mock_clock_enabled = bool(mock_mcu is not None and mock_clock)
        self.auto_confirm = auto_confirm
        self.auto_poll_enabled = auto_poll
        self.auto_connect_mock = auto_connect_mock
        self.initial_calibration_path = initial_calibration_path
        self._closing = False
        self._busy_count = 0
        self._task_queue: "queue.Queue[Any]" = queue.Queue()
        self._ui_queue: "queue.Queue[tuple[Any, ...]]" = queue.Queue()
        self._test_poll_generation = 0
        self._test_poll_inflight = False
        self._last_poll_ms = time.monotonic()
        self._last_mock_advance_ms = time.monotonic()
        self._last_status_poll_ms = time.monotonic()
        self.last_error: Optional[str] = None
        self.last_status_message: str = "就绪"
        self.samples_rows: list[SampleRecord] = []

        self.controller = controller or EditorController(
            on_log=self._on_controller_log,
            on_notification=self._on_controller_notification,
        )
        if controller is not None:
            controller._on_log = self._on_controller_log
            controller._on_notification = self._on_controller_notification

        self.route: Route = initial_route.copy() if initial_route else Route(name="route")
        self.controller.set_route(self.route)
        self.route_path: Optional[str] = None
        self.last_result: Optional[ResultSnapshot] = None
        self.calibration_wizard = CalibrationWizard()
        firmware = Path(__file__).resolve().parents[2] / "dist/firmware/route_car.bin"
        if firmware.is_file():
            try:
                self.calibration_wizard.data["firmware_sha256"] = hashlib.sha256(firmware.read_bytes()).hexdigest()
            except OSError:
                pass
        self.calibration_vars: dict[str, tk.StringVar] = {}
        self.wizard_vars: dict[str, tk.StringVar] = {}
        self.waypoint_sample_vars: list[tk.BooleanVar] = []
        self.waypoint_dwell_vars: list[tk.StringVar] = []
        self.waypoint_row_widgets: list[dict[str, Any]] = []
        self.summary_vars: dict[str, tk.StringVar] = {}
        self.cal_status_vars: dict[str, tk.StringVar] = {}
        self.test_vars: dict[str, tk.StringVar] = {}
        self.diag_vars: dict[str, tk.StringVar] = {}

        self._worker_thread = threading.Thread(
            target=self._worker_loop, name="route-editor-worker", daemon=True
        )
        self._worker_thread.start()

        self._build_styles()
        self._build_ui()
        self._bind_model_to_widgets()
        self.refresh_ports()
        if self.initial_calibration_path:
            self.load_calibration_from_path(self.initial_calibration_path)
        self.redraw_canvases()
        self.update_route_summary()
        self.update_calibration_ui(self.controller.calibration_status)
        self.update_test_ui(self.controller.last_test)
        self.update_diagnostics()
        self._append_log_line("界面已启动。请选择 COM 口连接，或在 --mock 模式下使用模拟下位机。")
        self.root.protocol("WM_DELETE_WINDOW", self.on_close)
        self.root.after(50, self._poll_ui_queue)
        if self.mock_clock_enabled:
            self.root.after(25, self._mock_clock_tick)
        if self.auto_poll_enabled:
            self.root.after(1000, self._status_poll_tick)
        if self.auto_connect_mock and self.mock_mcu is not None:
            self.root.after(100, self.connect_mock)

    # ------------------------------------------------------------------
    # Worker / queue plumbing
    # ------------------------------------------------------------------
    def _on_controller_log(self, entry: LogEntry) -> None:
        self._ui_queue.put(("log", entry))

    def _on_controller_notification(self, event: str, data: dict[str, Any]) -> None:
        self._ui_queue.put(("notify", event, data))

    def _worker_loop(self) -> None:
        while True:
            item = self._task_queue.get()
            if item is None:
                return
            name, fn, on_done = item
            try:
                result = fn()
                error = None
            except Exception as exc:  # noqa: BLE001 - surface to UI thread
                result = None
                error = exc
            self._ui_queue.put(("task_done", name, result, error, on_done))

    def submit_task(
        self,
        name: str,
        fn: Callable[[], Any],
        on_done: Optional[Callable[[Any, Optional[BaseException]], None]] = None,
    ) -> None:
        self._busy_count += 1
        self._task_queue.put((name, fn, on_done))
        self._update_busy_ui()

    def _run_in_background(
        self,
        name: str,
        fn: Callable[[], Any],
        on_done: Optional[Callable[[Any, Optional[BaseException]], None]] = None,
    ) -> None:
        self.submit_task(name, fn, on_done)

    def _poll_ui_queue(self) -> None:
        if self._closing:
            return
        try:
            while True:
                item = self._ui_queue.get_nowait()
                kind = item[0]
                if kind == "log":
                    entry: LogEntry = item[1]
                    self._append_log_line(entry.format())
                elif kind == "notify":
                    self._handle_notification(item[1], item[2])
                elif kind == "task_done":
                    _, name, result, error, on_done = item
                    self._busy_count = max(0, self._busy_count - 1)
                    self._update_busy_ui()
                    if on_done is not None:
                        try:
                            on_done(result, error)
                        except Exception as exc:  # noqa: BLE001
                            self.report_error(f"{name} 回调异常：{exc}", exc=exc)
                    elif error is not None:
                        self.report_error(f"{name} 失败：{error}", exc=error)
                    self.update_diagnostics()
        except queue.Empty:
            pass
        try:
            self.root.after(50, self._poll_ui_queue)
        except Exception:
            pass

    def _handle_notification(self, event: str, data: dict[str, Any]) -> None:
        if event == "status":
            self._apply_status_dict(data.get("status") or {})
        elif event == "session_bound":
            self._log_local(f"会话已绑定：{data.get('token')}")
            # New MCU power-cycle session: drop any stale result/trace/summary
            # left in the UI from the previous board session.
            self._test_poll_generation += 1
            self.display_result(None)
            self.update_test_ui(TestStatus())
        elif event == "session_resumed":
            self._log_local(f"同会话重连：{data.get('token')}")
        elif event == "session_busy":
            self._log_local(
                f"SESSION_BUSY：端口被会话 {data.get('token')} 占用，保留本地状态",
                level="ERROR",
            )
        elif event == "execute":
            self._handle_execute_notification(data)
        elif event == "result":
            self.display_result(self.controller.last_result)
        elif event == "calibration_status":
            self.update_calibration_ui(self.controller.calibration_status)
        elif event == "calibration_diag":
            self._update_flash_diag_note(data.get("diag") or {})
        elif event == "calibration_test":
            test = self.controller.last_test
            self.update_test_ui(test)
        elif event == "calibration_upload":
            self.update_calibration_ui(self.controller.calibration_status)
            self._update_mismatch_text(self.controller.last_calibration_upload)
        elif event == "progress":
            stage = data.get("stage", "")
            self.set_status_message(
                f"上传进度：{stage} "
                + (
                    f"{data.get('index', 0) + 1}/{data.get('total', 0)}"
                    if stage == "POINT"
                    else ""
                )
            )
        elif event == "disconnected":
            self._apply_disconnected(data.get("message"))
        elif event == "connected":
            self.set_status_message(f"已连接 {data.get('port')}")
        self.update_diagnostics()

    def _handle_execute_notification(self, data: dict[str, Any]) -> None:
        if data.get("accepted"):
            self.set_status_message(
                f"下位机已接受执行：run_id={data.get('run_id')} "
                f"state={data.get('state')} countdown={data.get('countdown_ms')} ms"
            )
            if data.get("via_fallback"):
                self._log_local("EXECUTE ACK 超时，已通过 STATUS 确认受理", level="WARN")
            self._log_local(
                "默认执行期间保持 USB 连接；倒计时期间拔线为可选项，车辆由电池继续任务"
            )
        else:
            self.set_status_message(
                f"EXECUTE 未受理：{data.get('message') or data.get('state')}"
            )
        self.update_status_bar()
        self.update_diagnostics()

    def _apply_status_dict(self, status: dict[str, Any]) -> None:
        if not status:
            return
        self.controller_status_updated()
        self.update_status_bar()
        self.update_diagnostics()

    def _apply_disconnected(self, message: Optional[str] = None) -> None:
        self._log_local(
            f"串口连接断开：{message or self.controller.disconnect_reason or ''}",
            level="ERROR",
        )
        self.set_status_message("连接已断开，本地状态与 run_id 已保留；可重新连接恢复")
        self.update_status_bar()
        self.update_diagnostics()

    # ------------------------------------------------------------------
    # UI construction
    # ------------------------------------------------------------------
    def _build_styles(self) -> None:
        try:
            style = ttk.Style(self.root)
            if "clam" in style.theme_names():
                style.theme_use("clam")
            style.configure("TFrame", background=COLORS["bg"])
            style.configure("TLabel", background=COLORS["bg"], font=FONT)
            style.configure("TButton", font=FONT)
            style.configure("TLabelframe", background=COLORS["bg"])
            style.configure("TLabelframe.Label", background=COLORS["bg"], font=FONT_BOLD)
            style.configure("Treeview", font=FONT_SMALL, rowheight=22)
            style.configure("Treeview.Heading", font=FONT_SMALL)
            style.configure("Error.TLabel", foreground=COLORS["error"], font=FONT)
            style.configure("Warn.TLabel", foreground=COLORS["warn"], font=FONT)
            style.configure("Ok.TLabel", foreground=COLORS["ok"], font=FONT)
        except Exception:
            pass

    def _build_ui(self) -> None:
        self.root.configure(bg=COLORS["bg"])
        self.root.columnconfigure(0, weight=1)
        self.root.rowconfigure(1, weight=1)
        self._build_top_bar()
        self.notebook = ttk.Notebook(self.root)
        self.notebook.grid(row=1, column=0, sticky="nsew", padx=8, pady=(0, 4))
        self._build_route_tab()
        self._build_result_tab()
        self._build_calibration_tab()
        self._build_diagnostics_tab()
        self._build_log_panel()
        self._build_status_bar()

    def _build_top_bar(self) -> None:
        bar = ttk.Frame(self.root, padding=(8, 6, 8, 2))
        bar.grid(row=0, column=0, sticky="ew")
        bar.columnconfigure(10, weight=1)
        ttk.Label(bar, text="串口:").grid(row=0, column=0, sticky="w")
        self.port_var = tk.StringVar(value="")
        self.port_combo = ttk.Combobox(
            bar, textvariable=self.port_var, width=22, state="readonly", values=[]
        )
        self.port_combo.grid(row=0, column=1, padx=(4, 4))
        self.btn_scan = ttk.Button(bar, text="扫描COM", command=self.refresh_ports)
        self.btn_scan.grid(row=0, column=2, padx=2)
        self.btn_connect = ttk.Button(bar, text="连接", command=self.on_connect_clicked)
        self.btn_connect.grid(row=0, column=3, padx=2)
        self.btn_disconnect = ttk.Button(bar, text="断开", command=self.disconnect_serial)
        self.btn_disconnect.grid(row=0, column=4, padx=2)
        ttk.Label(bar, text="115200 8N1 无流控 · DTR/RTS=False").grid(
            row=0, column=5, padx=(6, 10)
        )
        self.mode_var = tk.StringVar(value="模拟模式" if self.use_mock else "真实串口")
        ttk.Label(bar, textvariable=self.mode_var, style="Warn.TLabel").grid(
            row=0, column=6, padx=(0, 10)
        )
        self.session_var = tk.StringVar(value="会话: -")
        ttk.Label(bar, textvariable=self.session_var).grid(row=0, column=7, padx=4)
        self.cal_top_var = tk.StringVar(value="校准: 未连接")
        ttk.Label(bar, textvariable=self.cal_top_var).grid(row=0, column=8, padx=4)
        self.state_top_var = tk.StringVar(value="状态: -")
        ttk.Label(bar, textvariable=self.state_top_var).grid(row=0, column=9, padx=4)
        self.countdown_top_var = tk.StringVar(value="倒计时: -")
        ttk.Label(bar, textvariable=self.countdown_top_var, style="Warn.TLabel").grid(
            row=0, column=10, sticky="w", padx=4
        )

    def _build_route_tab(self) -> None:
        tab = ttk.Frame(self.notebook, padding=6)
        self.notebook.add(tab, text="路线编辑")
        tab.columnconfigure(0, weight=1)
        tab.rowconfigure(1, weight=1)
        toolbar = ttk.Frame(tab)
        toolbar.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 6))
        ttk.Label(toolbar, text="名称").pack(side="left")
        self.name_var = tk.StringVar()
        self.name_entry = ttk.Entry(toolbar, textvariable=self.name_var, width=14)
        self.name_entry.pack(side="left", padx=(2, 8))
        self.name_entry.bind("<FocusOut>", lambda e: self.apply_route_name())
        self.name_entry.bind("<Return>", lambda e: self.apply_route_name())
        ttk.Label(toolbar, text="速度 mm/s").pack(side="left")
        self.speed_var = tk.StringVar()
        self.speed_entry = ttk.Entry(toolbar, textvariable=self.speed_var, width=6)
        self.speed_entry.pack(side="left", padx=(2, 8))
        self.speed_entry.bind("<FocusOut>", lambda e: self.apply_route_speed())
        self.speed_entry.bind("<Return>", lambda e: self.apply_route_speed())
        ttk.Label(toolbar, text="转向 mdeg/s").pack(side="left")
        self.turn_rate_var = tk.StringVar()
        self.turn_rate_entry = ttk.Entry(toolbar, textvariable=self.turn_rate_var, width=7)
        self.turn_rate_entry.pack(side="left", padx=(2, 8))
        self.turn_rate_entry.bind("<FocusOut>", lambda e: self.apply_route_turn_rate())
        self.turn_rate_entry.bind("<Return>", lambda e: self.apply_route_turn_rate())
        ttk.Label(toolbar, text="采样失败策略").pack(side="left")
        self.policy_var = tk.StringVar(value="continue")
        self.policy_combo = ttk.Combobox(
            toolbar, textvariable=self.policy_var, values=list(VALID_POLICIES),
            state="readonly", width=9,
        )
        self.policy_combo.pack(side="left", padx=(2, 8))
        self.policy_combo.bind("<<ComboboxSelected>>", lambda e: self.apply_route_policy())
        self.btn_new_route = ttk.Button(toolbar, text="新建路线", command=self.new_route)
        self.btn_new_route.pack(side="left", padx=2)
        self.btn_load_route = ttk.Button(toolbar, text="加载路线JSON", command=self.on_load_route_clicked)
        self.btn_load_route.pack(side="left", padx=2)
        self.btn_save_route = ttk.Button(toolbar, text="保存路线", command=self.on_save_route_clicked)
        self.btn_save_route.pack(side="left", padx=2)
        self.btn_save_execute = ttk.Button(
            toolbar, text="保存并执行", command=self.on_save_execute_clicked
        )
        self.btn_save_execute.pack(side="left", padx=2)
        self.btn_stop = ttk.Button(toolbar, text="停止(STOP)", command=self.on_stop_clicked)
        self.btn_stop.pack(side="left", padx=2)
        self.btn_read_result = ttk.Button(
            toolbar, text="读取结果", command=self.on_read_result_clicked
        )
        self.btn_read_result.pack(side="left", padx=2)

        self.edit_canvas = MetricCanvas(tab, self, role="edit")
        self.edit_canvas.grid(row=1, column=0, sticky="nsew", padx=(0, 6))

        side = ttk.Frame(tab)
        side.grid(row=1, column=1, sticky="ns")
        side.rowconfigure(1, weight=1)
        self.route_summary_var = tk.StringVar(value="")
        ttk.Label(side, textvariable=self.route_summary_var, wraplength=330, style="Ok.TLabel").grid(
            row=0, column=0, sticky="w", pady=(0, 4)
        )
        list_wrap = ttk.Frame(side)
        list_wrap.grid(row=1, column=0, sticky="nsew")
        list_wrap.rowconfigure(0, weight=1)
        list_wrap.columnconfigure(0, weight=1)
        self.points_canvas = tk.Canvas(list_wrap, width=350, height=430, bg="#ffffff", highlightthickness=1)
        self.points_canvas.grid(row=0, column=0, sticky="nsew")
        pts_scroll = ttk.Scrollbar(list_wrap, orient="vertical", command=self.points_canvas.yview)
        pts_scroll.grid(row=0, column=1, sticky="ns")
        self.points_canvas.configure(yscrollcommand=pts_scroll.set)
        self.points_frame = ttk.Frame(self.points_canvas)
        self.points_window = self.points_canvas.create_window((0, 0), window=self.points_frame, anchor="nw")
        self.points_frame.bind(
            "<Configure>",
            lambda e: self.points_canvas.configure(scrollregion=self.points_canvas.bbox("all")),
        )
        self.points_canvas.bind(
            "<Configure>",
            lambda e: self.points_canvas.itemconfigure(self.points_window, width=e.width),
        )
        buttons = ttk.Frame(side)
        buttons.grid(row=2, column=0, sticky="ew", pady=(4, 0))
        self.btn_delete_last = ttk.Button(
            buttons, text="删除末尾点", command=self.delete_last_waypoint
        )
        self.btn_delete_last.pack(side="left")
        ttk.Label(
            buttons,
            text=f"点击网格添加点 · {MIN_POINTS}–{MAX_POINTS} 点 · 相邻≥50mm",
            style="TLabel",
        ).pack(side="left", padx=6)
        self.edit_hint_var = tk.StringVar(value="点击画布添加路点；起点固定在 (0,0)。")
        ttk.Label(side, textvariable=self.edit_hint_var, wraplength=330, style="Warn.TLabel").grid(
            row=3, column=0, sticky="w", pady=(4, 0)
        )

    def _build_result_tab(self) -> None:
        tab = ttk.Frame(self.notebook, padding=6)
        self.notebook.add(tab, text="结果与轨迹")
        tab.columnconfigure(0, weight=1)
        tab.columnconfigure(1, weight=1)
        tab.rowconfigure(1, weight=1)
        bar = ttk.Frame(tab)
        bar.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 4))
        self.result_run_var = tk.StringVar(value="结果：尚未读取")
        ttk.Label(bar, textvariable=self.result_run_var, style="Ok.TLabel").pack(side="left")
        ttk.Button(bar, text="读取当前结果", command=self.on_read_result_clicked).pack(
            side="right", padx=2
        )
        self.result_canvas = MetricCanvas(tab, self, role="result", width=620, height=500)
        self.result_canvas.grid(row=1, column=0, sticky="nsew", padx=(0, 6))
        right = ttk.Frame(tab)
        right.grid(row=1, column=1, sticky="nsew")
        right.rowconfigure(1, weight=1)
        right.columnconfigure(0, weight=1)
        summary = ttk.LabelFrame(right, text="结果摘要（SUMMARY）", padding=4)
        summary.grid(row=0, column=0, sticky="ew", pady=(0, 4))
        names = [
            ("state", "终态 state"),
            ("fault", "故障 fault"),
            ("reached_count", "到点数 reached_count"),
            ("sample_count", "采样数 sample_count"),
            ("trace_count", "轨迹点 trace_count"),
            ("records_truncated", "记录截断 records_truncated"),
            ("trace_interval_ms", "轨迹间隔 trace_interval_ms"),
            ("rx_overflow", "RX溢出 rx_overflow"),
            ("tx_dropped", "TX丢弃 tx_dropped"),
            ("max_control_interval_us", "最大控制间隔 max_control_interval_us"),
            ("calibration_version", "标定版本 calibration_version"),
        ]
        for idx, (key, label) in enumerate(names):
            var = tk.StringVar(value="-")
            self.summary_vars[key] = var
            ttk.Label(summary, text=label).grid(row=idx // 2, column=(idx % 2) * 2, sticky="w", padx=(0, 4))
            ttk.Label(summary, textvariable=var, style="Ok.TLabel").grid(
                row=idx // 2, column=(idx % 2) * 2 + 1, sticky="w", padx=(0, 12)
            )
        self.result_trunc_var = tk.StringVar(value="")
        ttk.Label(summary, textvariable=self.result_trunc_var, style="Error.TLabel").grid(
            row=6, column=0, columnspan=4, sticky="w"
        )
        table_frame = ttk.LabelFrame(right, text="采样记录（SAMPLES）", padding=4)
        table_frame.grid(row=1, column=0, sticky="nsew")
        table_frame.rowconfigure(0, weight=1)
        table_frame.columnconfigure(0, weight=1)
        cols = (
            "point_index", "timestamp_ms", "x_mm", "y_mm", "heading_mdeg",
            "gas_adc", "gas_permille", "gas_quality", "pm_adc",
            "pm_course_milli", "pm_quality",
        )
        self.samples_tree = ttk.Treeview(table_frame, columns=cols, show="headings", height=10)
        widths = {
            "point_index": 55, "timestamp_ms": 75, "x_mm": 55, "y_mm": 55,
            "heading_mdeg": 85, "gas_adc": 65, "gas_permille": 85,
            "gas_quality": 75, "pm_adc": 65, "pm_course_milli": 100,
            "pm_quality": 75,
        }
        for col in cols:
            self.samples_tree.heading(col, text=col)
            self.samples_tree.column(col, width=widths[col], anchor="center", stretch=False)
        self.samples_tree.grid(row=0, column=0, sticky="nsew")
        tree_scroll_y = ttk.Scrollbar(table_frame, orient="vertical", command=self.samples_tree.yview)
        tree_scroll_y.grid(row=0, column=1, sticky="ns")
        tree_scroll_x = ttk.Scrollbar(table_frame, orient="horizontal", command=self.samples_tree.xview)
        tree_scroll_x.grid(row=1, column=0, sticky="ew")
        self.samples_tree.configure(yscrollcommand=tree_scroll_y.set, xscrollcommand=tree_scroll_x.set)
        self.samples_tree.tag_configure("INVALID", foreground=COLORS["error"])
        self.samples_tree.tag_configure("TIMEOUT", foreground=COLORS["warn"])
        self.samples_tree.tag_configure("TRUNCATED", background="#fff3cd")
        self.formula_var = tk.StringVar(
            value="公式：MQ2_ADC_RATIO_V1 gas_permille=(raw_adc*1000+2047)//4095（/10 显示 %）；"
            "PM25_COURSE_V1 pm_course_milli=170*raw_adc-100（/1000 显示 µg/m³）；"
            "标定状态：course_uncalibrated（课程公式，非现场标定）"
        )
        ttk.Label(
            table_frame, textvariable=self.formula_var, wraplength=560, style="Warn.TLabel"
        ).grid(row=2, column=0, columnspan=2, sticky="w", pady=(4, 0))
        self.result_detail_var = tk.StringVar(
            value="点击结果画布上的轨迹/采样点可查看字段（坐标为编码器估计值）"
        )
        ttk.Label(right, textvariable=self.result_detail_var, wraplength=560).grid(
            row=2, column=0, sticky="w", pady=(4, 0)
        )

    def _build_calibration_tab(self) -> None:
        tab = ttk.Frame(self.notebook, padding=4)
        self.notebook.add(tab, text="标定")
        tab.columnconfigure(0, weight=1)
        tab.rowconfigure(0, weight=1)
        outer_canvas = tk.Canvas(tab, bg=COLORS["bg"], highlightthickness=0)
        outer_canvas.grid(row=0, column=0, sticky="nsew")
        outer_scroll = ttk.Scrollbar(tab, orient="vertical", command=outer_canvas.yview)
        outer_scroll.grid(row=0, column=1, sticky="ns")
        outer_canvas.configure(yscrollcommand=outer_scroll.set)
        inner = ttk.Frame(outer_canvas)
        outer_window = outer_canvas.create_window((0, 0), window=inner, anchor="nw")
        inner.bind(
            "<Configure>",
            lambda e: outer_canvas.configure(scrollregion=outer_canvas.bbox("all")),
        )
        outer_canvas.bind(
            "<Configure>", lambda e: outer_canvas.itemconfigure(outer_window, width=e.width)
        )
        inner.columnconfigure(0, weight=1)
        # --- File / Flash section ---
        file_frame = ttk.LabelFrame(inner, text="标定 JSON、读回与 Flash", padding=6)
        file_frame.grid(row=0, column=0, sticky="ew", pady=(0, 6))
        file_frame.columnconfigure(1, weight=1)
        ttk.Label(file_frame, text="标定 JSON:").grid(row=0, column=0, sticky="w")
        self.cal_path_var = tk.StringVar(value="")
        ttk.Entry(file_frame, textvariable=self.cal_path_var).grid(
            row=0, column=1, sticky="ew", padx=4
        )
        ttk.Button(file_frame, text="浏览", command=self.on_browse_calibration_clicked).grid(row=0, column=2, padx=2)
        ttk.Button(file_frame, text="校验并加载", command=self.on_load_calibration_clicked).grid(row=0, column=3, padx=2)
        self.save_flash_var = tk.BooleanVar(value=True)
        ttk.Checkbutton(
            file_frame, text="上传 CHECK 后保存到 Flash", variable=self.save_flash_var
        ).grid(row=0, column=4, padx=4)
        actions = ttk.Frame(file_frame)
        actions.grid(row=1, column=0, columnspan=5, sticky="ew", pady=(4, 4))
        self.btn_upload_cal = ttk.Button(
            actions, text="上传 / GET读回 / CHECK", command=self.on_upload_calibration_clicked
        )
        self.btn_upload_cal.pack(side="left", padx=2)
        ttk.Button(actions, text="读取板载标定状态", command=self.on_read_cal_status_clicked).pack(side="left", padx=2)
        ttk.Button(actions, text="读取Flash诊断(DIAG)", command=self.on_read_cal_diag_clicked).pack(side="left", padx=2)
        self.btn_load_flash = ttk.Button(actions, text="从 Flash 加载", command=self.load_calibration_flash)
        self.btn_load_flash.pack(side="left", padx=2)
        self.btn_save_flash = ttk.Button(actions, text="保存到 Flash", command=self.save_calibration_flash)
        self.btn_save_flash.pack(side="left", padx=2)
        ttk.Button(actions, text="恢复默认 DEFAULTS", command=self.calibration_defaults).pack(side="left", padx=2)
        ttk.Button(actions, text="清除故障并 CHECK", command=self.clear_fault_and_check).pack(side="left", padx=2)
        status_grid = ttk.Frame(file_frame)
        status_grid.grid(row=2, column=0, columnspan=5, sticky="ew")
        for idx, key in enumerate(("cal_ver", "complete", "calibrated", "verified_mask", "fault")):
            var = tk.StringVar(value="-")
            self.cal_status_vars[key] = var
            ttk.Label(status_grid, text=f"{key}:").grid(row=0, column=idx * 2, sticky="w", padx=(0, 2))
            ttk.Label(status_grid, textvariable=var, style="Ok.TLabel").grid(
                row=0, column=idx * 2 + 1, sticky="w", padx=(0, 12)
            )
        self.cal_status_note_var = tk.StringVar(
            value="连接后先读取板上 calibrated；已有效时直接使用，不重复上传。"
        )
        ttk.Label(file_frame, textvariable=self.cal_status_note_var, wraplength=1180, style="Warn.TLabel").grid(
            row=3, column=0, columnspan=5, sticky="w", pady=(2, 0)
        )
        self.cal_mismatch_text = tk.Text(file_frame, height=4, wrap="word", font=FONT_SMALL)
        self.cal_mismatch_text.grid(row=4, column=0, columnspan=5, sticky="ew", pady=(4, 0))
        self.cal_mismatch_text.insert("end", "读回不一致与缺失字段将显示在这里。")
        self.cal_mismatch_text.configure(state="disabled")

        # --- Bench / closed-loop test section ---
        test_frame = ttk.LabelFrame(inner, text="台架与闭环标定试验（RAW / WHEEL / STRAIGHT / TURN / STRAIGHT_DISTANCE / TURN_ANGLE）", padding=6)
        test_frame.grid(row=1, column=0, sticky="ew", pady=(0, 6))
        row1 = ttk.Frame(test_frame)
        row1.pack(fill="x")
        ttk.Label(row1, text="轮位").pack(side="left")
        self.test_wheel_var = tk.StringVar(value="fl")
        self.test_wheel_combo = ttk.Combobox(
            row1, textvariable=self.test_wheel_var, values=list(WHEEL_NAMES),
            state="readonly", width=5,
        )
        self.test_wheel_combo.pack(side="left", padx=(2, 8))
        ttk.Label(row1, text="动作").pack(side="left")
        self.test_action_var = tk.StringVar(value="RAW")
        self.test_action_combo = ttk.Combobox(
            row1,
            textvariable=self.test_action_var,
            values=("RAW", "WHEEL", "STRAIGHT", "TURN", "STRAIGHT_DISTANCE", "TURN_ANGLE"),
            state="readonly", width=17,
        )
        self.test_action_combo.pack(side="left", padx=(2, 8))
        fields = [
            ("pulse", "pulse", "200"),
            ("speed", "speed mm/s", "100"),
            ("duration", "duration ms", "500"),
            ("rate", "turn rate mdeg/s", "20000"),
            ("angle", "angle mdeg", "90000"),
            ("distance", "distance mm", "500"),
        ]
        self.test_field_vars: dict[str, tk.StringVar] = {}
        for key, label, default in fields:
            ttk.Label(row1, text=label).pack(side="left")
            var = tk.StringVar(value=default)
            self.test_field_vars[key] = var
            ttk.Entry(row1, textvariable=var, width=7).pack(side="left", padx=(2, 6))
        row2 = ttk.Frame(test_frame)
        row2.pack(fill="x", pady=(4, 0))
        self.btn_start_test = ttk.Button(row2, text="启动测试", command=self.on_start_test_clicked)
        self.btn_start_test.pack(side="left", padx=2)
        ttk.Button(row2, text="读取测试状态", command=self.on_read_test_clicked).pack(side="left", padx=2)
        ttk.Button(row2, text="停止标定测试", command=self.on_stop_test_clicked).pack(side="left", padx=2)
        ttk.Button(row2, text="CHECK", command=self.on_check_clicked).pack(side="left", padx=2)
        test_status = ttk.Frame(test_frame)
        test_status.pack(fill="x", pady=(4, 0))
        test_fields = [
            ("state", "状态"), ("test_action", "动作"), ("wheel", "轮位"),
            ("duration_ms", "时长/超时ms"), ("elapsed_ms", "已过ms"),
            ("enc_fl", "FL计数"), ("enc_fr", "FR计数"), ("enc_rl", "RL计数"), ("enc_rr", "RR计数"),
            ("distance_mm", "估计距离mm"), ("heading_delta_mdeg", "估计转角mdeg"), ("fault", "故障"),
        ]
        for idx, (key, label) in enumerate(test_fields):
            var = tk.StringVar(value="-")
            self.test_vars[key] = var
            r = idx // 6
            c = (idx % 6) * 2
            ttk.Label(test_status, text=label).grid(row=r, column=c, sticky="w", padx=(0, 2), pady=1)
            ttk.Label(test_status, textvariable=var, style="Ok.TLabel").grid(
                row=r, column=c + 1, sticky="w", padx=(0, 10), pady=1
            )

        # --- First-time wizard section ---
        wiz = ttk.LabelFrame(inner, text="首次标定向导（四轮映射/符号/counts_per_m/PWM 与直行/转角试验）", padding=6)
        wiz.grid(row=2, column=0, sticky="ew", pady=(0, 6))
        wiz.columnconfigure(1, weight=1)
        default_data = self.calibration_wizard.to_dict()

        def add_path_entry(parent: ttk.Frame, row: int, col: int, path: str, label: str, width: int = 10) -> tk.StringVar:
            value = default_data
            for part in path.split("."):
                value = value[part]
            var = tk.StringVar(value=str(value))
            self.wizard_vars[path] = var
            ttk.Label(parent, text=label).grid(row=row, column=col, sticky="w", padx=(0, 2), pady=1)
            ttk.Entry(parent, textvariable=var, width=width).grid(
                row=row, column=col + 1, sticky="w", padx=(0, 8), pady=1
            )
            return var

        meta = ttk.Frame(wiz)
        meta.grid(row=0, column=0, sticky="ew")
        add_path_entry(meta, 0, 0, "calibration_version", "标定版本", 6)
        add_path_entry(meta, 0, 2, "date", "日期", 12)
        add_path_entry(meta, 0, 4, "firmware_sha256", "固件SHA256", 40)
        add_path_entry(meta, 1, 0, "ground", "地面", 24)
        add_path_entry(meta, 1, 2, "load", "负载", 24)
        add_path_entry(meta, 1, 4, "turn.forward_scale_permille", "forward_scale", 8)
        add_path_entry(meta, 1, 6, "turn.effective_track_mm", "track_mm", 8)
        add_path_entry(meta, 1, 8, "turn.scale_permille", "turn_scale", 8)
        add_path_entry(meta, 2, 4, "limits.max_speed_mm_s", "max_speed", 8)
        add_path_entry(meta, 2, 6, "limits.pwm_max", "pwm_max", 8)

        wheel_frame = ttk.Frame(wiz)
        wheel_frame.grid(row=1, column=0, sticky="ew", pady=(4, 2))
        headers = ("轮位", "map(M1..M4)", "encoder_sign", "motor_sign", "counts_per_m", "pwm_start", "pwm_deadzone", "speed_deadzone")
        for c, h in enumerate(headers):
            ttk.Label(wheel_frame, text=h, font=FONT_BOLD).grid(row=0, column=c, sticky="w", padx=2)
        for r, wheel in enumerate(WHEEL_NAMES, start=1):
            ttk.Label(wheel_frame, text=WHEEL_LABELS[wheel]).grid(row=r, column=0, sticky="w", padx=2)
            add_path_entry(wheel_frame, r, 1, f"wheel_map.{wheel}", "", 5)
            add_path_entry(wheel_frame, r, 3, f"encoder_sign.{wheel}", "", 5)
            add_path_entry(wheel_frame, r, 5, f"motor_sign.{wheel}", "", 5)
            add_path_entry(wheel_frame, r, 7, f"wheels.{wheel}.counts_per_m", "", 8)
            add_path_entry(wheel_frame, r, 9, f"wheels.{wheel}.pwm_start", "", 6)
            add_path_entry(wheel_frame, r, 11, f"wheels.{wheel}.pwm_deadzone", "", 6)
            add_path_entry(wheel_frame, r, 13, f"wheels.{wheel}.speed_deadzone_mm_s", "", 6)

        wiz_buttons = ttk.Frame(wiz)
        wiz_buttons.grid(row=2, column=0, sticky="ew", pady=(4, 0))
        ttk.Button(
            wiz_buttons, text="应用向导参数到板卡（RESET+SET+GET读回）", command=self.wizard_apply_parameters
        ).pack(side="left", padx=2)
        ttk.Label(wiz_buttons, text="实测直行 mm").pack(side="left", padx=(8, 2))
        self.wizard_measured_distance_var = tk.StringVar(value="1000")
        ttk.Entry(wiz_buttons, textvariable=self.wizard_measured_distance_var, width=7).pack(side="left")
        ttk.Button(
            wiz_buttons, text="按实测更新 counts_per_m", command=self.wizard_apply_distance_measurement
        ).pack(side="left", padx=2)
        ttk.Label(wiz_buttons, text="实测转角 mdeg").pack(side="left", padx=(8, 2))
        self.wizard_measured_angle_var = tk.StringVar(value="90000")
        ttk.Entry(wiz_buttons, textvariable=self.wizard_measured_angle_var, width=8).pack(side="left")
        ttk.Button(
            wiz_buttons, text="按实测更新 turn_scale", command=self.wizard_apply_turn_measurement
        ).pack(side="left", padx=2)
        wiz_buttons2 = ttk.Frame(wiz)
        wiz_buttons2.grid(row=3, column=0, sticky="ew", pady=(4, 0))
        ttk.Button(
            wiz_buttons2, text="逐轮 RAW 200 测试（所选轮位）", command=self.wizard_test_raw_wheel
        ).pack(side="left", padx=2)
        ttk.Button(
            wiz_buttons2, text="直行距离试验 STRAIGHT_DISTANCE 500mm", command=self.wizard_test_straight
        ).pack(side="left", padx=2)
        ttk.Button(
            wiz_buttons2, text="转角试验 TURN_ANGLE 90000mdeg", command=self.wizard_test_turn
        ).pack(side="left", padx=2)
        ttk.Button(
            wiz_buttons2,
            text="完成向导：写回最终参数+GET校验+CHECK+保存JSON/Flash",
            command=self.wizard_finish,
        ).pack(side="left", padx=2)
        self.wizard_note_var = tk.StringVar(
            value="首次标定向导：① 架空手转核对四轮编码器计数与方向，逐轮 RAW/WHEEL 读取计数与故障；"
            "② 填写四轮 map/sign/counts_per_m/pwm 并“应用向导参数”经 RESET+SET+GET 读回；"
            "③ 执行 STRAIGHT_DISTANCE 与 TURN_ANGLE，输入尺量距离/角标角度更新 counts_per_m/turn_scale；"
            "④ 直接点击“完成向导”：自动把最终参数 SET_* 写回板卡（保留最近一次台架测试记录）、逐节 GET 校验、"
            "CHECK 按完整参数判定 calibrated=1、CALIBRATE SAVE 写入 Flash 并原子保存 JSON；"
            "SET_* 按固件合同清除 verified_mask，首次向导测量记录保留在日志中。"
        )
        ttk.Label(wiz, textvariable=self.wizard_note_var, wraplength=1180, style="Warn.TLabel").grid(
            row=4, column=0, sticky="w", pady=(4, 0)
        )
        self.cal_mismatch_text.configure(state="disabled")

    def _build_diagnostics_tab(self) -> None:
        tab = ttk.Frame(self.notebook, padding=6)
        self.notebook.add(tab, text="诊断")
        tab.columnconfigure(0, weight=1)
        tab.rowconfigure(4, weight=1)
        bar = ttk.Frame(tab)
        bar.grid(row=0, column=0, sticky="ew", pady=(0, 4))
        ttk.Button(bar, text="刷新连接/状态/标定/测试", command=self.on_refresh_diagnostics_clicked).pack(side="left", padx=2)
        ttk.Button(bar, text="保存日志", command=self.on_save_log_clicked).pack(side="left", padx=2)
        ttk.Button(bar, text="清空日志显示", command=self.clear_log_display).pack(side="left", padx=2)
        sections = [
            ("conn", "连接与会话"),
            ("status", "控制与任务状态"),
            ("wheels", "轮计数 / 输出 / 控制间隔"),
            ("flash", "Flash 持久化诊断（CALIBRATE DIAG）"),
            ("serial", "串口统计"),
            ("sampling", "采样与标定状态"),
            ("events", "异步事件（EVENT）"),
        ]
        for idx, (key, title) in enumerate(sections):
            frame = ttk.LabelFrame(tab, text=title, padding=4)
            frame.grid(row=1 + idx, column=0, sticky="ew", pady=2)
            var = tk.StringVar(value="-")
            self.diag_vars[key] = var
            ttk.Label(frame, textvariable=var, wraplength=1220, justify="left", font=FONT_SMALL).pack(
                anchor="w", fill="x"
            )
        raw_frame = ttk.LabelFrame(tab, text="最近日志（可保存）", padding=4)
        raw_frame.grid(row=7, column=0, sticky="nsew", pady=2)
        raw_frame.rowconfigure(0, weight=1)
        raw_frame.columnconfigure(0, weight=1)
        self.diag_log_text = scrolledtext.ScrolledText(raw_frame, height=8, font=FONT_SMALL)
        self.diag_log_text.grid(row=0, column=0, sticky="nsew")
        self.diag_log_text.configure(state="disabled")

    def _build_log_panel(self) -> None:
        frame = ttk.LabelFrame(self.root, text="操作日志（错误明确记录，可保存）", padding=4)
        frame.grid(row=2, column=0, sticky="ew", padx=8, pady=(0, 2))
        frame.columnconfigure(0, weight=1)
        self.log_text = scrolledtext.ScrolledText(frame, height=6, font=FONT_SMALL)
        self.log_text.grid(row=0, column=0, sticky="ew")
        self.log_text.configure(state="disabled")
        log_buttons = ttk.Frame(frame)
        log_buttons.grid(row=1, column=0, sticky="e", pady=(2, 0))
        ttk.Button(log_buttons, text="保存日志", command=self.on_save_log_clicked).pack(side="left", padx=2)
        ttk.Button(log_buttons, text="清空日志显示", command=self.clear_log_display).pack(side="left", padx=2)
        self._log_lines: list[str] = []

    def _build_status_bar(self) -> None:
        bar = ttk.Frame(self.root, padding=(8, 2, 8, 4))
        bar.grid(row=3, column=0, sticky="ew")
        bar.columnconfigure(0, weight=1)
        self.status_message_var = tk.StringVar(value="就绪")
        self.status_message_label = ttk.Label(bar, textvariable=self.status_message_var, style="Ok.TLabel")
        self.status_message_label.grid(row=0, column=0, sticky="w")
        self.busy_var = tk.StringVar(value="")
        ttk.Label(bar, textvariable=self.busy_var, style="Warn.TLabel").grid(row=0, column=1, padx=6)
        self.bottom_state_var = tk.StringVar(value="")
        ttk.Label(bar, textvariable=self.bottom_state_var).grid(row=0, column=2, sticky="e")
        self.update_status_bar()

    # ------------------------------------------------------------------
    # Model binding and route editing
    # ------------------------------------------------------------------
    def _bind_model_to_widgets(self) -> None:
        self._refresh_route_entries()
        self.rebuild_waypoint_list()

    def _refresh_route_entries(self) -> None:
        self.name_var.set(self.route.name)
        self.speed_var.set(str(self.route.speed_mm_s))
        self.turn_rate_var.set(str(self.route.turn_rate_mdeg_s))
        self.policy_var.set(self.route.sample_failure_policy)

    def apply_route_name(self) -> bool:
        value = self.name_var.get()
        if not isinstance(value, str) or not value.strip():
            self.report_error("名称不能为空，已保留原值", code="TYPE")
            self.name_var.set(self.route.name)
            return False
        self.route.name = value
        self.update_route_summary()
        self.controller.set_route(self.route)
        return True

    def apply_route_speed(self) -> bool:
        raw = self.speed_var.get().strip()
        try:
            value = int(raw)
        except ValueError:
            self.report_error("速度必须为整数 mm/s（50–200），已保留原值", code="TYPE")
            self.speed_var.set(str(self.route.speed_mm_s))
            return False
        if not SPEED_MIN_MM_S <= value <= SPEED_MAX_MM_S:
            self.report_error(
                f"速度超出 {SPEED_MIN_MM_S}..{SPEED_MAX_MM_S} mm/s，已保留原值",
                code="RANGE",
            )
            self.speed_var.set(str(self.route.speed_mm_s))
            return False
        self.route.speed_mm_s = value
        self.update_route_summary()
        self.controller.set_route(self.route)
        return True

    def apply_route_turn_rate(self) -> bool:
        raw = self.turn_rate_var.get().strip()
        try:
            value = int(raw)
        except ValueError:
            self.report_error("转向速率必须为整数 mdeg/s（5000–30000），已保留原值", code="TYPE")
            self.turn_rate_var.set(str(self.route.turn_rate_mdeg_s))
            return False
        if not TURN_RATE_MIN_MDEG_S <= value <= TURN_RATE_MAX_MDEG_S:
            self.report_error(
                f"转向速率超出 {TURN_RATE_MIN_MDEG_S}..{TURN_RATE_MAX_MDEG_S} mdeg/s，已保留原值",
                code="RANGE",
            )
            self.turn_rate_var.set(str(self.route.turn_rate_mdeg_s))
            return False
        self.route.turn_rate_mdeg_s = value
        self.update_route_summary()
        self.controller.set_route(self.route)
        return True

    def apply_route_policy(self) -> bool:
        value = self.policy_var.get()
        if value not in VALID_POLICIES:
            self.report_error("采样失败策略必须为小写 continue 或 stop", code="TYPE")
            self.policy_var.set(self.route.sample_failure_policy)
            return False
        self.route.sample_failure_policy = value
        self.update_route_summary()
        self.controller.set_route(self.route)
        return True

    def set_route_parameter(self, name: str, value: Any) -> bool:
        if name == "name":
            self.name_var.set(str(value))
            return self.apply_route_name()
        if name == "speed_mm_s":
            self.speed_var.set(str(value))
            return self.apply_route_speed()
        if name == "turn_rate_mdeg_s":
            self.turn_rate_var.set(str(value))
            return self.apply_route_turn_rate()
        if name == "sample_failure_policy":
            self.policy_var.set(str(value))
            return self.apply_route_policy()
        raise ValueError(f"unknown route parameter {name}")

    def add_waypoint_at_mm(self, x_mm: int, y_mm: int) -> bool:
        try:
            index = self.route.add_waypoint(int(x_mm), int(y_mm))
        except RouteValidationError as exc:
            self.report_error(
                f"添加路点失败 [{exc.code}] {exc.field}: {exc.message}",
                code=exc.code,
            )
            return False
        except Exception as exc:  # noqa: BLE001
            self.report_error(f"添加路点失败：{exc}", code="ADD_FAILED")
            return False
        self.controller.set_route(self.route)
        self.rebuild_waypoint_list()
        self.update_route_summary()
        self.redraw_canvases()
        self.set_status_message(
            f"已添加路点 #{index}：({x_mm}, {y_mm}) mm = ({mm_to_m(x_mm):.2f}, {mm_to_m(y_mm):.2f}) m"
        )
        return True

    def on_canvas_click_pixel(self, cx: float, cy: float) -> bool:
        x_mm, y_mm = self.edit_canvas.canvas_to_world(cx, cy)
        return self.add_waypoint_at_mm(x_mm, y_mm)

    def set_waypoint_sample(self, index: int, sample: bool) -> bool:
        if not 0 <= index < len(self.route.waypoints):
            self.report_error("采样点索引超出范围", code="RANGE")
            return False
        self.route.waypoints[index].sample = bool(sample)
        if index < len(self.waypoint_sample_vars):
            self.waypoint_sample_vars[index].set(bool(sample))
        self.controller.set_route(self.route)
        self.update_route_summary()
        self.redraw_canvases()
        return True

    def set_waypoint_dwell(self, index: int, value: Union[str, int]) -> bool:
        if not 0 <= index < len(self.route.waypoints):
            self.report_error("路点索引超出范围", code="RANGE")
            return False
        old = self.route.waypoints[index].dwell_ms
        try:
            if isinstance(value, bool):
                raise ValueError("bool")
            dwell = int(str(value).strip())
        except ValueError:
            self.report_error("dwell_ms 必须为整数 0–10000，已保留原值", code="TYPE")
            if index < len(self.waypoint_dwell_vars):
                self.waypoint_dwell_vars[index].set(str(old))
            return False
        if not DWELL_MIN_MS <= dwell <= DWELL_MAX_MS:
            self.report_error(
                f"dwell_ms 超出 {DWELL_MIN_MS}..{DWELL_MAX_MS}，已保留原值",
                code="RANGE",
            )
            if index < len(self.waypoint_dwell_vars):
                self.waypoint_dwell_vars[index].set(str(old))
            return False
        self.route.waypoints[index].dwell_ms = dwell
        if index < len(self.waypoint_dwell_vars):
            self.waypoint_dwell_vars[index].set(str(dwell))
        self.controller.set_route(self.route)
        self.update_route_summary()
        self.redraw_canvases()
        return True

    def delete_waypoint(self, index: int) -> bool:
        try:
            self.route.remove_waypoint(index)
        except RouteValidationError as exc:
            self.report_error(
                f"删除路点失败 [{exc.code}] {exc.field}: {exc.message}",
                code=exc.code,
            )
            return False
        self.controller.set_route(self.route)
        self.rebuild_waypoint_list()
        self.update_route_summary()
        self.redraw_canvases()
        return True

    def delete_last_waypoint(self) -> bool:
        if len(self.route.waypoints) <= 1:
            self.report_error("固定起点不可删除；至少保留 1 个点用于编辑", code="POINT_COUNT")
            return False
        return self.delete_waypoint(len(self.route.waypoints) - 1)

    def new_route(self) -> None:
        self.route = Route(name="route")
        self.route_path = None
        self.controller.route_path = None
        self.controller.set_route(self.route)
        self._refresh_route_entries()
        self.rebuild_waypoint_list()
        self.update_route_summary()
        self.redraw_canvases()
        self.set_status_message("已新建空路线（固定起点 (0,0)）")

    @staticmethod
    def _dispose_tk_variable(var: Any) -> None:
        """Safely unset a Tk variable on the Tk main thread and disarm __del__.

        tkinter.Variable.__del__ calls into Tcl; if Python's cyclic GC later
        runs it from a background worker thread it raises or can deadlock.
        Disposing variables explicitly on the main thread avoids that.
        """
        tk_app = getattr(var, "_tk", None)
        if tk_app is None:
            return
        try:
            name = getattr(var, "_name", "")
            if name and tk_app.getboolean(tk_app.call("info", "exists", name)):
                tk_app.globalunsetvar(name)
        except Exception:
            pass
        try:
            commands = getattr(var, "_tclCommands", None)
            if commands:
                for cmd_name in list(commands):
                    try:
                        tk_app.deletecommand(cmd_name)
                    except Exception:
                        pass
                var._tclCommands = None
        except Exception:
            pass
        try:
            var._tk = None
        except Exception:
            pass

    def _dispose_tk_variables(self) -> None:
        seen_objs: set[int] = set()
        seen_vars: set[int] = set()

        def walk(value: Any) -> None:
            if value is None or isinstance(value, (str, bytes, int, float, bool)):
                return
            obj_id = id(value)
            if obj_id in seen_objs:
                return
            seen_objs.add(obj_id)
            if isinstance(value, tk.Variable):
                if obj_id not in seen_vars:
                    seen_vars.add(obj_id)
                    self._dispose_tk_variable(value)
                return
            if isinstance(value, dict):
                for item in list(value.values()):
                    walk(item)
                return
            if isinstance(value, (list, tuple, set)):
                for item in list(value):
                    walk(item)
                return

        try:
            for value in list(self.__dict__.values()):
                walk(value)
        except Exception:
            pass

    def rebuild_waypoint_list(self) -> None:
        for child in self.points_frame.winfo_children():
            child.destroy()
        for var in list(self.waypoint_sample_vars) + list(self.waypoint_dwell_vars):
            self._dispose_tk_variable(var)
        self.waypoint_sample_vars = []
        self.waypoint_dwell_vars = []
        self.waypoint_row_widgets = []
        header = ttk.Frame(self.points_frame)
        header.grid(row=0, column=0, sticky="ew")
        ttk.Label(header, text="#", width=3).grid(row=0, column=0)
        ttk.Label(header, text="x,y (mm / m)", width=20).grid(row=0, column=1)
        ttk.Label(header, text="采样", width=5).grid(row=0, column=2)
        ttk.Label(header, text="dwell_ms", width=9).grid(row=0, column=3)
        ttk.Label(header, text="操作", width=6).grid(row=0, column=4)
        for index, wp in enumerate(self.route.waypoints):
            row = ttk.Frame(self.points_frame)
            row.grid(row=index + 1, column=0, sticky="ew", pady=1)
            ttk.Label(row, text=str(index), width=3).grid(row=0, column=0)
            if wp.sample:
                xy_style = "Ok.TLabel"
            else:
                xy_style = "TLabel"
            ttk.Label(
                row,
                text=f"{wp.x_mm},{wp.y_mm} / {mm_to_m(wp.x_mm):.2f},{mm_to_m(wp.y_mm):.2f}",
                width=22,
                style=xy_style,
            ).grid(row=0, column=1, sticky="w")
            sample_var = tk.BooleanVar(value=bool(wp.sample))
            self.waypoint_sample_vars.append(sample_var)
            chk = ttk.Checkbutton(
                row,
                variable=sample_var,
                command=lambda i=index, v=sample_var: self.set_waypoint_sample(i, v.get()),
            )
            chk.grid(row=0, column=2)
            dwell_var = tk.StringVar(value=str(wp.dwell_ms))
            self.waypoint_dwell_vars.append(dwell_var)
            entry = ttk.Entry(row, textvariable=dwell_var, width=7)
            entry.grid(row=0, column=3, padx=2)
            entry.bind(
                "<FocusOut>", lambda e, i=index, v=dwell_var: self._on_dwell_entry_commit(i, v)
            )
            entry.bind(
                "<Return>", lambda e, i=index, v=dwell_var: self._on_dwell_entry_commit(i, v)
            )
            btn = ttk.Button(
                row, text="删除", width=5,
                command=lambda i=index: self.delete_waypoint(i),
            )
            if index == 0:
                btn.state(["disabled"])
            btn.grid(row=0, column=4)
            self.waypoint_row_widgets.append(
                {"frame": row, "sample_var": sample_var, "check": chk, "dwell_var": dwell_var, "entry": entry, "delete": btn}
            )
        self.points_canvas.update_idletasks()

    def _on_dwell_entry_commit(self, index: int, var: tk.StringVar) -> None:
        self.set_waypoint_dwell(index, var.get())

    def toggle_waypoint_sample_widget(self, index: int, value: Optional[bool] = None) -> bool:
        if not 0 <= index < len(self.waypoint_sample_vars):
            return False
        var = self.waypoint_sample_vars[index]
        new_value = bool(not var.get()) if value is None else bool(value)
        var.set(new_value)
        return self.set_waypoint_sample(index, new_value)

    def update_route_summary(self) -> None:
        points = len(self.route.waypoints)
        samples = self.route.sample_indices()
        try:
            policy_upper = self.route.policy_protocol()
            policy_byte = self.route.policy_byte()
        except Exception:
            policy_upper = "?"
            policy_byte = "?"
        text = (
            f"点数 {points}/{MAX_POINTS}，采样索引 {samples or '无'}；"
            f"策略 JSON={self.route.sample_failure_policy} → BEGIN={policy_upper} / route_crc字节={policy_byte}；"
            f"起点朝向 {START_HEADING_MDEG} mdeg (+Y)"
        )
        self.route_summary_var.set(text)
        if points < MIN_POINTS:
            self.edit_hint_var.set("路线至少需要 2 个点才能保存/执行；请继续点击画布添加路点。")
        else:
            self.edit_hint_var.set("可继续点击添加、勾选采样点并设置 dwell_ms；相邻点距离至少 50 mm。")

    def redraw_canvases(self) -> None:
        try:
            self.edit_canvas.redraw(route=self.route, result=self.last_result)
            self.result_canvas.redraw(route=self.route, result=self.last_result)
        except Exception:
            pass

    # ------------------------------------------------------------------
    # File dialog wrappers (overridable in tests)
    # ------------------------------------------------------------------
    def ask_open_route_path(self) -> str:
        return filedialog.askopenfilename(
            title="加载路线 JSON",
            filetypes=[("路线 JSON", "*.json"), ("所有文件", "*.*")],
        )

    def ask_save_route_path(self) -> str:
        return filedialog.asksaveasfilename(
            title="保存路线 JSON",
            defaultextension=".json",
            filetypes=[("路线 JSON", "*.json"), ("所有文件", "*.*")],
        )

    def ask_open_calibration_path(self) -> str:
        return filedialog.askopenfilename(
            title="选择标定 JSON",
            filetypes=[("标定 JSON", "*.json"), ("所有文件", "*.*")],
        )

    def ask_save_calibration_path(self) -> str:
        return filedialog.asksaveasfilename(
            title="保存标定 JSON",
            defaultextension=".json",
            filetypes=[("标定 JSON", "*.json"), ("所有文件", "*.*")],
        )

    def ask_save_log_path(self) -> str:
        return filedialog.asksaveasfilename(
            title="保存日志",
            defaultextension=".txt",
            filetypes=[("文本日志", "*.txt"), ("所有文件", "*.*")],
        )

    def _choose_save_path(self, path: Optional[Union[str, Path]], current: Optional[str], asker: Callable[[], str]) -> Optional[str]:
        if path is not None:
            return str(path)
        if current:
            return str(current)
        selected = asker()
        return str(selected) if selected else None

    # ------------------------------------------------------------------
    # Route load / save / execute
    # ------------------------------------------------------------------
    def on_load_route_clicked(self) -> None:
        path = self.ask_open_route_path()
        if path:
            self.load_route_from_path(path)

    def load_route_from_path(self, path: Union[str, Path]) -> bool:
        try:
            route = self.controller.load_route_file(path)
        except ControllerError as exc:
            self.report_error(f"加载路线失败 [{exc.code}] {exc.message}", code=exc.code, exc=exc)
            return False
        except Exception as exc:  # noqa: BLE001
            self.report_error(f"加载路线失败：{exc}", code="LOAD_FAILED", exc=exc)
            return False
        self.route = route
        self.route_path = str(path)
        self._refresh_route_entries()
        self.rebuild_waypoint_list()
        self.update_route_summary()
        self.redraw_canvases()
        self.set_status_message(f"已加载路线：{path}（{len(self.route.waypoints)} 点）")
        return True

    def on_save_route_clicked(self) -> None:
        path = self._choose_save_path(None, self.route_path, self.ask_save_route_path)
        if not path:
            return
        self.save_route_to_path(path)

    def save_route_to_path(self, path: Union[str, Path]) -> bool:
        # Local validation and atomic save only; does not touch serial client.
        try:
            result = self.controller.save_route(path, self.route)
        except ControllerError as exc:
            self.report_error(f"保存路线失败 [{exc.code}] {exc.message}", code=exc.code, exc=exc)
            return False
        except Exception as exc:  # noqa: BLE001
            self.report_error(f"保存路线失败：{exc}", code="SAVE_FAILED", exc=exc)
            return False
        self.route_path = result.path
        self.set_status_message(f"路线已保存：{result.path}")
        self._log_local(f"路线已原子保存：{result.path}")
        return True

    def on_save_execute_clicked(self) -> None:
        path = self._choose_save_path(None, self.route_path, self.ask_save_route_path)
        if path:
            self.save_and_execute(path)

    def save_and_execute(
        self,
        path: Union[str, Path],
        *,
        skip_confirm: bool = False,
    ) -> None:
        # Pre-validate on UI thread for immediate feedback; actual save+upload
        # runs in the background worker so the UI stays responsive.
        try:
            self.route.validate()
        except RouteValidationError as exc:
            self.report_error(
                f"校验失败 [{exc.code}] {exc.field}: {exc.message}",
                code=exc.code,
            )
            return
        if not skip_confirm and not self.auto_confirm:
            status = self.controller.status
            if (
                status is not None
                and (
                    status.run_id != 0
                    or status.state in ("completed", "cancelled", "fault")
                )
            ):
                ok = messagebox.askyesno(
                    "确认车辆位置",
                    "请确认车辆已重新摆到原点 (0,0) 并朝向 +Y（90000 mdeg）。\n继续执行新的 run_id？",
                )
                if not ok:
                    self.report_error("用户取消执行：未确认车辆已重新摆到原点并朝 +Y", code="CANCELLED")
                    return
        route_copy = self.route.copy()
        path_str = str(path)

        def task() -> ExecutionOutcome:
            return self.controller.execute_route(
                path_str, route_copy, confirm_callback=(lambda s: True) if skip_confirm or self.auto_confirm else None
            )

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("保存并执行", error)
                return
            if result is None:
                return
            outcome: ExecutionOutcome = result
            self.route_path = path_str
            if outcome.accepted:
                self.set_status_message(
                    f"下位机已接受执行：run_id={outcome.run_id} state={outcome.state} "
                    f"countdown={outcome.countdown_ms} ms；{outcome.message}"
                )
                self._log_local(
                    f"执行已受理：route_id={outcome.route_id} run_id={outcome.run_id} "
                    f"state={outcome.state} countdown={outcome.countdown_ms} ms"
                )
            else:
                self.set_status_message(f"EXECUTE 未受理：{outcome.message}")
                self._log_local(f"EXECUTE 未受理：{outcome.message}", level="WARN")
            self.update_status_bar()
            self.update_diagnostics()

        self.submit_task("保存并执行", task, done)

    def on_stop_clicked(self) -> None:
        run_id = None
        if self.controller.status is not None and self.controller.status.run_id:
            run_id = self.controller.status.run_id
        elif self.controller.last_execution is not None:
            run_id = self.controller.last_execution.run_id

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("停止", error)
                return
            self.set_status_message(f"STOP 已确认：run_id={run_id} state={result}")
            self.update_status_bar()
            self.update_diagnostics()

        self.submit_task("停止", lambda: self.controller.stop_run(run_id), done)

    def on_read_result_clicked(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("读取结果", error)
                return
            if isinstance(result, ResultSnapshot):
                self.display_result(result)
                self.set_status_message(
                    f"结果读取完成：run_id={result.run_id} state={result.summary.state}"
                )

        self.submit_task("读取结果", lambda: self.controller.fetch_results(), done)

    # ------------------------------------------------------------------
    # Result display / overlay
    # ------------------------------------------------------------------
    def display_result(self, result: Optional[ResultSnapshot]) -> None:
        self.last_result = result
        if result is None:
            self.result_run_var.set("结果：尚未读取")
            for var in self.summary_vars.values():
                var.set("-")
            for iid in self.samples_tree.get_children():
                self.samples_tree.delete(iid)
            self.result_trunc_var.set("")
            self.redraw_canvases()
            return
        s = result.summary
        self.result_run_var.set(
            f"run_id={result.run_id} · 读取时间 {result.fetched_at} · "
            f"编码器估计轨迹 {len(result.trace)} 点 / 采样 {len(result.samples)} 条"
        )
        values = {
            "state": s.state,
            "fault": s.fault,
            "reached_count": str(s.reached_count),
            "sample_count": str(s.sample_count),
            "trace_count": str(s.trace_count),
            "records_truncated": str(s.records_truncated),
            "trace_interval_ms": str(s.trace_interval_ms),
            "rx_overflow": str(s.rx_overflow),
            "tx_dropped": str(s.tx_dropped),
            "max_control_interval_us": str(s.max_control_interval_us),
            "calibration_version": str(s.calibration_version),
        }
        for key, value in values.items():
            if key in self.summary_vars:
                self.summary_vars[key].set(value)
        if s.records_truncated:
            self.result_trunc_var.set("记录已截断：records_truncated=1（采样缓冲已满，后续点未追加）")
            self.samples_tree.tag_configure("TRUNCATED", background="#fff3cd")
        else:
            self.result_trunc_var.set("")
        for iid in self.samples_tree.get_children():
            self.samples_tree.delete(iid)
        self.samples_rows = list(result.samples)
        for sample in result.samples:
            tags: list[str] = []
            if sample.gas_quality in ("INVALID", "TIMEOUT"):
                tags.append(sample.gas_quality)
            if sample.pm_quality in ("INVALID", "TIMEOUT"):
                tags.append(sample.pm_quality)
            if s.records_truncated:
                tags.append("TRUNCATED")
            row_values = (
                sample.point_index,
                sample.timestamp_ms,
                sample.x_mm,
                sample.y_mm,
                sample.heading_mdeg,
                sample.gas_adc,
                sample.gas_permille,
                sample.gas_quality,
                sample.pm_adc,
                sample.pm_course_milli,
                sample.pm_quality,
            )
            self.samples_tree.insert("", "end", values=row_values, tags=tuple(tags))
        self.result_detail_var.set(
            "点击结果画布上的轨迹/采样点可查看字段；灰色/橙色标注表示质量 TIMEOUT/INVALID。"
        )
        self.redraw_canvases()
        self.update_status_bar()
        self.update_diagnostics()

    def on_result_canvas_click(self, x_mm: int, y_mm: int) -> None:
        result = self.last_result
        if result is None:
            self.result_detail_var.set("尚无结果；请先完成任务并读取结果。")
            return
        candidates: list[tuple[float, str]] = []
        for pt in result.trace:
            d = math.hypot(pt.x_mm - x_mm, pt.y_mm - y_mm)
            candidates.append((d, f"TRACE t={pt.timestamp_ms}ms x={pt.x_mm}mm y={pt.y_mm}mm heading={pt.heading_mdeg}mdeg"))
        for sample in result.samples:
            d = math.hypot(sample.x_mm - x_mm, sample.y_mm - y_mm)
            candidates.append(
                (
                    d,
                    f"SAMPLE point={sample.point_index} t={sample.timestamp_ms}ms "
                    f"x={sample.x_mm}mm y={sample.y_mm}mm heading={sample.heading_mdeg}mdeg "
                    f"gas_adc={sample.gas_adc} gas_permille={sample.gas_permille} gas_quality={sample.gas_quality} "
                    f"pm_adc={sample.pm_adc} pm_course_milli={sample.pm_course_milli} pm_quality={sample.pm_quality} "
                    f"({sample.formula_text})",
                )
            )
        if not candidates:
            self.result_detail_var.set("该结果没有轨迹或采样点。")
            return
        candidates.sort(key=lambda item: item[0])
        self.result_detail_var.set(candidates[0][1])

    # ------------------------------------------------------------------
    # Connection
    # ------------------------------------------------------------------
    def refresh_ports(self) -> list[dict[str, str]]:
        ports = list_com_ports()
        self._com_ports = ports
        values = []
        for p in ports:
            desc = f" - {p['description']}" if p["description"] else ""
            values.append(f"{p['device']}{desc}")
        if self.use_mock and self.mock_mcu is not None:
            values.insert(0, "MOCK (模拟下位机)")
        self.port_combo["values"] = values
        if values and self.port_var.get() not in values:
            self.port_var.set(values[0])
        if not ports and not self.use_mock:
            self.set_status_message("未发现 COM 口（确认 pyserial 已安装且设备已连接）")
        return ports

    def _selected_port(self) -> Optional[str]:
        selection = self.port_var.get().strip()
        if selection.startswith("MOCK"):
            return "MOCK"
        if not selection:
            return None
        return selection.split(" - ", 1)[0].strip()

    def on_connect_clicked(self) -> None:
        port = self._selected_port()
        if not port:
            self.report_error("请选择 COM 口", code="NO_PORT")
            return
        if port == "MOCK":
            self.connect_mock()
        else:
            self.connect_port(port)

    def connect_mock(self, mcu: Any = None) -> None:
        mcu = mcu or self.mock_mcu
        if mcu is None:
            self.report_error("未配置模拟下位机", code="NO_MOCK")
            return

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("连接模拟下位机", error)
                return
            self._after_connected(result)

        self.submit_task("连接模拟下位机", lambda: self.controller.connect_mock(mcu), done)

    def connect_port(self, port: str) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error(f"连接 {port}", error)
                return
            self._after_connected(result)

        self.submit_task(f"连接 {port}", lambda: self.controller.connect_port(port), done)

    def _after_connected(self, status: Any) -> None:
        self.set_status_message(
            f"已连接：{self.controller.port_label}，会话 {self.controller.session_token}"
            + ("（同会话恢复）" if self.controller.bound else "")
        )
        self.update_status_bar()
        self.update_calibration_ui(self.controller.calibration_status)
        self._update_flash_diag_note()
        self.update_diagnostics()
        # Show cached result only for a same-session reconnect; a new MCU
        # session leaves controller.last_result empty and clears the UI.
        if self.controller.last_result is not None:
            self.display_result(self.controller.last_result)
        else:
            self.display_result(None)

    def disconnect_serial(self) -> None:
        self.controller.disconnect()
        self._apply_disconnected("手动断开")
        self.disconnect_finished()

    def disconnect_finished(self) -> None:
        self.update_status_bar()
        self.update_diagnostics()

    # ------------------------------------------------------------------
    # Status / calibration / test display
    # ------------------------------------------------------------------
    def controller_status_updated(self) -> None:
        self.update_status_bar()
        if self.controller.status is not None:
            self.controller.calibration_status.calibrated = int(self.controller.status.calibrated)
        self.update_calibration_ui(self.controller.calibration_status)

    def update_status_bar(self) -> None:
        ctl = self.controller
        status = ctl.status
        session_text = ctl.session_token if ctl.bound else (
            ctl.occupied_token if ctl.occupied_token else "-"
        )
        self.session_var.set(f"会话: {session_text}")
        calib = int(ctl.calibration_status.calibrated or (status.calibrated if status else 0))
        self.cal_top_var.set(f"校准: {'有效' if calib else '未校准'}")
        if status is not None:
            self.state_top_var.set(f"状态: {status.state}")
            self.countdown_top_var.set(
                f"倒计时: {status.countdown_ms} ms" if status.state == "countdown" else "倒计时: -"
            )
            self.bottom_state_var.set(
                f"state={status.state} route_id={status.route_id} run_id={status.run_id} "
                f"point={status.point_index} countdown={status.countdown_ms}ms "
                f"fault={status.fault} calibrated={status.calibrated}"
            )
        else:
            self.state_top_var.set("状态: -")
            self.countdown_top_var.set("倒计时: -")
            self.bottom_state_var.set("未连接硬件/模拟器")
        self.busy_var.set(
            f"后台任务 {self._busy_count} 项运行中；UI 保持响应" if self._busy_count else ""
        )
        self._update_action_states()

    def update_calibration_ui(self, info: Optional[CalibrationStatusInfo] = None) -> None:
        if info is None:
            info = self.controller.calibration_status
        if not hasattr(self, "cal_status_vars"):
            return
        self.cal_status_vars["cal_ver"].set(str(info.cal_ver))
        self.cal_status_vars["complete"].set(str(info.complete))
        self.cal_status_vars["calibrated"].set(str(info.calibrated))
        mask_bits = "".join(
            f"{WHEEL_NAMES[i].upper()}={'1' if info.verified_mask & (1 << i) else '0'} "
            for i in range(4)
        )
        self.cal_status_vars["verified_mask"].set(
            f"0x{info.verified_mask:X} ({mask_bits.strip()})"
        )
        self.cal_status_vars["fault"].set(info.fault)
        if self.controller.status is not None:
            self.cal_top_var.set(f"校准: {'有效' if info.calibrated else '未校准'}")
            self.bottom_state_var.set(
                f"state={self.controller.status.state} route_id={self.controller.status.route_id} "
                f"run_id={self.controller.status.run_id} point={self.controller.status.point_index} "
                f"countdown={self.controller.status.countdown_ms}ms fault={self.controller.status.fault} "
                f"calibrated={self.controller.status.calibrated}"
            )
        self.update_diagnostics()
        self._update_action_states()

    def update_test_ui(self, test: Optional[TestStatus] = None) -> None:
        if test is None:
            test = self.controller.last_test
        if not hasattr(self, "test_vars"):
            return
        for key, value in test.to_dict().items():
            if key in self.test_vars:
                self.test_vars[key].set(str(value))
        self.update_diagnostics()

    def _update_flash_diag_note(self, diag: Optional[dict[str, Any]] = None) -> None:
        if not hasattr(self, "cal_status_note_var"):
            return
        if diag is None:
            diag = self.controller.calibration_diag
        if not diag:
            self.cal_status_note_var.set(
                "连接后先读取板上 calibrated；已有效时直接使用，不重复上传。"
            )
            return
        self.cal_status_note_var.set(
            f"Flash DIAG：schema={diag.get('schema', '-')} length={diag.get('length', '-')} "
            f"generation={diag.get('generation', '-')} slot={diag.get('slot', '-')} "
            f"crc32={diag.get('crc32', '-')} slot0_valid={diag.get('slot0_valid', '-')} "
            f"slot1_valid={diag.get('slot1_valid', '-')}（DIAG 只读，SAVE 才写 Flash）"
        )

    def _update_mismatch_text(self, result: Optional[CalibrationUploadResult]) -> None:
        lines: list[str] = []
        if result is None:
            lines.append("尚无上传结果。")
        else:
            if result.error:
                lines.append(f"错误：{result.error} {result.message}")
            lines.append(
                f"calibrated={result.calibrated} complete={result.complete} "
                f"verified_mask=0x{result.verified_mask:X} checked={result.checked} "
                f"flash_saved={result.flash_saved}"
                + (
                    f" flash_generation={result.flash_generation}"
                    if result.flash_generation is not None
                    else ""
                )
                + (f" flash_error={result.flash_error}" if result.flash_error else "")
            )
            for item in result.mismatches:
                lines.append(
                    f"读回不一致 {item.get('section', '')}.{item.get('path', '')}: "
                    f"期望 {item.get('expected')} 实际 {item.get('actual')} ({item.get('reason', '')})"
                )
            if not result.mismatches and not result.error:
                lines.append("GET 读回与标定 JSON 一致。")
        self.cal_mismatch_text.configure(state="normal")
        self.cal_mismatch_text.delete("1.0", "end")
        self.cal_mismatch_text.insert("end", "\n".join(lines))
        self.cal_mismatch_text.configure(state="disabled")

    # ------------------------------------------------------------------
    # Calibration actions
    # ------------------------------------------------------------------
    def on_browse_calibration_clicked(self) -> None:
        path = self.ask_open_calibration_path()
        if path:
            self.cal_path_var.set(path)
            self.load_calibration_from_path(path)

    def on_load_calibration_clicked(self) -> None:
        path = self.cal_path_var.get().strip()
        if not path:
            path = self.ask_open_calibration_path()
            if path:
                self.cal_path_var.set(path)
        if path:
            self.load_calibration_from_path(path)

    def load_calibration_from_path(self, path: Union[str, Path]) -> bool:
        try:
            cal = self.controller.load_calibration_file(path)
        except ControllerError as exc:
            self.report_error(f"标定文件校验失败 [{exc.code}] {exc.message}", code=exc.code, exc=exc)
            return False
        except Exception as exc:  # noqa: BLE001
            self.report_error(f"标定文件校验失败：{exc}", code="CALIBRATE_JSON", exc=exc)
            return False
        self.cal_path_var.set(str(path))
        self.set_status_message(
            f"标定 JSON 校验通过：version={cal.calibration_version}（未发送串口帧）"
        )
        return True

    def _upload_calibration_task(
        self,
        cal: Optional[Calibration],
        *,
        save_flash: bool,
        run_check: bool,
        done_extra: Optional[Callable[[CalibrationUploadResult], None]] = None,
    ) -> None:
        def task() -> CalibrationUploadResult:
            return self.controller.upload_calibration(
                cal, save_flash=save_flash, run_check=run_check
            )

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("标定上传", error)
                return
            res: CalibrationUploadResult = result
            self.update_calibration_ui(self.controller.calibration_status)
            self._update_mismatch_text(res)
            self._update_flash_diag_note()
            if res.error:
                self.report_error(
                    f"标定上传未通过 [{res.error}] {res.message}",
                    code=res.error,
                )
            else:
                self.set_status_message(
                    f"标定上传完成：calibrated={res.calibrated} complete={res.complete} "
                    f"verified_mask=0x{res.verified_mask:X} flash_saved={res.flash_saved}"
                    + (
                        f" generation={res.flash_generation}"
                        if res.flash_generation is not None
                        else ""
                    )
                    + (f" flash_error={res.flash_error}" if res.flash_error else "")
                )
            if done_extra is not None and res.error is None:
                done_extra(res)

        self.submit_task("标定上传", task, done)

    def on_upload_calibration_clicked(self) -> None:
        if self.controller.calibration is None:
            self.report_error("请先选择并校验标定 JSON 文件", code="CALIBRATE")
            return
        self.upload_loaded_calibration(
            save_flash=bool(self.save_flash_var.get()), run_check=True
        )

    def upload_loaded_calibration(
        self, *, save_flash: Optional[bool] = None, run_check: bool = True
    ) -> None:
        if self.controller.calibration is None:
            self.report_error("没有已加载的标定 JSON", code="CALIBRATE")
            return
        if save_flash is None:
            save_flash = bool(self.save_flash_var.get())
        self._upload_calibration_task(
            self.controller.calibration.copy(),
            save_flash=bool(save_flash),
            run_check=run_check,
        )

    def on_read_cal_status_clicked(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("读取板载标定状态", error)
                return
            self.update_calibration_ui(result)
            self.set_status_message(
                f"板载标定状态：cal_ver={result.cal_ver} complete={result.complete} "
                f"calibrated={result.calibrated} verified_mask=0x{result.verified_mask:X} fault={result.fault}"
            )

        self.submit_task("读取板载标定状态", lambda: self.controller.read_calibration_status(), done)

    def load_calibration_flash(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("从 Flash 加载标定", error)
                return
            self.update_calibration_ui(result)
            self._update_flash_diag_note()
            if result.calibrated:
                self.set_status_message(
                    "已从 Flash 加载有效标定并直接使用（calibrated=1）"
                )
            else:
                self.set_status_message(
                    f"Flash 标定已加载但 calibrated={result.calibrated}（fault={result.fault}）"
                )

        self.submit_task("从 Flash 加载标定", lambda: self.controller.calibration_load(), done)

    def on_read_cal_diag_clicked(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("读取 Flash 诊断 DIAG", error)
                return
            self._update_flash_diag_note(result)
            self.set_status_message(
                f"Flash DIAG：generation={result.get('generation')} slot={result.get('slot')} "
                f"crc32={result.get('crc32')} slot0={result.get('slot0_valid')} "
                f"slot1={result.get('slot1_valid')} calibrated={result.get('calibrated')}"
            )
            self.update_diagnostics()

        self.submit_task("读取 Flash 诊断 DIAG", lambda: self.controller.read_calibration_diag(), done)

    def save_calibration_flash(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("保存标定到 Flash", error)
                return
            generation = result.get("generation") if isinstance(result, dict) else None
            self.set_status_message(
                f"标定已通过 CALIBRATE SAVE 保存到 Flash（generation={generation}）"
            )
            self._log_local(f"CALIBRATE SAVE 完成 generation={generation}")
            self._update_flash_diag_note()

        self.submit_task("保存标定到 Flash", lambda: self.controller.calibration_save(), done)

    def calibration_defaults(self) -> None:
        if not self.auto_confirm:
            try:
                if not messagebox.askyesno(
                    "恢复默认标定",
                    "DEFAULTS 仅将 RAM 标定恢复为内置默认值，不写入也不擦除 Flash 中已保存记录。继续？",
                ):
                    return
            except Exception:
                pass

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("恢复默认标定", error)
                return
            self.update_calibration_ui(result)
            self._update_flash_diag_note()
            self.set_status_message(
                f"CALIBRATE DEFAULTS 完成（仅 RAM 默认，不擦除 Flash）：calibrated={result.calibrated} complete={result.complete}"
            )

        self.submit_task("恢复默认标定", lambda: self.controller.calibration_defaults(), done)

    def clear_fault_and_check(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("清除故障并 CHECK", error)
                return
            self.update_calibration_ui(self.controller.calibration_status)
            check = result.get("check") if isinstance(result, dict) else None
            self.set_status_message(
                "已发送 CLEAR_FAULT 并 CHECK"
                + (f"：calibrated={check.get('calibrated')} complete={check.get('complete')}" if check else "")
            )

        self.submit_task("清除故障并 CHECK", lambda: self.controller.calibration_clear_fault(), done)

    def on_check_clicked(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("CALIBRATE CHECK", error)
                return
            self.update_calibration_ui(self.controller.calibration_status)
            if isinstance(result, dict):
                self.set_status_message(
                    f"CHECK：complete={result.get('complete')} calibrated={result.get('calibrated')} "
                    f"verified_mask=0x{int(result.get('verified_mask', 0)):X}"
                )
            self.update_diagnostics()

        self.submit_task("CALIBRATE CHECK", lambda: self.controller.calibration_check(), done)

    def on_start_test_clicked(self) -> None:
        action = self.test_action_var.get()
        wheel = WHEEL_NAMES.index(self.test_wheel_var.get()) if self.test_wheel_var.get() in WHEEL_NAMES else 0
        try:
            if action == "RAW":
                args = [wheel, int(self.test_field_vars["pulse"].get()), int(self.test_field_vars["duration"].get())]
            elif action == "WHEEL":
                args = [wheel, int(self.test_field_vars["speed"].get()), int(self.test_field_vars["duration"].get())]
            elif action == "STRAIGHT":
                args = [int(self.test_field_vars["speed"].get()), int(self.test_field_vars["duration"].get())]
            elif action == "TURN":
                args = [int(self.test_field_vars["rate"].get()), int(self.test_field_vars["duration"].get())]
            elif action == "STRAIGHT_DISTANCE":
                args = [int(self.test_field_vars["distance"].get()), int(self.test_field_vars["speed"].get())]
            elif action == "TURN_ANGLE":
                args = [int(self.test_field_vars["angle"].get()), int(self.test_field_vars["rate"].get())]
            else:
                self.report_error(f"未知测试动作 {action}", code="BAD_ACTION")
                return
        except ValueError:
            self.report_error("标定测试参数必须为整数", code="TYPE")
            return
        self.start_calibration_test(action, args)

    def start_calibration_test(self, action: str, args: Sequence[Union[str, int]]) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error(f"启动标定测试 {action}", error)
                return
            self.set_status_message(
                f"CALIBRATE {action} 已受理：时长/超时 {result.get('duration_ms')} ms，正在通过 GET TEST 轮询"
            )
            self._test_poll_generation += 1
            generation = self._test_poll_generation
            self.root.after(150, lambda: self._poll_test_async(generation))

        self.submit_task(
            f"启动标定测试 {action}",
            lambda: self.controller.calibration_start_test(action, args),
            done,
        )

    def _poll_test_async(self, generation: int) -> None:
        if self._closing or generation != self._test_poll_generation:
            return
        if self._test_poll_inflight:
            self.root.after(150, lambda: self._poll_test_async(generation))
            return
        if not self.controller.bound or not self.controller.connected:
            return
        self._test_poll_inflight = True

        def done(result: Any, error: Optional[BaseException]) -> None:
            self._test_poll_inflight = False
            if error is not None:
                if getattr(error, "code", "") not in ("BUSY",):
                    self._log_local(f"轮询 GET TEST 失败：{error}", level="WARN")
            elif isinstance(result, TestStatus):
                self.update_test_ui(result)
                if result.state == "RUNNING" and generation == self._test_poll_generation:
                    self.root.after(180, lambda: self._poll_test_async(generation))

        self.submit_task("读取测试状态", lambda: self.controller.calibration_get_test(), done)

    def on_read_test_clicked(self) -> None:
        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("读取测试状态", error)
                return
            self.update_test_ui(result)
            if isinstance(result, TestStatus):
                self.set_status_message(
                    f"GET TEST：state={result.state} action={result.test_action} "
                    f"enc=({result.enc_fl},{result.enc_fr},{result.enc_rl},{result.enc_rr}) "
                    f"distance={result.distance_mm}mm heading={result.heading_delta_mdeg}mdeg fault={result.fault}"
                )

        self.submit_task("读取测试状态", lambda: self.controller.calibration_get_test(), done)

    def on_stop_test_clicked(self) -> None:
        self._test_poll_generation += 1

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("停止标定测试", error)
                return
            self.set_status_message("CALIBRATE STOP 已发送")

        self.submit_task("停止标定测试", lambda: self.controller.calibration_stop_test(), done)

    # Wizard helpers
    def _wizard_collect_calibration(self) -> Calibration:
        data = self.calibration_wizard.to_dict()
        for path, var in self.wizard_vars.items():
            raw = var.get().strip()
            parts = path.split(".")
            target = data
            for part in parts[:-1]:
                target = target[part]
            key = parts[-1]
            if path in ("ground", "load", "date", "firmware_sha256"):
                target[key] = raw
            else:
                try:
                    target[key] = int(raw, 10)
                except ValueError:
                    raise CalibrationValidationError(
                        "TYPE", path, f"必须为整数，收到 {raw!r}"
                    )
        cal = Calibration.from_dict(data)
        self.calibration_wizard.data = json.loads(json.dumps(cal.to_dict()))
        return cal

    def _wizard_refresh_vars(self) -> None:
        data = self.calibration_wizard.to_dict()
        for path, var in self.wizard_vars.items():
            value: Any = data
            for part in path.split("."):
                value = value[part]
            var.set(str(value))

    def wizard_apply_parameters(self) -> None:
        try:
            cal = self._wizard_collect_calibration()
        except CalibrationValidationError as exc:
            self.report_error(
                f"向导标定参数校验失败 [{exc.code}] {exc.path}: {exc.message}",
                code=exc.code,
                exc=exc,
            )
            return
        self._wizard_refresh_vars()
        self.cal_path_var.set(self.controller.calibration_path or "")

        def done_extra(res: CalibrationUploadResult) -> None:
            self.set_status_message(
                "向导参数已写入板卡并通过 GET 读回；verified_mask 已清零，请执行台架与直行/转角试验"
            )
            self._log_local(
                "向导参数写入完成；请逐轮 RAW/WHEEL、直行与转角试验并输入实测更新建议值，"
                "完成后直接点击“完成向导”自动写回最终参数、GET 逐节校验、CHECK 并保存 JSON/Flash"
            )

        self._upload_calibration_task(cal, save_flash=False, run_check=False, done_extra=done_extra)

    def wizard_test_raw_wheel(self) -> None:
        wheel = WHEEL_NAMES.index(self.test_wheel_var.get()) if self.test_wheel_var.get() in WHEEL_NAMES else 0
        self.start_calibration_test("RAW", [wheel, 200, 500])

    def wizard_test_straight(self) -> None:
        self.start_calibration_test("STRAIGHT_DISTANCE", [500, 100])

    def wizard_test_turn(self) -> None:
        self.start_calibration_test("TURN_ANGLE", [90000, 20000])

    def _wizard_measurement_lines(self) -> list[str]:
        lines: list[str] = []
        for index, record in enumerate(
            getattr(self.calibration_wizard, "measurement_records", []), start=1
        ):
            kind = record.get("kind")
            if kind == "straight_distance":
                old = record.get("old_counts_per_m", {})
                new = record.get("new_counts_per_m", {})
                lines.append(
                    f"首次向导测量记录#{index} STRAIGHT_DISTANCE "
                    f"estimated_mm={record.get('estimated_mm')} "
                    f"measured_mm={record.get('measured_mm')} "
                    f"counts_per_m {old} -> {new}"
                )
            elif kind == "turn_angle":
                lines.append(
                    f"首次向导测量记录#{index} TURN_ANGLE "
                    f"estimated_mdeg={record.get('estimated_mdeg')} "
                    f"measured_mdeg={record.get('measured_mdeg')} "
                    f"turn_scale {record.get('old_scale_permille')} -> "
                    f"{record.get('new_scale_permille')}"
                )
        return lines

    def wizard_apply_distance_measurement(self) -> None:
        test = self.controller.last_test
        if test.distance_mm <= 0:
            self.report_error("尚无有效直行估计距离，请先执行 STRAIGHT/STRAIGHT_DISTANCE 试验", code="RANGE")
            return
        try:
            measured = int(self.wizard_measured_distance_var.get().strip())
        except ValueError:
            self.report_error("实测直行距离必须为整数 mm", code="TYPE")
            return
        if measured <= 0:
            self.report_error("实测直行距离必须为正数 mm", code="RANGE")
            return
        try:
            suggested = self.calibration_wizard.apply_distance_suggestion(
                test.distance_mm, measured
            )
        except ValueError as exc:
            self.report_error(f"更新 counts_per_m 失败：{exc}", code="RANGE")
            return
        self._wizard_refresh_vars()
        message = (
            f"按估计 {test.distance_mm} mm / 实测 {measured} mm 更新 counts_per_m 为 {suggested}"
        )
        self._log_local(message)
        self.set_status_message(message + "；完成向导时会自动 SET_* 写回板卡并校验")

    def wizard_apply_turn_measurement(self) -> None:
        test = self.controller.last_test
        if test.heading_delta_mdeg == 0:
            self.report_error("尚无有效转角估计，请先执行 TURN/TURN_ANGLE 试验", code="RANGE")
            return
        try:
            measured = int(self.wizard_measured_angle_var.get().strip())
        except ValueError:
            self.report_error("实测转角必须为整数 mdeg", code="TYPE")
            return
        if measured == 0:
            self.report_error("实测转角不能为 0", code="RANGE")
            return
        try:
            suggested = self.calibration_wizard.apply_turn_suggestion(
                test.heading_delta_mdeg, measured
            )
        except ValueError as exc:
            self.report_error(f"更新 turn_scale 失败：{exc}", code="RANGE")
            return
        self._wizard_refresh_vars()
        message = (
            f"按估计 {test.heading_delta_mdeg} mdeg / 实测 {measured} mdeg 更新 turn_scale 为 {suggested}"
        )
        self._log_local(message)
        self.set_status_message(message + "；完成向导时会自动 SET_* 写回板卡并校验")

    def wizard_finish(self) -> None:
        try:
            cal = self._wizard_collect_calibration()
        except CalibrationValidationError as exc:
            self.report_error(
                f"向导标定参数校验失败 [{exc.code}] {exc.path}: {exc.message}",
                code=exc.code,
                exc=exc,
            )
            return
        self._wizard_refresh_vars()
        path = self.ask_save_calibration_path()
        if not path:
            return
        measurement_lines = self._wizard_measurement_lines()

        def task() -> dict[str, Any]:
            # Write final corrected parameters (SET_* without RESET so the last
            # bench test record survives), GET-verify every section, CHECK,
            # then SAVE to Flash.  When nothing changed on the board, SET_* is
            # skipped so existing verified_mask/test evidence is preserved.
            upload = self.controller.upload_calibration(
                cal,
                save_flash=True,
                run_check=True,
                reset=False,
                sync_only_changed=True,
            )
            saved = None
            if (
                upload.success
                and upload.checked
                and upload.calibrated == 1
                and upload.flash_saved
            ):
                # Save local JSON only after RAM and Flash both match the
                # verified final parameters.
                saved = self.controller.save_calibration_file(path, cal)
            return {"upload": upload, "saved": saved}

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                for line in measurement_lines:
                    self._log_local(line)
                self._handle_task_error("完成向导写回/CHECK/Flash/JSON", error)
                return
            upload: CalibrationUploadResult = result["upload"]
            for line in measurement_lines:
                self._log_local(line)
            self.update_calibration_ui(self.controller.calibration_status)
            self._update_mismatch_text(upload)
            self._update_flash_diag_note()
            if upload.error:
                self.report_error(
                    f"向导最终参数写回/读回未通过 [{upload.error}] {upload.message}",
                    code=upload.error,
                )
                return
            if not upload.checked or upload.calibrated != 1:
                self.report_error(
                    f"向导 CHECK 未通过：checked={upload.checked} "
                    f"complete={upload.complete} calibrated={upload.calibrated}",
                    code="CHECK_FAILED",
                )
                return
            if upload.flash_error:
                self.report_error(
                    f"向导 Flash 保存失败 [{upload.flash_error}]",
                    code=upload.flash_error,
                )
                return
            if not upload.flash_saved or result["saved"] is None:
                self.report_error("向导 Flash/JSON 保存未完成", code="FLASH_SAVE_FAILED")
                return
            saved = result["saved"]
            self.cal_path_var.set(saved.path)
            mask = int(upload.verified_mask)
            note = (
                "向导完成：最终参数已 SET_* 写回并 GET 逐节校验，"
                f"JSON/RAM/Flash 一致 calibrated=1 verified_mask=0x{mask:X} "
                f"flash_saved=True generation={upload.flash_generation} json={saved.path}"
            )
            if mask != 0x0F:
                note += "（参数写回按固件合同清除 verified_mask，首次向导测量记录保留在日志）"
                self._log_local(
                    f"向导参数写回后 verified_mask=0x{mask:X} 已按固件合同清零；"
                    "首次向导测量记录与最近一次台架测试记录保留",
                    level="WARN",
                )
            self.set_status_message(note)
            self._log_local(note)
            self.update_diagnostics()

        self.submit_task("完成向导 写回/GET校验/CHECK/Flash/JSON", task, done)

    # ------------------------------------------------------------------
    # Diagnostics / logs
    # ------------------------------------------------------------------
    def update_diagnostics(self) -> None:
        if not hasattr(self, "diag_vars"):
            return
        ctl = self.controller
        diag = ctl.get_diagnostics()
        st = diag.get("status") or {}
        cal = diag.get("calibration") or {}
        test = diag.get("last_test") or {}
        serial = diag.get("serial") or {}
        result = diag.get("last_result") or {}
        summary = result.get("summary") if result else None
        samples = result.get("samples") if result else []
        self.diag_vars["conn"].set(
            f"端口={diag.get('port') or '-'} connected={diag.get('connected')} bound={diag.get('bound')} "
            f"token={diag.get('session_token')} occupied={diag.get('occupied_token') or '-'} "
            f"断开原因={diag.get('disconnect_reason') or '-'}"
        )
        self.diag_vars["status"].set(
            f"state={st.get('state', '-')} route_id={st.get('route_id', '-')} run_id={st.get('run_id', '-')} "
            f"point_index={st.get('point_index', '-')} countdown_ms={st.get('countdown_ms', '-')} "
            f"fault={st.get('fault', '-')} calibrated={st.get('calibrated', '-')}"
        )
        wheel_snapshot = cal.get("wheels") or {}
        wheel_outputs = " ".join(
            f"{name.upper()}:cpm={wheel_snapshot.get(name, {}).get('counts_per_m', '-')},"
            f"pwm_start={wheel_snapshot.get(name, {}).get('pwm_start', '-')}"
            for name in ("fl", "fr", "rl", "rr")
        )
        self.diag_vars["wheels"].set(
            f"轮计数 FL/FR/RL/RR={test.get('enc_fl', 0)}/{test.get('enc_fr', 0)}/{test.get('enc_rl', 0)}/{test.get('enc_rr', 0)}；"
            f"输出/限幅 pwm_max={cal.get('pwm_max', '-')} max_speed={cal.get('max_speed_mm_s', '-')} "
            f"{wheel_outputs}；"
            f"test_state={test.get('state', 'IDLE')} action={test.get('test_action', 'NONE')} "
            f"elapsed={test.get('elapsed_ms', 0)}ms distance={test.get('distance_mm', 0)}mm "
            f"heading_delta={test.get('heading_delta_mdeg', 0)}mdeg；"
            f"控制 max_control_interval_us={summary.get('max_control_interval_us') if summary else '待结果'}"
        )
        flash_diag = diag.get("flash_diag") or {}
        if flash_diag:
            self.diag_vars["flash"].set(
                f"schema={flash_diag.get('schema')} length={flash_diag.get('length')} "
                f"generation={flash_diag.get('generation')} slot={flash_diag.get('slot')} "
                f"crc32={flash_diag.get('crc32')} "
                f"slot0_valid={flash_diag.get('slot0_valid')} "
                f"slot1_valid={flash_diag.get('slot1_valid')} "
                f"cal_ver={flash_diag.get('cal_ver')} complete={flash_diag.get('complete')} "
                f"calibrated={flash_diag.get('calibrated')} "
                f"verified_mask=0x{int(flash_diag.get('verified_mask', 0)):X} "
                f"fault={flash_diag.get('fault')}"
            )
        else:
            self.diag_vars["flash"].set(
                "尚无 DIAG 快照；点击“刷新连接/状态/标定/测试”或“读取Flash诊断(DIAG)”。"
            )
        self.diag_vars["serial"].set(
            " ".join(f"{k}={v}" for k, v in sorted(serial.items()))
        )
        sample_notes = []
        for s in samples[:8]:
            sample_notes.append(
                f"#{s.get('point_index')} t={s.get('timestamp_ms')}ms "
                f"gas={s.get('gas_adc')}/{s.get('gas_permille')}({s.get('gas_quality')}) "
                f"pm={s.get('pm_adc')}/{s.get('pm_course_milli')}({s.get('pm_quality')})"
            )
        self.diag_vars["sampling"].set(
            f"采样数={len(samples)} 截断={'是' if summary and summary.get('records_truncated') else '否'} "
            f"公式=MQ2_ADC_RATIO_V1/PM25_COURSE_V1 标定状态=course_uncalibrated | "
            + (" ; ".join(sample_notes) if sample_notes else "尚无采样记录")
        )
        events = diag.get("events") or []
        self.diag_vars["events"].set(
            " ; ".join("|".join(str(x) for x in ev[:12]) for ev in events[-5:])
            if events
            else "尚无 EVENT 帧"
        )
        logs = diag.get("recent_logs") or []
        try:
            self.diag_log_text.configure(state="normal")
            self.diag_log_text.delete("1.0", "end")
            self.diag_log_text.insert("end", "\n".join(logs))
            self.diag_log_text.configure(state="disabled")
        except Exception:
            pass
        # Keep result summary calibration data in diagnostic vars.
        if not summary:
            pass

    def _append_log_line(self, line: str) -> None:
        if not hasattr(self, "log_text"):
            return
        self._log_lines.append(line)
        if len(self._log_lines) > 2000:
            self._log_lines = self._log_lines[-1000:]
        try:
            self.log_text.configure(state="normal")
            self.log_text.insert("end", line + "\n")
            self.log_text.see("end")
            self.log_text.configure(state="disabled")
        except Exception:
            pass

    def _log_local(self, message: str, level: str = "INFO") -> None:
        self.controller._log(level, message)

    def set_status_message(self, message: str) -> None:
        self.last_status_message = message
        self.last_error = None
        try:
            self.status_message_var.set(message)
            self.status_message_label.configure(style="Ok.TLabel")
        except Exception:
            pass

    def report_error(
        self, message: str, *, code: Optional[str] = None, exc: Optional[BaseException] = None
    ) -> None:
        self.last_error = f"{code}: {message}" if code else message
        try:
            self.status_message_var.set(f"错误：{self.last_error}")
            self.status_message_label.configure(style="Error.TLabel")
        except Exception:
            pass
        self._log_local(self.last_error, level="ERROR")
        self.update_diagnostics()

    def _handle_task_error(self, stage: str, error: BaseException) -> None:
        if isinstance(error, ControllerError):
            self.report_error(
                f"[{error.stage or stage}] {error.code}: {error.message}",
                code=error.code,
                exc=error,
            )
        else:
            self.report_error(f"[{stage}] {type(error).__name__}: {error}", exc=error)

    def clear_log_display(self) -> None:
        self._log_lines.clear()
        try:
            self.log_text.configure(state="normal")
            self.log_text.delete("1.0", "end")
            self.log_text.configure(state="disabled")
        except Exception:
            pass

    def on_save_log_clicked(self) -> None:
        path = self.ask_save_log_path()
        if path:
            self.save_log_to_path(path)

    def save_log_to_path(self, path: Union[str, Path]) -> bool:
        try:
            text = self.controller.export_log_text()
            diag = self.controller.get_diagnostics()
            text += "\n--- diagnostics snapshot ---\n"
            text += json.dumps(diag, ensure_ascii=False, indent=2) + "\n"
            Path(path).write_text(text, encoding="utf-8")
        except Exception as exc:  # noqa: BLE001
            self.report_error(f"保存日志失败：{exc}", code="LOG_SAVE_FAILED", exc=exc)
            return False
        self.set_status_message(f"日志已保存：{path}")
        return True

    def on_refresh_diagnostics_clicked(self) -> None:
        def task() -> dict[str, Any]:
            out: dict[str, Any] = {}
            if self.controller.connected:
                try:
                    out["status"] = self.controller.refresh_status()
                except ControllerError as exc:
                    out["status_error"] = exc.code
                if self.controller.bound:
                    try:
                        out["cal"] = self.controller.read_calibration_status()
                    except ControllerError as exc:
                        out["cal_error"] = exc.code
                    try:
                        out["test"] = self.controller.calibration_get_test()
                    except ControllerError as exc:
                        out["test_error"] = exc.code
                    try:
                        out["snapshot"] = self.controller.refresh_calibration_snapshot()
                    except ControllerError as exc:
                        out["snapshot_error"] = exc.code
            return out

        def done(result: Any, error: Optional[BaseException]) -> None:
            if error is not None:
                self._handle_task_error("刷新诊断", error)
                return
            self.update_status_bar()
            self.update_calibration_ui(self.controller.calibration_status)
            self.update_test_ui(self.controller.last_test)
            self.update_diagnostics()
            self.set_status_message("诊断信息已刷新")

        self.submit_task("刷新诊断", task, done)

    # ------------------------------------------------------------------
    # Busy state / mock clock / polling / lifecycle
    # ------------------------------------------------------------------
    @staticmethod
    def _set_button_enabled(btn: Any, enabled: bool) -> None:
        if btn is None:
            return
        try:
            if enabled:
                btn.state(["!disabled"])
            else:
                btn.state(["disabled"])
        except Exception:
            pass

    def _update_busy_ui(self) -> None:
        self._update_action_states()

    def _update_action_states(self) -> None:
        if not hasattr(self, "btn_save_execute"):
            return
        busy = self._busy_count > 0
        ctl = self.controller
        calibrated = int(ctl.calibration_status.calibrated or 0) == 1
        status = ctl.status
        state = status.state if status is not None else None
        standby = state in (None, "idle", "ready")
        connected_bound = bool(ctl.connected and ctl.bound)
        # Save-to-Flash and SAVE action require standby parking + calibrated=1.
        can_save_flash = (
            (not busy)
            and connected_bound
            and calibrated
            and standby
            and (ctl.calibration_status.fault == "NONE")
        )
        # Save-and-execute is disabled while a mission is active; when the
        # connected board reports calibrated=0, EXECUTE is blocked in UI too.
        can_execute = not busy and not (
            connected_bound and (not calibrated or state in ("countdown", "running"))
        )
        self._set_button_enabled(self.btn_save_execute, can_execute)
        self._set_button_enabled(self.btn_save_flash, can_save_flash)
        for btn_name in (
            "btn_upload_cal", "btn_start_test", "btn_read_result", "btn_stop",
            "btn_load_flash",
        ):
            self._set_button_enabled(getattr(self, btn_name, None), not busy)
        if hasattr(self, "busy_var"):
            self.busy_var.set(
                f"后台任务 {self._busy_count} 项运行中；UI 保持响应" if busy else ""
            )

    def _mock_clock_tick(self) -> None:
        if self._closing:
            return
        now = time.monotonic()
        delta_ms = int((now - self._last_mock_advance_ms) * 1000)
        if delta_ms > 0:
            self._last_mock_advance_ms = now
            delta_ms = min(delta_ms, 250)
            try:
                if self.mock_mcu is not None:
                    self.mock_mcu.advance(delta_ms)
            except Exception:
                pass
        try:
            self.root.after(25, self._mock_clock_tick)
        except Exception:
            pass

    def _status_poll_tick(self) -> None:
        if self._closing:
            return
        now = time.monotonic()
        if (
            self.controller.connected
            and self._busy_count == 0
            and now - self._last_status_poll_ms >= 1.0
        ):
            self._last_status_poll_ms = now
            ctl = self.controller

            def task() -> Any:
                if not ctl.connected:
                    return None
                if ctl.bound:
                    return ctl.refresh_status()
                return None

            def done(result: Any, error: Optional[BaseException]) -> None:
                if error is not None:
                    self._log_local(f"状态轮询失败：{error}", level="WARN")
                else:
                    self.update_status_bar()
                    self.update_diagnostics()

            self.submit_task("状态轮询", task, done)
        try:
            self.root.after(1000, self._status_poll_tick)
        except Exception:
            pass

    def wait_idle(self, timeout: float = 5.0) -> bool:
        """Pump Tk events until background tasks and UI queue are drained."""
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                self.root.update()
            except Exception:
                break
            if self._busy_count == 0 and self._ui_queue.empty() and self._task_queue.empty():
                # One more pump to flush pending after-callbacks.
                try:
                    self.root.update()
                except Exception:
                    pass
                if self._busy_count == 0 and self._ui_queue.empty():
                    return True
            time.sleep(0.01)
        return self._busy_count == 0 and self._ui_queue.empty()

    def on_close(self) -> None:
        if getattr(self, "_closed", False):
            return
        self._closing = True
        self._closed = True
        self._test_poll_generation += 1
        try:
            for job in self.root.tk.call("after", "info"):
                try:
                    self.root.after_cancel(job)
                except Exception:
                    pass
        except Exception:
            pass
        try:
            self.controller.disconnect(silent=True)
        except Exception:
            pass
        try:
            self._task_queue.put(None)
        except Exception:
            pass
        worker = getattr(self, "_worker_thread", None)
        if worker is not None and worker.is_alive() and worker is not threading.current_thread():
            try:
                worker.join(timeout=1.5)
            except Exception:
                pass
        # Dispose all Tk variables on the main thread before the root is gone.
        self._dispose_tk_variables()
        try:
            if self._owns_root:
                self.root.destroy()
        except Exception:
            pass
