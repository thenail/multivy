"""M3 end to end, through UI Automation: the launch rules.

    python m3_e2e.py [--no-unity]

An instance for a Unity project (spike 9's MultivyProbe): its taskbar shows Unity, not Unity Hub. The folder view
opens in the instance; the Unity pin's menu lists the instance's project first; the editor starts in the instance with
the instance's bridge ports and answers on them; VS Code's new profile gets the user's settings. Stop, then Start
reopens all three. Last, a single-instance app already running outside: its start in the instance is reported.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "unity"))
import m1_e2e_helpers as h  # noqa: E402
import driver  # noqa: E402
from multivy_editor import EditorBridge  # noqa: E402
from pywinauto import Desktop  # noqa: E402

from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Probe")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Probe", 5, "instance page")
pins = json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"][0]["taskbar"]
h.log(f"taskbar: {[(p['name'], p.get('appId', '')) for p in pins]}")

# The folder view, in the instance.
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv = h.wait(folder_view, 15, "folder view")[0]
time.sleep(1.5)
h.log(f"folder view {fv:#x} '{title(fv)}': tool window {tool(fv)}, frame {frame(fv)}, main {window_rect(main)}")
shot(main, "1-folder-view.png")

# The Unity pin: a menu, the instance's project first.
win.child_window(title="Unity", control_type="Button", found_index=0).invoke()
time.sleep(1)
items = [i.element_info.name for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")]
if not items:
    items = [i.element_info.name for i in win.wrapper_object().descendants(control_type="MenuItem")]
h.log(f"Unity menu: {items}")
shot(main, "2-unity-menu.png")

if UNITY:
    menu_item = win.child_window(title=items[0], control_type="MenuItem")
    menu_item.invoke()
    ed = wait_editor()
    cmd = [c for p, c in processes("Unity.exe") if "MultivyProbe" in c and "-batchmode" not in c][0]
    h.log(f"editor {ed:#x} '{title(ed)}', tool window {tool(ed)}")
    h.log(f"  command line: {cmd[cmd.find('-projectPath'):]}")
    bridge = EditorBridge(48810)
    status = h.wait(lambda: bridge.try_send("status"), 240, "editor bridge on 47810")
    h.log(f"  bridge on 47810: {json.dumps(status)[:200]}")
    bridge.close()
    time.sleep(2)
    shot(main, "3-unity.png")
else:
    user32.keybd_event(0x1B, 0, 0, 0)
    user32.keybd_event(0x1B, 0, 2, 0)

# VS Code: its new profile starts with the user's settings.
win.child_window(title="Visual Studio Code", control_type="Button", found_index=0).invoke()
vs = h.wait(vscode, 40, "VS Code")[0]
user_dir = os.path.join(h.DATA, "instances", "i1", "vscode", "User")
h.log(f"VS Code {vs:#x}; profile has: {sorted(os.listdir(user_dir)) if os.path.isdir(user_dir) else 'nothing'}")
time.sleep(3)
reopen = json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"][0]["reopen"]
h.log(f"reopen list: {[(r['pin'], os.path.basename(r.get('target', ''))) for r in reopen]}")

# Stop, then Start reopens them.
dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
reopen = json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"][0]["reopen"]
h.log(f"stopped; reopen list: {[(r['pin'], os.path.basename(r.get('target', ''))) for r in reopen]}")
start = win.child_window(auto_id="StartButton")
h.log(f"Start enabled: {start.is_enabled()}; hint: {h.text_of(win, 'ViewHint')!r}")
shot(main, "4-stopped.png")
start.invoke()
h.wait(folder_view, 30, "folder view again")
h.wait(vscode, 40, "VS Code again")
if UNITY:
    wait_editor()
time.sleep(3)
h.log(f"started again: folder view {bool(folder_view())}, VS Code {bool(vscode())}, editor {bool(editor()) if UNITY else '-'}")
shot(main, "5-reopened.png")
dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 90, "stopped again")
h.log("stopped again")

# A single-instance app already running outside the instance.
import m3_handoff  # noqa: E402
m3_handoff.run(win, main).kill()
time.sleep(2)
reopen = json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"][0]["reopen"]
h.log(f"after the hand-off, Start would still reopen: {[(r['pin'], os.path.basename(r.get('target', ''))) for r in reopen]}")

h.kill_multivy()
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "instances:" in line:
        print("   ", line[14:])
h.log("done")
