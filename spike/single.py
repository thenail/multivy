"""A single-instance app, as Spotify is: a second start hands over to the running copy and quits.

    pythonw single.py
"""
import ctypes
import tkinter

k = ctypes.WinDLL("kernel32", use_last_error=True)
u = ctypes.WinDLL("user32")
k.CreateMutexW(None, False, "Local\\Multivy.SingleTest")
if ctypes.get_last_error() == 183:  # ERROR_ALREADY_EXISTS: the running copy takes it
    hwnd = u.FindWindowW(None, "Single test")
    if hwnd:
        u.SetForegroundWindow(hwnd)
    raise SystemExit(0)

root = tkinter.Tk()
root.title("Single test")
root.geometry("320x120")
tkinter.Label(root, text="A single-instance app").pack(expand=True)
root.mainloop()
