"""Process-pipe transport for the real C integration harness."""
from __future__ import annotations

import os
import select
import subprocess
from pathlib import Path
from typing import Optional

from route_editor.serial_client import BaseTransport, TransportError


HARNESS = Path(__file__).resolve().parent / "build_pipe_mcu"


class PipeMcuTransport(BaseTransport):
    """Run pipe_mcu and expose its stdin/stdout as a SerialClient transport."""

    def __init__(self, env: Optional[dict[str, str]] = None, harness: Optional[Path] = None) -> None:
        self.env = dict(env or {})
        self.harness = Path(harness) if harness is not None else HARNESS
        self.process: Optional[subprocess.Popen[bytes]] = None

    def open(self) -> None:
        if self.process is not None:
            return
        env = dict(os.environ)
        env.update(self.env)
        self.process = subprocess.Popen(
            [str(self.harness)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
            env=env,
        )
        if self.process.stdout is not None:
            os.set_blocking(self.process.stdout.fileno(), False)

    def close(self) -> None:
        proc = self.process
        self.process = None
        if proc is None:
            return
        try:
            if proc.stdin is not None:
                proc.stdin.close()
        except Exception:
            pass
        try:
            proc.wait(timeout=1.0)
        except Exception:
            proc.kill()
            try:
                proc.wait(timeout=1.0)
            except Exception:
                pass
        for stream in (proc.stdout, proc.stderr):
            try:
                if stream is not None:
                    stream.close()
            except Exception:
                pass

    @property
    def is_open(self) -> bool:
        return self.process is not None and self.process.poll() is None

    def read(self) -> bytes:
        proc = self.process
        if proc is None or not self.is_open or proc.stdout is None:
            raise TransportError("DISCONNECTED", "MCU harness is not running")
        ready, _, _ = select.select([proc.stdout], [], [], 0.02)
        if not ready:
            return b""
        try:
            data = os.read(proc.stdout.fileno(), 4096)
        except BlockingIOError:
            return b""
        except OSError as exc:
            raise TransportError("DISCONNECTED", f"pipe read failed: {exc}") from exc
        if not data:
            raise TransportError("DISCONNECTED", "MCU harness exited")
        return data

    def write(self, data: bytes) -> None:
        proc = self.process
        if proc is None or not self.is_open or proc.stdin is None:
            raise TransportError("DISCONNECTED", "MCU harness is not running")
        try:
            proc.stdin.write(data)
            proc.stdin.flush()
        except OSError as exc:
            raise TransportError("DISCONNECTED", f"pipe write failed: {exc}") from exc

    def stderr_text(self) -> str:
        proc = self.process
        if proc is None or proc.stderr is None:
            return ""
        try:
            os.set_blocking(proc.stderr.fileno(), False)
            return proc.stderr.read().decode("utf-8", "replace")
        except Exception:
            return ""
