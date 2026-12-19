"""M3.6: "Save Unity scenes, then stop" with a scene that has a name - saved without a question, then stopped."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "unity"))
import m1_e2e_helpers as h  # noqa: E402
from multivy_editor import EditorBridge  # noqa: E402
from pywinauto import Desktop  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

scene = os.path.join(PROJECT, "Assets", "Probe.unity")
if not os.path.exists(scene):
    # An empty scene: Unity fills in the rest on its first save.
    with open(scene, "w", encoding="utf-8", newline="\n") as f:
        f.write("%YAML 1.1\n%TAG !u! tag:unity3d.com,2011:\n")
before = os.path.getmtime(scene)

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Save")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
time.sleep(3)   # "Open Unity and VS Code in it now" shows for a Unity project, ticked
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Save", 15, "instance page")
h.wait(editor, 240, "editor")
bridge = EditorBridge(48810)
h.wait(lambda: (lambda s: s and not s.get("stalledFor") and not s.get("compiling") and not s.get("updating"))(bridge.try_send("status")),
       240, "idle editor")
opened = bridge.send("open", timeout=60, path="Assets/Probe.unity")
h.log(f"opened: {opened}")
bridge.close()
time.sleep(2)

stop = win.child_window(auto_id="StopButton").wrapper_object()
stop.expand()
time.sleep(0.8)
[i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
 if i.element_info.name.startswith("Save Unity scenes")][0].invoke()
t0 = time.time()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
h.log(f"stopped after {time.time() - t0:.1f}s; the scene file written again: {os.path.getmtime(scene) > before}")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "saved" in line or "save" in line or "stopp" in line:
        print("   ", line[14:160])
h.kill_multivy()
