"""M3: which windows take the foreground, and in what order, while the folder view starts in an instance."""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("F")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT)
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "F", 5, "instance page")
button = win.child_window(title="File Explorer", control_type="Button", found_index=0).wrapper_object()

events = []
T0 = time.time()
Proc = ctypes.WINFUNCTYPE(None, wt.HANDLE, wt.DWORD, wt.HWND, wt.LONG, wt.LONG, wt.DWORD, wt.DWORD)


def on_event(hook, event, hwnd, obj, child, thread, when):
    if obj == 0 and child == 0:
        n = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, n, 64)
        what = {3: "FOREGROUND", 0x8002: "SHOW"}.get(event, hex(event))
        events.append(f"{time.time() - T0:6.3f} {what:10} {hwnd:#x} {n.value} {'(main)' if hwnd == main else ''}")


proc = Proc(on_event)
user32.SetWinEventHook.restype = wt.HANDLE
hooks = [user32.SetWinEventHook(3, 3, None, proc, 0, 0, 0), user32.SetWinEventHook(0x8002, 0x8002, None, proc, 0, 0, 0)]
threading.Thread(target=button.invoke, daemon=True).start()
msg = wt.MSG()
end = time.time() + 4
while time.time() < end:
    while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))
    time.sleep(0.01)
for e in events:
    if "tooltips" not in e and "IME" not in e:
        print(e)
fg = user32.GetForegroundWindow()
print("foreground now:", hex(fg or 0), "main" if fg == main else "")
import subprocess  # noqa: E402
h.kill_multivy()
