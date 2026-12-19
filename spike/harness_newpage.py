"""Under harness.py: the New instance page reached a second time, after an instance exists - what UI Automation sees."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("First")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "First", 15, "instance page")
item = win.child_window(title="New instance", control_type="ListItem")
for attempt in range(3):
    try:
        item.select()
        h.log(f"select {attempt}: ok")
        break
    except Exception as e:
        h.log(f"select {attempt}: {e!r}")
        time.sleep(0.5)
time.sleep(2)
ids = sorted({c.element_info.automation_id for c in win.wrapper_object().descendants() if c.element_info.automation_id})
h.log(f"automation ids now: {ids}")
nav = [(c.element_info.name, c.is_selected() if hasattr(c, 'is_selected') else None)
       for c in win.wrapper_object().descendants(control_type="ListItem")]
h.log(f"nav items: {nav}")
shot(main, "newpage-again.png")
h.kill_multivy()
