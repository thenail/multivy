"""M3: the New instance page with a Unity project. Hub's list fills the folder and the name; for a Unity project,
"Open Unity and VS Code in it now" starts both in the new instance."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from pywinauto import Desktop  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")

# Hub's list: picking one fills the folder and the name (not created: it is one of the user's own projects).
win.child_window(auto_id="UnityProjectButton").invoke()
items = h.wait(lambda: [i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
                        if i.element_info.name != "System"], 5, "Hub's projects")
h.log(f"Hub's projects: {[i.element_info.name for i in items][:6]} ...")
items[0].invoke()
time.sleep(0.5)
h.log(f"picked {items[0].element_info.name!r}: name {h.text_of(win, 'NewName')!r}, folder {h.text_of(win, 'NewFolder')!r}, "
      f"open-now shown {win.child_window(auto_id='OpenNowCheck').exists() and win.child_window(auto_id='OpenNowCheck').is_visible()}")

# The probe project instead, opened at once.
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
time.sleep(0.3)
h.log(f"name kept as guessed until changed: {h.text_of(win, 'NewName')!r}")
win.child_window(auto_id="NewName").set_edit_text("Opened at once")
check = win.child_window(auto_id="OpenNowCheck")
h.log(f"probe folder: open-now shown {check.is_visible()}, ticked {check.get_toggle_state() == 1}")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Opened at once", 5, "instance page")
wait_editor()
h.wait(vscode, 60, "VS Code")
time.sleep(3)
h.log(f"started: editor {bool(editor())}, VS Code {bool(vscode())}")
shot(main, "10-opened-at-once.png")
dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
h.log("stopped")
h.kill_multivy()
