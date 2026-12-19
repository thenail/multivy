"""Under harness.py: what this desktop has, through EnumWindows and through UI Automation."""
import ctypes
import ctypes.wintypes as wt
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from pywinauto.uia_defines import IUIA  # noqa: E402

user32 = ctypes.WinDLL("user32")
name = ctypes.create_unicode_buffer(128)
user32.GetUserObjectInformationW(user32.GetThreadDesktop(ctypes.WinDLL("kernel32").GetCurrentThreadId()), 2, name, 256, None)
h.log(f"this thread's desktop: {name.value}")
h.fresh_start()
time.sleep(6)
found = []


def each(hwnd, _):
    if user32.IsWindowVisible(hwnd):
        t = ctypes.create_unicode_buffer(128)
        c = ctypes.create_unicode_buffer(64)
        user32.GetWindowTextW(hwnd, t, 128)
        user32.GetClassNameW(hwnd, c, 64)
        found.append((hex(hwnd), c.value, t.value))
    return True


user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
h.log(f"EnumWindows, visible: {found}")
uia = IUIA()
children = uia.root.FindAll(2, uia.true_condition)
h.log(f"UI Automation root: {uia.root.CurrentName!r}, {children.Length} children: "
      f"{[children.GetElement(i).CurrentName for i in range(min(children.Length, 12))]}")
for hwnd, cls, title in found:
    if cls == "WinUIDesktopWin32WindowClass":
        e = uia.iuia.ElementFromHandle(int(hwnd, 16))
        h.log(f"from the handle: {e.CurrentName!r}, {e.FindAll(4, uia.true_condition).Length} descendants")
for hwnd, cls, title in found:
    if cls == "#32770":
        pid = wt.DWORD(); user32.GetWindowThreadProcessId(int(hwnd, 16), ctypes.byref(pid))
        texts = []
        def kid(c, _):
            t = ctypes.create_unicode_buffer(1024); user32.GetWindowTextW(c, t, 1024)
            if t.value.strip(): texts.append(t.value)
            return True
        user32.EnumChildWindows(int(hwnd, 16), ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(kid), 0)
        import subprocess
        cmd = subprocess.run(["powershell", "-NoProfile", "-Command", f"(Get-CimInstance Win32_Process -Filter 'ProcessId={pid.value}').CommandLine"], capture_output=True, text=True).stdout.strip()
        h.log(f"dialog of pid {pid.value} ({cmd}): {texts}")
h.kill_multivy()
