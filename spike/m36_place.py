"""M3.6: a reopened folder view's frame from the moment it appears, to see what moves it after it is put back."""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403
import m36_e2e_helpers as m  # noqa: E402

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Place")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Place", 5, "instance page")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv = h.wait(folder_view, 15, "folder view")[0]
time.sleep(1.5)
area = frame(fv)
m.place_by_hand(fv, area[0] + 80, area[1] + 60, 900, 600)
t0 = time.time(); last = None
while time.time() - t0 < 2:
    f = frame(fv)
    if f != last:
        h.log(f"  after the hand: {time.time() - t0:5.2f}s frame {f}")
        last = f
    time.sleep(0.02)
h.log(f"placed at {frame(fv)}")
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 30, "stopped")
win.child_window(auto_id="StartButton").invoke()
fv2 = None
t0 = time.time()
last = None
while time.time() - t0 < 6:
    if not fv2:
        found = folder_view()
        fv2 = found[0] if found else None
    if fv2:
        f = frame(fv2)
        if f != last:
            h.log(f"  {time.time() - t0:5.2f}s frame {f} visible {bool(user32.IsWindowVisible(fv2))}")
            last = f
    time.sleep(0.05)
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines()[-8:]:
    print("   ", line[14:200])
import subprocess  # noqa: E402
h.kill_multivy()
