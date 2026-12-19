"""M3.6: after Pause, are Multivy's host and UI still answering? Window messages only - no UI Automation, which reaches
into other apps' windows - until the instance is resumed."""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

user32.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM, wt.UINT, wt.UINT, ctypes.POINTER(ctypes.c_size_t)]
user32.FindWindowExW.restype = wt.HWND
user32.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]


def answers(hwnd):
    result = ctypes.c_size_t()
    t0 = time.time()
    ok = user32.SendMessageTimeoutW(hwnd, 0, 0, 0, 0x0002, 3000, ctypes.byref(result))   # WM_NULL, SMTO_ABORTIFHUNG
    return bool(ok), round(time.time() - t0, 2)


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
host = user32.FindWindowExW(wt.HWND(-3), None, "Multivy.Host", None)   # HWND_MESSAGE
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("P")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "P", 5, "instance page")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv = h.wait(folder_view, 15, "folder view")[0]
time.sleep(2)
pause = win.child_window(title="Pause", control_type="Button").wrapper_object()
h.log(f"before: host answers {answers(host)}, main window {answers(main)}")
pause.invoke()
for t in range(6):
    time.sleep(1)
    h.log(f"paused +{t + 1}s: host {answers(host)}, main window {answers(main)}, folder view visible {bool(user32.IsWindowVisible(fv))}")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines()[-6:]:
    print("   ", line[14:200])
import threading
from pywinauto.uia_defines import IUIA


def timed(what, fn, limit=8):
    box = {}
    def run():
        t0 = time.time()
        try:
            box["r"] = fn()
        except Exception as e:
            box["r"] = repr(e)
        box["t"] = time.time() - t0
    th = threading.Thread(target=run, daemon=True)
    th.start()
    th.join(limit)
    h.log(f"  {what}: " + (f"{box.get('t', 0):.2f}s -> {str(box.get('r'))[:80]}" if "t" in box else f"STILL WAITING after {limit}s"))


fv_pid = m3_pid = None
pid = wt.DWORD(); user32.GetWindowThreadProcessId(fv, ctypes.byref(pid)); fv_pid = pid.value
def each(hwnd, _):
    p = wt.DWORD(); user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
    if p.value == fv_pid:
        n = ctypes.create_unicode_buffer(64); user32.GetClassNameW(hwnd, n, 64)
        h.log(f"  frozen process's window {hwnd:#x} {n.value!r} {title(hwnd)!r} visible {bool(user32.IsWindowVisible(hwnd))} frame {frame(hwnd)}")
    return True
user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
uia = IUIA()
timed("root children", lambda: uia.root.FindAll(2, uia.true_condition).Length)
timed("element from the main window", lambda: uia.iuia.ElementFromHandle(main).CurrentName)
timed("element from the folder view (frozen, hidden)", lambda: uia.iuia.ElementFromHandle(fv).CurrentName)
timed("main window's descendants", lambda: uia.iuia.ElementFromHandle(main).FindAll(4, uia.true_condition).Length)
h.log("resuming through UI Automation")
resume = win.child_window(title="Resume", control_type="Button")
resume.invoke()
time.sleep(2)
h.log(f"resumed: folder view visible {bool(user32.IsWindowVisible(fv))}, answers {answers(fv)}")
h.kill_multivy()
