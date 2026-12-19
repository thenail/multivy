"""M3.7: Windows shutting down, as Multivy hears it - the session messages sent to its session window by hand.

Instance A: the folder view, "Start again after Windows restarts" on, hidden behind another page, with a dialog
waiting in it. Instance B: the folder view, paused.

1. WM_QUERYENDSESSION: every instance window released (visible, ordinary windows), the dialog among them; B's
   processor cap lifted; A and B marked as running when Windows shut down.
2. WM_ENDSESSION(FALSE), the shutdown cancelled: the windows taken back, the marks cleared.
3. WM_QUERYENDSESSION again, the apps closed one by one as Windows does: the reopen lists kept. WM_ENDSESSION(TRUE),
   Multivy ended.
4. Multivy started again: A starts again by itself, B doesn't.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from pywinauto import Desktop  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenJobObjectW.restype = wt.HANDLE
k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
user32.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM, wt.UINT, wt.UINT, ctypes.POINTER(ctypes.c_size_t)]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
QUERY, END = 0x0011, 0x0016


def session(message, wparam=0):
    window = user32.FindWindowW("Multivy.Session", None)
    result = ctypes.c_size_t()
    ok = user32.SendMessageTimeoutW(window, message, wparam, 0, 0x0001, 15000, ctypes.byref(result))  # SMTO_BLOCK
    return bool(ok), result.value


def instances():
    return {i["name"]: i for i in json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"]}


def folder_view_of(name):
    found = [w for w in folder_view() if title(w) == name]
    return found[0] if found else None


def capped(job_name):
    job = k32.OpenJobObjectW(0x0004, False, job_name)
    info = (wt.DWORD * 2)()
    k32.QueryInformationJobObject(job, 15, ctypes.byref(info), ctypes.sizeof(info), None)
    k32.CloseHandle(job)
    return bool(info[0] & 1)


def create(name, folder):
    h.select_nav(win, "New instance")
    h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 10, "new page")
    win.child_window(auto_id="NewName").set_edit_text(name)
    win.child_window(auto_id="NewFolder").set_edit_text(folder)
    win.child_window(auto_id="CreateButton").invoke()
    h.wait(lambda: h.text_of(win, "InstanceName") == name, 15, f"{name}'s page")
    win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
    return h.wait(lambda: folder_view_of(os.path.basename(folder)), 15, f"{name}'s folder view")


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("A")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "A", 15, "A's page")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv_a = h.wait(lambda: folder_view_of("Multivy"), 15, "A's folder view")
time.sleep(1)

# A starts again after a restart: the option in Stop's menu.
win.child_window(auto_id="StopButton").wrapper_object().expand()
time.sleep(0.8)
option = h.wait(lambda: [i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
                         if i.element_info.name.startswith("Start again after Windows restarts")], 5, "the option")[0]
option.iface_toggle.Toggle()   # a ToggleMenuFlyoutItem: the Toggle pattern, no Invoke
time.sleep(1)
h.log(f"A starts again after a restart: {instances()['A'].get('restartAfterReboot', False)}")

fv_b = create("B", r"C:\Dev\Multivy\spike")
time.sleep(1)
win.child_window(title="Pause", control_type="Button").invoke()
time.sleep(1.5)
h.log(f"B paused: {instances()['B'].get('paused', False)}, its job capped {capped(h.JOB_PREFIX + 'i2')}, "
      f"its folder view visible {bool(user32.IsWindowVisible(fv_b))}")

# A hidden (another page), with a dialog waiting in it.
h.select_nav(win, "Settings")
time.sleep(1)
job = k32.OpenJobObjectW(0x1F001F, False, h.JOB_PREFIX + "i1")
dialog_script = ("import ctypes;ctypes.WinDLL('user32').MessageBoxW(None,'Save changes before closing?','Unsaved work',0x23)")
waiting = h.popen_for_job([sys.executable, "-c", dialog_script])
k32.AssignProcessToJobObject(job, int(waiting._handle))
ctypes.WinDLL("ntdll").NtResumeProcess(wt.HANDLE(int(waiting._handle)))
dialog = h.wait(lambda: user32.FindWindowW("#32770", "Unsaved work"), 10, "the dialog")
time.sleep(1.5)
h.log(f"before: A's folder view visible {bool(user32.IsWindowVisible(fv_a))}, tool window {tool(fv_a)}; "
      f"the dialog visible {bool(user32.IsWindowVisible(dialog))}")

# 1. Windows asks whether the session may end.
ok, answer = session(QUERY)
time.sleep(1)
marks = {n: i.get("wasRunning", False) for n, i in instances().items()}
h.log(f"WM_QUERYENDSESSION answered {answer} (sent {ok})")
h.log(f"  released: A's folder view visible {bool(user32.IsWindowVisible(fv_a))}, tool window {tool(fv_a)}; "
      f"B's visible {bool(user32.IsWindowVisible(fv_b))}, tool window {tool(fv_b)}; "
      f"the dialog visible {bool(user32.IsWindowVisible(dialog))}, tool window {tool(dialog)}")
h.log(f"  B paused {instances()['B'].get('paused', False)}, capped {capped(h.JOB_PREFIX + 'i2')}; marked as running: {marks}")
shot(main, "17-session-ending.png")

# 2. Cancelled.
session(END, 0)
time.sleep(1.5)
marks = {n: i.get("wasRunning", False) for n, i in instances().items()}
h.log(f"cancelled: A's folder view tool window {tool(fv_a)} visible {bool(user32.IsWindowVisible(fv_a))} (A is hidden); "
      f"the dialog tool window {tool(dialog)}; marks {marks}")

# 3. Again, and this time the apps go, one by one, as Windows closes them.
session(QUERY)
time.sleep(1)
user32.PostMessageW(dialog, 0x0111, 2, 0)   # the user answers the dialog
waiting.wait(5)
for fv in (fv_a, fv_b):
    user32.PostMessageW(fv, 0x0010, 0, 0)
    time.sleep(2)
time.sleep(2)
reopen = {n: [r["pin"] for r in i.get("reopen", [])] for n, i in instances().items()}
h.log(f"the apps closed one by one; reopen lists kept: {reopen}")
session(END, 1)
h.kill_multivy()
h.log("Multivy ended, as at the end of a session")

# 4. Started again, as after the restart.
h.start()
h.main_window()
started = h.wait(lambda: folder_view_of("Multivy"), 30, "A started again")
time.sleep(3)
h.log(f"started again: A's folder view {bool(started)}, B's {bool(folder_view_of('spike'))}; "
      f"marks {[ (n, i.get('wasRunning', False)) for n, i in instances().items()]}")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "session" in line or "shutting down" in line or "standing" in line or "back -" in line or "again -" in line:
        print("   ", line[14:200])
dismiss_dialogs()
h.kill_multivy()
h.log("done")
