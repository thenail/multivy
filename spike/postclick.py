"""Runs ON the hidden desktop. Clicks a window with posted mouse messages (no
real mouse), at a point given in window-capture pixels, then captures it.

    python postclick.py <window-class> <x> <y> <out.png>
"""
import ctypes
import ctypes.wintypes as wt
import sys
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.FindWindowW.restype = wt.HWND

import driver  # noqa: E402  (capture helpers)

cls, x, y, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4]
hwnd = user32.FindWindowW(cls, None)
win, origin = wt.RECT(), wt.POINT(0, 0)
user32.GetWindowRect(hwnd, ctypes.byref(win))
user32.ClientToScreen(hwnd, ctypes.byref(origin))
cx, cy = x - (origin.x - win.left), y - (origin.y - win.top)
lp = (cy << 16) | (cx & 0xFFFF)
print(f"window {hwnd:#x}, client point {cx},{cy}")

WM_ACTIVATE, WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x0006, 0x0200, 0x0201, 0x0202
user32.PostMessageW(hwnd, WM_ACTIVATE, 1, 0)
for _ in range(3):
    user32.PostMessageW(hwnd, WM_MOUSEMOVE, 0, lp)
    time.sleep(0.1)
user32.PostMessageW(hwnd, WM_LBUTTONDOWN, 1, lp)
time.sleep(0.1)
user32.PostMessageW(hwnd, WM_LBUTTONUP, 0, lp)
time.sleep(3)
driver.capture_window(hwnd, out)
