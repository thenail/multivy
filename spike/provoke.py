"""Runs INSIDE the instance (in its job) and does what an AI's apps do to the user: pop-ups and focus stealing.

    python provoke.py <vscode-hwnd> <code-exe> <profile-dir> <log> <interval-s>
"""
import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import threading
import time

u = ctypes.WinDLL("user32", use_last_error=True)
k = ctypes.WinDLL("kernel32", use_last_error=True)
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
for f in ("SetForegroundWindow", "BringWindowToTop", "GetWindowThreadProcessId", "PostMessageW", "FindWindowW"):
    getattr(u, f).argtypes = {"SetForegroundWindow": [wt.HWND], "BringWindowToTop": [wt.HWND],
                              "GetWindowThreadProcessId": [wt.HWND, ctypes.c_void_p],
                              "PostMessageW": [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM],
                              "FindWindowW": [wt.LPCWSTR, wt.LPCWSTR]}[f]
u.GetForegroundWindow.restype = wt.HWND
u.FindWindowW.restype = wt.HWND

vs, code, profile, logpath, gap = int(sys.argv[1]), sys.argv[2], sys.argv[3], sys.argv[4], float(sys.argv[5])


def log(msg):
    with open(logpath, "a", encoding="utf-8") as f:
        f.write(f"{time.time():.3f} INSTANCE {msg}\n")


def dialog(title, text):
    threading.Thread(target=lambda: u.MessageBoxW(None, text, title, 0x40), daemon=True).start()


def close(title):
    h = u.FindWindowW("#32770", title)
    if h:
        u.PostMessageW(h, 0x0010, 0, 0)


steps = []


def step(fn):
    steps.append(fn)
    return fn


@step
def p1():
    dialog("Instance dialog 1", "A dialog from an app in the Multivy instance.")
    return "P1 a new dialog (MessageBox) from an instance process"


@step
def p2():
    close("Instance dialog 1")
    ok = u.SetForegroundWindow(vs)
    return f"P2 plain SetForegroundWindow(VS Code) -> {ok}"


@step
def p3():
    fg = u.GetForegroundWindow()
    tid = u.GetWindowThreadProcessId(fg, None)
    me = k.GetCurrentThreadId()
    a = u.AttachThreadInput(me, tid, True)
    ok = u.SetForegroundWindow(vs)
    u.BringWindowToTop(vs)
    u.AttachThreadInput(me, tid, False)
    return f"P3 forced steal (AttachThreadInput + SetForegroundWindow) attach={a} -> {ok}"


@step
def p4():
    try:
        from pywinauto.uia_defines import IUIA
        IUIA().iuia.ElementFromHandle(vs).SetFocus()
        return "P4 UI Automation SetFocus on VS Code -> done"
    except Exception as e:
        return f"P4 UI Automation SetFocus on VS Code -> {e!r}"


@step
def p5():
    subprocess.Popen([code, "--user-data-dir", profile, "--new-window", r"C:\Dev\Multivy\unity"])
    return "P5 a second VS Code window (code --new-window)"


@step
def p6():
    subprocess.Popen([code, "--user-data-dir", profile, "--reuse-window", r"C:\Dev\Multivy\spike\FINDINGS.md"])
    return "P6 `code --reuse-window FINDINGS.md` (opens a file in the running VS Code)"


@step
def p7():
    dialog("Instance dialog 2", "Another dialog, while VS Code is busy.")
    ok = u.SetForegroundWindow(vs)
    return f"P7 dialog + SetForegroundWindow(VS Code) -> {ok}"


for fn in steps:
    try:
        log(fn())
    except Exception as e:
        log(f"{fn.__name__} failed: {e!r}")
    time.sleep(gap)
close("Instance dialog 2")
log("done")
