"""Command line entry point and launcher for the route editor UI.

Examples::

    python tools/route_editor/route_editor.py --mock
    python tools/route_editor/route_editor.py --list-ports
    python tools/route_editor/route_editor.py --port COM5
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import sys

# Allow running both as a module and directly as a script.
if __package__ in (None, ""):  # pragma: no cover - depends on invocation
    project_root = Path(__file__).resolve().parents[2]
    if str(project_root) not in sys.path:
        sys.path.insert(0, str(project_root))

from tools.route_editor import __version__
from tools.route_editor.app import RouteEditorApp, list_com_ports
from tools.route_editor.mock_mcu import MockMCU


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="AT32F403A route_car Windows route editor (Tkinter + pyserial)"
    )
    parser.add_argument(
        "--mock",
        action="store_true",
        help="使用内置协议模拟下位机启动窗口（不打开任何真实 COM 口）",
    )
    parser.add_argument(
        "--port",
        default=None,
        help="预选 COM 口（仅预填，点击“连接”后才打开）",
    )
    parser.add_argument(
        "--list-ports",
        action="store_true",
        help="扫描并列出 COM 口后退出，不打开端口",
    )
    parser.add_argument(
        "--state-dir",
        default=None,
        help="覆盖本地运行状态目录（last_run.json）",
    )
    parser.add_argument(
        "--route",
        default=None,
        help="启动时加载的路线 JSON 文件",
    )
    parser.add_argument(
        "--calibration",
        default=None,
        help="启动时加载并校验的标定 JSON 文件（不自动上传）",
    )
    parser.add_argument(
        "--no-auto-poll",
        action="store_true",
        help="关闭界面周期性 STATUS 轮询",
    )
    parser.add_argument(
        "--version",
        action="version",
        version=f"route_editor {__version__}",
    )
    return parser


def list_ports_text() -> str:
    ports = list_com_ports()
    if not ports:
        return "未发现 COM 口（如未安装 pyserial，请执行 python -m pip install pyserial）"
    lines = []
    for info in ports:
        desc = f" - {info['description']}" if info.get("description") else ""
        hwid = f" [{info['hwid']}]" if info.get("hwid") else ""
        lines.append(f"{info['device']}{desc}{hwid}")
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    if args.list_ports:
        print(list_ports_text())
        return 0
    if args.state_dir:
        os.environ["ROUTE_EDITOR_STATE_DIR"] = str(Path(args.state_dir).expanduser())
    mock_mcu = MockMCU(auto_load_flash=True, telemetry=True) if args.mock else None
    try:
        app = RouteEditorApp(
            mock_mcu=mock_mcu,
            mock_clock=bool(args.mock),
            auto_connect_mock=bool(args.mock),
            auto_poll=not args.no_auto_poll,
            use_mock=bool(args.mock),
            initial_calibration_path=args.calibration,
        )
    except Exception as exc:  # noqa: BLE001
        print(f"启动窗口失败：{exc}", file=sys.stderr)
        return 1
    if args.port:
        app.refresh_ports()
        values = list(app.port_combo["values"])
        selected = None
        for value in values:
            if value.split(" - ", 1)[0].strip().upper() == args.port.upper():
                selected = value
                break
        if selected is None:
            selected = args.port.upper()
            values.insert(0, selected)
            app.port_combo["values"] = values
        app.port_var.set(selected)
    if args.route:
        app.load_route_from_path(args.route)
    try:
        app.root.mainloop()
    except KeyboardInterrupt:
        app.on_close()
    finally:
        if not app._closing:
            app.on_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
