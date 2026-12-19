"""M2 end to end, through UI Automation and window queries (no mouse): the window keeper and the focus guard.

    python m2_e2e.py
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import driver  # noqa: E402
from m3_helpers import dismiss_dialogs  # noqa: E402

user32 = ctypes.WinDLL("user32", use_last_error=True)
dwm = ctypes.WinDLL("dwmapi")
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
user32.GetForegroundWindow.restype = wt.HWND
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
dwm.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "m2")
os.makedirs(OUT, exist_ok=True)


def frame(hwnd):
    r = wt.RECT()
    dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r))
    return (r.left, r.top, r.right, r.bottom)


def window_rect(hwnd):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return (r.left, r.top, r.right, r.bottom)


def screen_shot(rect, name):
    l, t, r, b = rect
    w, hgt = r - l, b - t
    ok, data = driver.grab(w, hgt, lambda mem, screen: driver.gdi32.BitBlt(mem, 0, 0, w, hgt, screen, l, t, 0x00CC0020 | 0x40000000))
    driver.write_png(os.path.join(OUT, name), w, hgt, data)


def vscode_window():
    """The instance's VS Code window: a Code.exe window whose process has the instance profile."""
    import json
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='Code.exe'\" | Where-Object { $_.CommandLine -match 'mvdata' -and $_.CommandLine -notmatch '--type=' } | "
                          "Select-Object -ExpandProperty ProcessId"], capture_output=True, text=True).stdout.split()
    pids = {int(p) for p in out}
    found = []
    cb = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def each(hwnd, _):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, cls, 64)
        if pid.value in pids and cls.value == "Chrome_WidgetWin_1" and frame(hwnd)[2] - frame(hwnd)[0] > 200:
            found.append(hwnd)
        return True
    user32.EnumWindows(cb(each), 0)
    return found[0] if found else None


def trace(pattern):
    lines = open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines()
    return [l[14:] for l in lines if pattern in l]


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Keeper test")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Keeper test", 5, "instance page")

win.child_window(title="Visual Studio Code", control_type="Button", found_index=0).invoke()
vs = h.wait(vscode_window, 40, "VS Code window")
time.sleep(4)
ex = user32.GetWindowLongPtrW(vs, -20)
h.log(f"VS Code {vs:#x}: tool window {bool(ex & 0x80)}, visible {bool(user32.IsWindowVisible(vs))}")
h.log(f"main window {window_rect(main)}, VS Code frame {frame(vs)}")
screen_shot(window_rect(main), "1-in-view.png")
from m3_helpers import shot  # noqa: E402
shot(main, "main-window.png")

# Follow: move the main window.
mr = window_rect(main)
before = frame(vs)
user32.SetWindowPos(main, None, mr[0] + 150, mr[1] + 80, 0, 0, 0x1 | 0x4 | 0x10)
time.sleep(0.6)
after = frame(vs)
h.log(f"main moved by (150, 80): VS Code moved by ({after[0] - before[0]}, {after[1] - before[1]})")

