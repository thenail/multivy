"""Runs ON the hidden desktop: resizes a window by title part, waits, captures it with children.py logic."""
import ctypes, ctypes.wintypes as wt, sys, time, subprocess
u = ctypes.WinDLL("user32"); u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
u.FindWindowW.restype = wt.HWND
title, w, h = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
found = []
@ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
def cb(hw, _):
    t = ctypes.create_unicode_buffer(300); u.GetWindowTextW(hw, t, 300)
    if title in t.value and u.IsWindowVisible(hw): found.append(hw)
    return True
u.EnumWindows(cb, 0)
u.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
print("resize:", u.SetWindowPos(found[0], None, 0, 0, w, h, 0x0004 | 0x0010))  # NOZORDER | NOACTIVATE
time.sleep(4)
