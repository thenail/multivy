"""Shared by the M3.6 scripts."""
import ctypes
import ctypes.wintypes as wt

user32 = ctypes.WinDLL("user32")
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.NotifyWinEvent.argtypes = [wt.DWORD, wt.HWND, wt.LONG, wt.LONG]


def place_by_hand(hwnd, left, top, width, height):
    """What the user's drag or resize does, as far as Multivy sees it."""
    user32.NotifyWinEvent(0x000A, hwnd, 0, 0)
    user32.SetWindowPos(hwnd, None, left, top, width, height, 0x4 | 0x10)
    user32.NotifyWinEvent(0x000B, hwnd, 0, 0)
