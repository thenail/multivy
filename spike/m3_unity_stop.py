"""M3: what the Unity Editor does with Stop (WM_CLOSE). Starts it in an instance, waits until it's idle, stops, and
lists the instance's windows while it closes."""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "unity"))
import m1_e2e_helpers as h  # noqa: E402
from multivy_editor import EditorBridge  # noqa: E402
from m3_helpers import *  # noqa: E402,F403


def instance_windows():
    state = None
    pids = {p for p, c in processes("Unity.exe") if "MultivyProbe" in c and "-batchmode" not in c}
    return [(title(w)[:60], w) for w in top_windows(pids, min_width=0)]


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Probe")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Probe", 5, "instance page")

win.child_window(title="Unity", control_type="Button", found_index=0).invoke()
time.sleep(1)
win.child_window(title="MultivyProbe", control_type="MenuItem").invoke()
h.wait(editor, 240, "editor")
bridge = EditorBridge(48810)


def idle():
    s = bridge.try_send("status")
    return s if s and not s.get("stalledFor") and not s.get("compiling") and not s.get("updating") else None


s = h.wait(idle, 240, "idle editor")
h.log(f"idle: {json.dumps(s)[:300]}")
bridge.close()
time.sleep(5)
h.log(f"windows: {instance_windows()}")
shot(main, "7-unity-before-stop.png")

win.child_window(auto_id="StopButton").invoke()
for t in range(14):
    time.sleep(5)
    status = h.text_of(win, "InstanceStatus")
    h.log(f"{(t + 1) * 5:3d}s: {status}; windows {instance_windows()}")
    if t == 1:
        shot(main, "8-unity-stopping.png")
    if status.startswith("Not running"):
        break
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "instances:" in line or "Unity" in line:
        print("   ", line[14:200])
