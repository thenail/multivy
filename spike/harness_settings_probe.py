"""Under harness.py: what the Settings page shows UI Automation."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
h.select_nav(win, "Settings")
time.sleep(2)
ids = sorted({(c.element_info.automation_id, c.element_info.control_type) for c in win.wrapper_object().descendants() if c.element_info.automation_id})
h.log(f"ids: {ids}")
shot(win.wrapper_object().handle, "settings-probe.png")
h.kill_multivy()
