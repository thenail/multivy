"""M1: an instance outlives its host. Start VS Code in an instance, kill Multivy outright, start it again:
the instance must still show as running, and Stop must still reach VS Code."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402

h.fresh_start()
win = h.main_window()
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Survivor")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Survivor", 5, "instance page")
win.child_window(title="Visual Studio Code", control_type="Button").invoke()
h.wait(lambda: "Running" in h.text_of(win, "InstanceStatus"), 30, "running")
time.sleep(5)
h.log(f"before: {h.text_of(win, 'InstanceStatus')!r}")

h.kill_multivy()
h.log("Multivy killed outright (host and UI)")
time.sleep(2)
code = subprocess.run(["powershell", "-NoProfile", "-Command",
                       "(Get-CimInstance Win32_Process -Filter \"Name='Code.exe'\" | Where-Object { $_.CommandLine -match 'mvdata' } | Measure-Object).Count"],
                      capture_output=True, text=True).stdout.strip()
h.log(f"VS Code processes still running: {code}")

h.start()
win = h.main_window()
h.wait(lambda: h.text_of(win, "InstanceName") == "Survivor", 10, "instance page after restart")
status = h.wait(lambda: "Running" in h.text_of(win, "InstanceStatus") and h.text_of(win, "InstanceStatus"), 5, "running after restart")
h.log(f"after restart: {status!r}")
win.child_window(auto_id="StopButton").invoke()
status = h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running") and h.text_of(win, "InstanceStatus"), 20, "stopped")
h.log(f"after Stop: {status!r}")
h.kill_multivy()
