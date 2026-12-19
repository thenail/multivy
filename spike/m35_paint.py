"""M3.5: Paint (a packaged app) started in an instance - its processes, their jobs and windows, over time."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403
import m35_e2e as m  # noqa: E402  (its helpers; it runs only under __main__)

# Windows starts a packaged app on the user's desktop whichever desktop asks (R7): this one can't run on the harness's.
sys.exit("m35_paint: a packaged app would open on the user's desktop - not run on the harness's (R7)")

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("P")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "P", 5, "instance page")
m.add_store_app(win, main, "Paint", "Paint")
m.start_pin(win, "Paint")
for t in range(8):
    time.sleep(0.5)
    procs = processes("mspaint.exe")
    wins = m.windows_of_class("MSPaintApp")
    h.log(f"processes {[(p, m.in_job(p)) for p, _ in procs]}; windows {[(hex(w), m.pid_of(w), tool(w)) for w in wins]}")
out = subprocess.run(["powershell", "-NoProfile", "-Command",
                      "Get-CimInstance Win32_Process -Filter \"Name='mspaint.exe'\" | ForEach-Object { \"$($_.ProcessId) parent $($_.ParentProcessId) $($_.CommandLine)\" }"],
                     capture_output=True, text=True).stdout
print(out)
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "Paint" in line or "MSPaint" in line:
        print("   ", line[14:200])
h.kill_multivy()
