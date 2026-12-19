"""Shared by the end-to-end scripts: start Multivy on a throwaway data folder and find its main window.

Only on the test harness's hidden desktop (harness.py): run on the user's own desktop, these scripts would take the
foreground and the keyboard focus from the user all the time.
"""
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import driver  # noqa: E402,F401  (per-monitor DPI)
from pywinauto import Desktop  # noqa: E402

if not os.environ.get("MULTIVY_TEST_DESKTOP"):
    sys.exit("Run this through harness.py, on a desktop of its own: on the user's, it takes their focus.")

EXE = r"C:\Dev\Multivy\build\x64\Debug\Multivy\Multivy.exe"
# Multivy on a test data folder puts "Test." before its jobs' names.
JOB_PREFIX = "Local\\Multivy.Instance.Test."
DATA = r"C:\Users\krist\AppData\Local\Temp\claude\d6d5f6375fe6fe1a\e85b0a48-15a9-4280-9510-43a366346ad1\scratchpad\mvdata"
T0 = time.time()


def log(msg):
    print(f"{time.time() - T0:6.1f}  {msg}", flush=True)


def wait(cond, seconds, what):
    end = time.time() + seconds
    while time.time() < end:
        try:
            r = cond()
            if r:
                return r
        except Exception:
            pass
        time.sleep(0.25)
    raise TimeoutError(what)


def popen_for_job(args):
    """Starts args suspended, ready to be put in an instance's job and resumed.

    Out of the job this script runs in, when it may leave it: a shell in a job (an editor's terminal) would otherwise
    hand that job to the child, and Windows then refuses to put it in the instance's job too (access denied)."""
    try:
        return subprocess.Popen(args, creationflags=0x4 | 0x01000000)   # SUSPENDED | BREAKAWAY_FROM_JOB
    except OSError:
        return subprocess.Popen(args, creationflags=0x4)


def env():
    e = dict(os.environ, MULTIVY_DATA=DATA)
    return {k: v for k, v in e.items() if not k.upper().startswith(("ELECTRON_", "VSCODE_"))}


def start(*args):
    subprocess.Popen([EXE, *args], env=env())


def kill_multivy():
    """The test's own Multivy - the Multivy.exe processes with windows on this desktop - never the user's."""
    import ctypes
    import ctypes.wintypes as wt
    user32 = ctypes.WinDLL("user32")
    pids = set()

    def each(hwnd, _):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        pids.add(pid.value)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    k = ctypes.WinDLL("kernel32")
    k.OpenProcess.restype = ctypes.c_void_p
    k.QueryFullProcessImageNameW.argtypes = [ctypes.c_void_p, wt.DWORD, wt.LPWSTR, ctypes.POINTER(wt.DWORD)]
    for pid in pids:
        process = k.OpenProcess(0x1000, False, pid)
        if not process:
            continue
        name = ctypes.create_unicode_buffer(520)
        size = wt.DWORD(520)
        k.QueryFullProcessImageNameW(ctypes.c_void_p(process), 0, name, ctypes.byref(size))
        k.CloseHandle(ctypes.c_void_p(process))
        if name.value.lower() == EXE.lower():
            subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)


def fresh_start():
    kill_multivy()
    # Apps an earlier run left behind, still holding the test instance's profiles.
    leftovers = subprocess.run(["powershell", "-NoProfile", "-Command",
                                "Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -match 'scratchpad\\\\mvdata' } | "
                                "ForEach-Object { $_.ProcessId }"], capture_output=True, text=True).stdout.split()
    for pid in leftovers:
        subprocess.run(["taskkill", "/F", "/T", "/PID", pid], capture_output=True)
    shutil.rmtree(DATA, ignore_errors=True)
    start()


def main_window():
    spec = Desktop(backend="uia").window(title="Multivy", class_name="WinUIDesktopWin32WindowClass", found_index=0)
    wait(lambda: spec.exists(), 15, "main window")
    return spec


def text_of(win, auto_id):
    return win.child_window(auto_id=auto_id).wrapper_object().window_text()


def select_nav(win, title):
    """Selects a nav item - retried, then invoked: on the harness's desktop a select now and then fails at once."""
    item = win.child_window(title=title, control_type="ListItem")
    for attempt in range(4):
        try:
            item.select()
            return
        except Exception:
            time.sleep(0.5)
    item.wrapper_object().invoke()
