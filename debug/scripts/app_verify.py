import os, sys, time
os.chdir("/home/jetson")                     # 故意用“错误”的当前目录
APP = "/home/jetson/Rosmaster-App/rosmaster"
sys.path.insert(0, APP)
import tkinter as tk
from app_sim import RobotControlApp

root = tk.Tk()
app = RobotControlApp(root)
app.speed = 20
app.last_time = 1
print("CWD=" + os.getcwd(), flush=True)
app.execute_command_with_duration(["python3", "rosmaster_test.py", "1", "20"])
for _ in range(40):
    root.update(); time.sleep(0.1)
app.execute_command(["python3", "rosmaster_test.py", "7", "20"])
for _ in range(15):
    root.update(); time.sleep(0.1)
root.destroy()
print("PROBE DONE", flush=True)