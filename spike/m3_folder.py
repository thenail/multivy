"""M3: the folder view on its own - Multivy.exe --folder=<path> - captured, navigated through UI Automation, closed."""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import driver  # noqa: E402
from pywinauto import Desktop  # noqa: E402

user32 = ctypes.WinDLL("user32")
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "m3")
os.makedirs(OUT, exist_ok=True)

p = subprocess.Popen([h.EXE, r"--folder=C:\Dev\Multivy"])
hwnd = h.wait(lambda: user32.FindWindowW("Multivy.FolderView", None), 10, "folder view")
time.sleep(2)
title = ctypes.create_unicode_buffer(256)
user32.GetWindowTextW(hwnd, title, 256)
h.log(f"folder view {hwnd:#x}: title {title.value!r}")
driver.capture_window(hwnd, os.path.join(OUT, "folder-view.png"))

win = Desktop(backend="uia").window(handle=hwnd)
names = [i.element_info.name for i in win.descendants(control_type="ListItem")][:12]
h.log(f"items: {names}")
address = win.child_window(control_type="Edit", found_index=0)
h.log(f"address: {address.window_text()!r}")

# Up a level with the button.
win.child_window(title="Up", control_type="Button").invoke()
time.sleep(1.5)
user32.GetWindowTextW(hwnd, title, 256)
h.log(f"after Up: title {title.value!r}, address {address.window_text()!r}")
win.child_window(title="Back", control_type="Button").invoke()
time.sleep(1.5)
user32.GetWindowTextW(hwnd, title, 256)
h.log(f"after Back: title {title.value!r}")

user32.PostMessageW(hwnd, 0x0010, 0, 0)
p.wait(10)
h.log(f"closed, exit code {p.returncode}")
