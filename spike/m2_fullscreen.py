"""M2: an instance full screen. Starts VS Code in an instance, opens the instance in its own window, goes full
screen and back, and leaves the instance's window with Esc's button."""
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
dwm = ctypes.WinDLL("dwmapi")
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
dwm.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "m2")


def frame(hwnd):
    r = wt.RECT()
    dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r))
    return (r.left, r.top, r.right, r.bottom)


def screen_shot(name):
    w, hgt = user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)
    g = ctypes.WinDLL("gdi32")
    g.SetStretchBltMode.argtypes = [wt.HDC, ctypes.c_int]
    g.StretchBlt.argtypes = [wt.HDC] + [ctypes.c_int] * 4 + [wt.HDC] + [ctypes.c_int] * 4 + [wt.DWORD]
    _, data = driver.grab(w // 2, hgt // 2, lambda mem, screen: (g.SetStretchBltMode(mem, 4),
                          g.StretchBlt(mem, 0, 0, w // 2, hgt // 2, screen, 0, 0, w, hgt, 0x00CC0020)))
    driver.write_png(os.path.join(OUT, name), w // 2, hgt // 2, data)


def vscode_window():
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process -Filter \"Name='Code.exe'\" | Where-Object { $_.CommandLine -match 'mvdata' -and $_.CommandLine -notmatch '--type=' } | "
                          "Select-Object -ExpandProperty ProcessId"], capture_output=True, text=True).stdout.split()
    pids = {int(p) for p in out}
    found = []

    def each(hwnd, _):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        cls = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, cls, 64)
        if pid.value in pids and cls.value == "Chrome_WidgetWin_1" and frame(hwnd)[2] - frame(hwnd)[0] > 200:
            found.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found[0] if found else None


def dock_windows(own):
    """The own window's pop-up windows over it that are top-most: the dock, while it is up."""
    tid = user32.GetWindowThreadProcessId(own, None)
    o = frame(own)
    found = []

    def each(hwnd, _):
        r = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(r))
        style = user32.GetWindowLongW(hwnd, -16) & 0xFFFFFFFF
        ex = user32.GetWindowLongW(hwnd, -20) & 0xFFFFFFFF
        if hwnd != own and user32.IsWindowVisible(hwnd) and style & 0x80000000 and ex & 0x8 and                 r.left < o[2] and r.right > o[0] and r.top < o[3] and r.bottom > o[1]:
            found.append((hwnd, (r.left, r.top, r.right, r.bottom)))
        return True
    user32.EnumThreadWindows(tid, ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def above(a, b):
    """Whether window a is above window b."""
    w = user32.GetWindow(b, 3)  # GW_HWNDPREV
    while w:
        if w == a:
            return True
        w = user32.GetWindow(w, 3)
    return False


user32.GetWindow.restype = wt.HWND
user32.GetWindow.argtypes = [wt.HWND, wt.UINT]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.c_void_p]
user32.EnumThreadWindows.argtypes = [wt.DWORD, ctypes.c_void_p, wt.LPARAM]
os.environ["MULTIVY_DOCK"] = "up"
h.fresh_start()
win = h.main_window()
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Full")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Full", 5, "instance page")
win.child_window(title="Visual Studio Code", control_type="Button", found_index=0).invoke()
vs = h.wait(vscode_window, 40, "VS Code")
time.sleep(3)
# Owned by a hidden window of Multivy's, not a tool window: it keeps its own title bar (spike R10).
owner = user32.GetWindow(vs, 4)
owner_class = ctypes.create_unicode_buffer(64)
user32.GetClassNameW(owner, owner_class, 64)
ex = user32.GetWindowLongW(vs, -20) & 0xFFFFFFFF
h.log(f"VS Code owner {owner or 0:X} {owner_class.value}, ex style {ex:X}")
assert owner_class.value == "Multivy.Owner" and not ex & 0x80, "VS Code not owned by Multivy, or a tool window"

win.child_window(title="Open in its own window", control_type="Button").invoke()
own = h.wait(lambda: user32.FindWindowW("WinUIDesktopWin32WindowClass", "Full – Multivy"), 10, "own window")
time.sleep(1.5)
h.log(f"own window: VS Code {frame(vs)}")
try:
    docks = h.wait(lambda: dock_windows(own), 15, "the dock up")
except TimeoutError:
    def dump(hwnd, _):
        r = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(r))
        c = ctypes.create_unicode_buffer(128)
        user32.GetClassNameW(hwnd, c, 128)
        h.log(f"  thread window {hwnd:X} {c.value} vis={user32.IsWindowVisible(hwnd)} style={user32.GetWindowLongW(hwnd, -16) & 0xFFFFFFFF:08X} "
              f"ex={user32.GetWindowLongW(hwnd, -20) & 0xFFFFFFFF:08X} {(r.left, r.top, r.right, r.bottom)} owner={user32.GetWindow(hwnd, 4) or 0:X}")
        return True
    h.log(f"own {own:X} {frame(own)}")
    user32.EnumThreadWindows(user32.GetWindowThreadProcessId(own, None), ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(dump), 0)
    raise
o = frame(own)
for hwnd, r in docks:
    h.log(f"dock {hwnd:X} {r}: above VS Code {above(hwnd, vs)}")
dock = max(docks, key=lambda d: (d[1][2] - d[1][0]) * (d[1][3] - d[1][1]))
middle = (dock[1][0] + dock[1][2]) / 2 - (o[0] + o[2]) / 2
assert abs(middle) < 20 and o[3] - dock[1][3] < 40 and above(dock[0], vs), (dock, o)
h.log(f"dock at the bottom middle ({middle:+.0f} px from the middle), over VS Code")
time.sleep(1)
from m3_helpers import shot  # noqa: E402
shot(own, "own-window.png")
ownspec = Desktop(backend="uia").window(handle=own)
ownspec.child_window(title="Full screen", control_type="Button").invoke()
for t in (0.1, 0.3, 0.6, 1.0):
    time.sleep(t)
    h.log(f"  {t}s: window {frame(own)}")
h.log(f"full screen: window {frame(own)}, VS Code {frame(vs)} (screen {user32.GetSystemMetrics(0)}x{user32.GetSystemMetrics(1)})")
screen_shot("6-full-screen.png")
ownspec.child_window(title="Leave full screen", control_type="Button").invoke()
time.sleep(1.5)
h.log(f"left full screen: window {frame(own)}, VS Code {frame(vs)}")
try:
    # The window closes during the invoke, so UI Automation reports a failure that isn't one.
    ownspec.child_window(title="Back to the main window", control_type="Button").invoke()
except Exception:
    pass
time.sleep(1.5)
h.log(f"back in the main window: own window exists {bool(user32.IsWindow(own))}, VS Code {frame(vs)}")
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 20, "stopped")
h.kill_multivy()
h.log("done")