# Resize the main window smaller: VS Code keeps filling the view.
user32.SetWindowPos(main, None, 0, 0, (mr[2] - mr[0]) * 3 // 4, (mr[3] - mr[1]) * 3 // 4, 0x2 | 0x4 | 0x10)
time.sleep(0.8)
h.log(f"main resized to 3/4: main {window_rect(main)}, VS Code frame {frame(vs)}")
screen_shot(window_rect(main), "2-resized.png")

# Leave the page: hidden; come back: shown.
h.select_nav(win, "Settings")
time.sleep(0.6)
h.log(f"on Settings: VS Code visible {bool(user32.IsWindowVisible(vs))}")
h.select_nav(win, "Keeper test")
time.sleep(0.6)
h.log(f"back on the instance: VS Code visible {bool(user32.IsWindowVisible(vs))}, frame {frame(vs)}")

# Minimize and restore the main window.
user32.ShowWindow(main, 6)
time.sleep(0.8)
h.log(f"main minimized: VS Code visible {bool(user32.IsWindowVisible(vs))}")
user32.ShowWindow(main, 9)
time.sleep(0.8)
h.log(f"main restored: VS Code visible {bool(user32.IsWindowVisible(vs))}, frame {frame(vs)}")

# The instance's taskbar lists VS Code's window.
buttons = [b.window_text() for b in win.wrapper_object().descendants(control_type="Button") if "Visual Studio Code" in b.window_text()]
h.log(f"taskbar buttons mentioning VS Code: {buttons}")

# Its own window.
win.child_window(title="Open in its own window", control_type="Button").invoke()
own = h.wait(lambda: user32.FindWindowW("WinUIDesktopWin32WindowClass", "Keeper test \u2013 Multivy"), 10, "own window")
time.sleep(1.2)
h.log(f"own window {window_rect(own)}, VS Code frame {frame(vs)}, visible {bool(user32.IsWindowVisible(vs))}")
screen_shot(window_rect(own), "3-own-window.png")
h.log(f"main page says it's elsewhere: {win.child_window(title='Show it here', control_type='Button').exists()}")

# Close the own window: the instance hides; the main page shows it again.
user32.PostMessageW(own, 0x0010, 0, 0)
time.sleep(1)
h.log(f"own window closed: VS Code visible {bool(user32.IsWindowVisible(vs))}")
time.sleep(0.5)
h.log(f"and the main page shows it again: visible {bool(user32.IsWindowVisible(vs))}, frame {frame(vs)}")

# A dialog in a hidden instance: hidden, and the instance needs attention.
h.select_nav(win, "Settings")
time.sleep(0.5)
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenJobObjectW.restype = wt.HANDLE
k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
job = k32.OpenJobObjectW(0x1F001F, False, h.JOB_PREFIX + "i1")
h.log(f"the instance's job: {job} (error {ctypes.get_last_error()})")
dialog_script = ("import ctypes,threading,time;u=ctypes.WinDLL('user32');"
                 "threading.Thread(target=lambda:u.MessageBoxW(None,'A dialog from the instance','Instance dialog',0x40),daemon=True).start();"
                 "time.sleep(1.5);u.SetForegroundWindow(u.FindWindowW('#32770','Instance dialog'));time.sleep(25)")
p = h.popen_for_job([sys.executable, "-c", dialog_script])
h.log(f"dialog process into the job: {k32.AssignProcessToJobObject(job, int(p._handle))} (error {ctypes.get_last_error()})")
ctypes.WinDLL("ntdll").NtResumeProcess(wt.HANDLE(int(p._handle)))
time.sleep(3)
dlg = user32.FindWindowW("#32770", "Instance dialog")
h.log(f"dialog in the hidden instance: visible {bool(user32.IsWindowVisible(dlg))}; nav says: "
      f"{[i.element_info.name for i in win.wrapper_object().descendants(control_type='ListItem') if 'Keeper' in i.element_info.name]}")
screen_shot(window_rect(main), "4-attention.png")
h.select_nav(win, "Keeper test")
time.sleep(1)
screen_shot(window_rect(main), "5-dialog-in-view.png")
h.log(f"instance shown again: dialog visible {bool(user32.IsWindowVisible(dlg))}, frame {frame(dlg)} (main {window_rect(main)})")

# The focus guard: not on the harness's desktop. A desktop nobody sees has no foreground window, so nothing can take
# it and nothing can be given back; the guard's rules are covered by the Core tests (GuardTests.cpp).
h.log("skipped on the test desktop: the focus guard (a hidden desktop has no foreground)")
for line in trace("guard:")[-6:]:
    h.log("  " + line)
for line in trace("keeper:")[-8:]:
    h.log("  " + line)

p.kill()
dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 20, "stopped")
h.log("stopped")
h.kill_multivy()
