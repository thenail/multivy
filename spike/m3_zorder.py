"""M3: the z-order when a menu of the instance's taskbar opens over the view: the main window, its popup and the
instance's folder view."""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

user32.GetWindow.restype = wt.HWND
user32.GetWindow.argtypes = [wt.HWND, wt.UINT]
user32.GetTopWindow.restype = wt.HWND


def order(*hwnds):
    """Positions in the z-order, top first."""
    pos, w, i = {}, user32.GetTopWindow(None), 0
    while w and i < 5000:
        if w in hwnds:
            pos[w] = i
        w = user32.GetWindow(w, 2)  # GW_HWNDNEXT
        i += 1
    return [pos.get(x) for x in hwnds]


def popups():
    pids = {p for p, c in processes("Multivy.exe") if "--ui" in c}
    return [w for w in top_windows(pids, min_width=0) if title(w) == "PopupHost"]


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Z")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Z", 5, "instance page")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
user32.GetForegroundWindow.restype = wt.HWND
fv = None
for i in range(40):
    time.sleep(0.1)
    if not fv:
        found = folder_view()
        fv = found[0] if found else None
    if fv:
        fg = user32.GetForegroundWindow()
        h.log(f"  main, folder view at {order(main, fv)}; foreground {'main' if fg == main else 'folder view' if fg == fv else hex(fg or 0)}")
h.log(f"before: main, folder view at {order(main, fv)}; folder view visible {bool(user32.IsWindowVisible(fv))}")
win.child_window(title="Unity", control_type="Button", found_index=0).invoke()
time.sleep(1.2)
pops = popups()
h.log(f"menu open: main, folder view, popups at {order(main, fv, *pops)}; folder view visible {bool(user32.IsWindowVisible(fv))}")
shot(main, "9-menu-zorder.png")
user32.keybd_event(0x1B, 0, 0, 0)
user32.keybd_event(0x1B, 0, 2, 0)
time.sleep(1)
h.log(f"menu closed: main, folder view at {order(main, fv)}")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines()[-12:]:
    print("   ", line[14:200])
import subprocess  # noqa: E402
h.kill_multivy()
