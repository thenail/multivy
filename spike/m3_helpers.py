"""Shared by the M3 scripts: windows of the instance's apps, found by process and class."""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import driver  # noqa: E402

user32 = ctypes.WinDLL("user32")
dwm = ctypes.WinDLL("dwmapi")
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
user32.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
dwm.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "m3")
os.makedirs(OUT, exist_ok=True)
SCRATCH = os.path.dirname(h.DATA)
PROJECT = os.path.join(SCRATCH, "MultivyProbe")
UNITY = "--no-unity" not in sys.argv


def frame(hwnd):
    r = wt.RECT()
    dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r))
    return (r.left, r.top, r.right, r.bottom)


def window_rect(hwnd):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return (r.left, r.top, r.right, r.bottom)


def shot(hwnd, name):
    """The window and what's over it, as it would look on screen (driver.composite)."""
    w, hgt, data = driver.composite(*window_rect(hwnd))
    driver.write_png(os.path.join(OUT, name), w, hgt, data)


def processes(name):
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          f"Get-CimInstance Win32_Process -Filter \"Name='{name}'\" | "
                          "ForEach-Object { \"$($_.ProcessId)`t$($_.CommandLine)\" }"],
                         capture_output=True, text=True).stdout.splitlines()
    return [(int(l.split("\t", 1)[0]), l.split("\t", 1)[1]) for l in out if "\t" in l]


def top_windows(pids, cls=None, min_width=200):
    found = []

    def each(hwnd, _):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value in pids and user32.IsWindowVisible(hwnd):
            name = ctypes.create_unicode_buffer(64)
            user32.GetClassNameW(hwnd, name, 64)
            f = frame(hwnd)
            if (cls is None or name.value == cls) and f[2] - f[0] > min_width:
                found.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def title(hwnd):
    t = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, t, 256)
    return t.value


def folder_view():
    return top_windows({p for p, c in processes("Multivy.exe") if "--folder=" in c}, "Multivy.FolderView")


def editor():
    pids = {p for p, c in processes("Unity.exe") if "MultivyProbe" in c and "-batchmode" not in c}
    return [w for w in top_windows(pids) if "MultivyProbe" in title(w)]


def vscode():
    return top_windows({p for p, c in processes("Code.exe") if "mvdata" in c and "--type=" not in c}, "Chrome_WidgetWin_1")


def tool(hwnd):
    return bool(user32.GetWindowLongPtrW(hwnd, -20) & 0x80)


def taskbar_buttons(win):
    return [b.element_info.name for b in win.wrapper_object().descendants(control_type="Button")]




def dismiss_dialogs():
    """Cancels the dialogs on this desktop that a fresh test profile brings up (VS Code's extensions asking to sign
    in): Stop leaves dialogs to the user, and on the harness's desktop there is no user."""
    found = []

    def each(hwnd, _):
        n = ctypes.create_unicode_buffer(32)
        user32.GetClassNameW(hwnd, n, 32)
        if n.value == "#32770" and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    for hwnd in found:
        user32.PostMessageW(hwnd, 0x0111, 2, 0)   # WM_COMMAND, IDCANCEL
    return len(found)


user32.FindWindowExW.restype = wt.HWND
user32.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]


def unity_dialogs():
    """The probe editor's dialogs: (hwnd, title, texts)."""
    pids = {p for p, c in processes("Unity.exe") if "MultivyProbe" in c and "-batchmode" not in c}
    found = []
    for hwnd in top_windows(pids, "#32770", min_width=0):
        texts = []

        def kid(child, _):
            t = ctypes.create_unicode_buffer(1024)
            user32.GetWindowTextW(child, t, 1024)
            if t.value.strip():
                texts.append(t.value.strip())
            return True
        user32.EnumChildWindows(hwnd, ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(kid), 0)
        found.append((hwnd, title(hwnd), texts))
    return found


def wait_editor(seconds=240):
    """The probe editor's main window; says which dialog it waits on instead of just timing out."""
    import m1_e2e_helpers as h
    start, reported = time.time(), set()
    while time.time() - start < seconds:
        found = editor()
        if found:
            return found[0]
        for hwnd, name, texts in unity_dialogs():
            if hwnd not in reported:
                reported.add(hwnd)
                h.log(f"  the editor shows a dialog: {name!r} {texts}")
                # The throwaway probe project: an earlier run's editor was ended, so it offers its scene backups.
                if name == "Recovering Scene Backups":
                    no = user32.FindWindowExW(hwnd, None, "Button", "No") or user32.FindWindowExW(hwnd, None, "Button", "&No")
                    if no:
                        user32.PostMessageW(no, 0x00F5, 0, 0)   # BM_CLICK
                        h.log("  answered No: the probe's backups aren't needed")
        time.sleep(1)
    raise TimeoutError(f"the Unity Editor's window (dialogs: {[(n, t) for _, n, t in unity_dialogs()]})")
