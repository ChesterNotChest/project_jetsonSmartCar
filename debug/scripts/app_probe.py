import os, sys, time, subprocess, threading
os.chdir("/home/jetson/Rosmaster-App/rosmaster")
sys.path.insert(0, "/home/jetson/Rosmaster-App/rosmaster")

captured = []

class LoggingPopen(subprocess.Popen):
    def __init__(self, args, **kw):
        kw.setdefault("stdout", subprocess.PIPE)
        kw.setdefault("stderr", subprocess.STDOUT)
        super().__init__(args, **kw)
        threading.Thread(target=self._reader, daemon=True).start()
    def _reader(self):
        try:
            for line in iter(self.stdout.readline, b""):
                t = line.decode("utf-8", "replace").rstrip()
                if t:
                    captured.append(t)
        except Exception as e:
            captured.append(f"<reader error {e}>")

subprocess.Popen = LoggingPopen

import tkinter as tk
from app_sim import RobotControlApp

print("PATH=" + os.environ.get("PATH", "")[:120], flush=True)
root = tk.Tk()
app = RobotControlApp(root)
app.speed = 20
app.last_time = 1
print("APP READY", flush=True)

app.execute_command_with_duration(["python3", "rosmaster_test.py", "1", "20"])
for _ in range(30):
    root.update(); time.sleep(0.1)

print("--- child exit code: %r ---" % (app.current_process.poll() if app.current_process else "no proc"), flush=True)
print("--- captured lines: %d ---" % len(captured), flush=True)
for l in captured:
    print("  | " + l, flush=True)

app.execute_command(["python3", "rosmaster_test.py", "7", "20"])
for _ in range(20):
    root.update(); time.sleep(0.1)
print("--- after stop, captured: %d ---" % len(captured), flush=True)
for l in captured:
    print("  | " + l, flush=True)
root.destroy()
print("DONE", flush=True)