"""Runs an end-to-end test on a hidden desktop of its own, so it can't disturb the user.

    python harness.py m3_e2e.py [its arguments] [--timeout=900]
    python harness.py --all          every end-to-end test in SUITE, one after another, and a summary

The test runs as a process on that desktop (STARTUPINFO.lpDesktop), so everything it starts is there too: Multivy's
host and UI (inherited), the instances' apps (Multivy starts them through WMI on its own desktop), UI Automation (the
desktop of the calling thread). Windows gives keyboard focus, the foreground and the mouse only to the desktop on
screen: nothing the test does reaches the user's. The test's output is shown as it comes and kept in
out/harness/<test>.log. Afterwards everything left on the desktop is ended and the desktop closed.

What a hidden desktop can't do: foreground changes (the focus guard), the real mouse (dragging), the screen (shots are
put together from each window's own PrintWindow - see driver.composite).
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

DESKTOP = "MultivyTest"
# The end-to-end tests, each with its arguments: what --all runs.
SUITE = [["harness_launch.py"], ["m1_e2e.py"], ["m1_restart.py"], ["m2_e2e.py"], ["m2_fullscreen.py"], ["m3_e2e.py"],
         ["m3_new.py"], ["m35_e2e.py"], ["m36_e2e.py"], ["m37_session.py"], ["m4_mcp.py"], ["m4_settings.py"], ["m5_tests.py", "--unity"],
         ["m55_cursors.py"], ["m6_startmenu.py"]]
HERE = os.path.dirname(os.path.abspath(__file__))

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
user32.CreateDesktopW.restype = wt.HANDLE
user32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
user32.CloseDesktop.argtypes = [wt.HANDLE]
user32.EnumDesktopWindows.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
kernel32.CreateFileW.restype = wt.HANDLE
kernel32.CreateFileW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.DWORD, ctypes.c_void_p, wt.DWORD, wt.DWORD, wt.HANDLE]
kernel32.CloseHandle.argtypes = [wt.HANDLE]
kernel32.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
kernel32.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
                ("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD),
                ("dwXCountChars", wt.DWORD), ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
                ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
                ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
                ("hStdError", wt.HANDLE)]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]


class SECURITY_ATTRIBUTES(ctypes.Structure):
    _fields_ = [("nLength", wt.DWORD), ("lpSecurityDescriptor", ctypes.c_void_p), ("bInheritHandle", wt.BOOL)]


kernel32.CreateProcessW.argtypes = [wt.LPCWSTR, wt.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wt.BOOL, wt.DWORD,
                                    ctypes.c_void_p, wt.LPCWSTR, ctypes.POINTER(STARTUPINFOW),
                                    ctypes.POINTER(PROCESS_INFORMATION)]


def processes_on(desktop):
    """The processes with a window - shown or not - on the desktop."""
    pids = set()
    proc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    def each(hwnd, _):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        pids.add(pid.value)
        return True
    callback = proc(each)
    user32.EnumDesktopWindows(desktop, callback, 0)
    return pids


def end_leftovers(desktop):
    """Everything the test left: processes with windows on its desktop, and apps on the test data folder."""
    # A Unity Editor ended outright offers to recover scene backups next time, which blocks the next test: asked
    # to quit through its bridge first (the test instances' editor ports, 48810 up - never the user's), and given time.
    import socket
    asked = False
    for port in range(48810, 48830, 2):
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=1) as s:
                s.sendall(b'{"id":"harness","cmd":"quit"}' + b"\n")
                s.settimeout(3)
                s.recv(256)
                asked = True
        except OSError:
            pass
    if asked:
        end = time.time() + 45
        while time.time() < end and "Unity.exe" in subprocess.run(["tasklist", "/FI", "IMAGENAME eq Unity.exe"],
                                                                  capture_output=True, text=True).stdout:
            time.sleep(1)
    pids = processes_on(desktop)
    pids.discard(os.getpid())
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -match 'scratchpad\\\\mvdata' } | "
                          "ForEach-Object { $_.ProcessId }"], capture_output=True, text=True).stdout.split()
    pids |= {int(p) for p in out}
    for pid in sorted(pids):
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)], capture_output=True)
    return len(pids)


def run_all():
    results = []
    for test in SUITE:
        start = time.time()
        code = subprocess.run([sys.executable, os.path.abspath(__file__)] + test).returncode
        results.append((" ".join(test), code, time.time() - start))
    print()
    print("harness: the suite")
    for name, code, seconds in results:
        print(f"  {'passed' if code == 0 else 'FAILED'}  {name}  ({seconds:.0f} s)")
    sys.exit(0 if all(code == 0 for _, code, _ in results) else 1)


def main():
    if "--all" in sys.argv:
        run_all()
    args = [a for a in sys.argv[1:] if not a.startswith("--timeout=")]
    timeout = next((int(a.split("=", 1)[1]) for a in sys.argv[1:] if a.startswith("--timeout=")), 900)
    if not args:
        sys.exit(__doc__)
    script = os.path.join(HERE, args[0])
    os.makedirs(os.path.join(HERE, "out", "harness"), exist_ok=True)
    log_path = os.path.join(HERE, "out", "harness", os.path.splitext(args[0])[0] + ".log")

    desktop = user32.CreateDesktopW(DESKTOP, None, None, 0, 0x10000000, None)   # GENERIC_ALL
    if not desktop:
        sys.exit(f"could not make the desktop ({ctypes.get_last_error()})")

    security = SECURITY_ATTRIBUTES(ctypes.sizeof(SECURITY_ATTRIBUTES), None, True)
    log = kernel32.CreateFileW(log_path, 0x40000000, 0x1 | 0x2, ctypes.byref(security), 2, 0x80, None)  # CREATE_ALWAYS
    nul = kernel32.CreateFileW("NUL", 0x80000000, 0x1 | 0x2, ctypes.byref(security), 3, 0x80, None)

    os.environ["MULTIVY_TEST_DESKTOP"] = DESKTOP
    os.environ["PYTHONIOENCODING"] = "utf-8"
    startup = STARTUPINFOW()
    startup.cb = ctypes.sizeof(STARTUPINFOW)
    startup.lpDesktop = "WinSta0\\" + DESKTOP
    startup.dwFlags = 0x100   # STARTF_USESTDHANDLES
    startup.hStdInput, startup.hStdOutput, startup.hStdError = nul, log, log
    info = PROCESS_INFORMATION()
    command = ctypes.create_unicode_buffer(subprocess.list2cmdline([sys.executable, "-u", script] + args[1:]))
    if not kernel32.CreateProcessW(None, command, None, None, True, 0x08000000 | 0x400, None, HERE,   # NO_WINDOW, UNICODE_ENV
                                   ctypes.byref(startup), ctypes.byref(info)):
        sys.exit(f"could not start the test ({ctypes.get_last_error()})")
    kernel32.CloseHandle(log)
    kernel32.CloseHandle(nul)
    kernel32.CloseHandle(info.hThread)
    print(f"harness: {args[0]} running on the hidden desktop {DESKTOP!r} (pid {info.dwProcessId})", flush=True)

    shown = 0
    start = time.time()
    finished = False
    while time.time() - start < timeout:
        finished = kernel32.WaitForSingleObject(info.hProcess, 1000) == 0
        with open(log_path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        if len(text) > shown:
            print(text[shown:], end="", flush=True)
            shown = len(text)
        if finished:
            break
    code = wt.DWORD()
    if not finished:
        kernel32.TerminateProcess(info.hProcess, 1)
        print(f"\nharness: timed out after {timeout} s", flush=True)
    kernel32.GetExitCodeProcess(info.hProcess, ctypes.byref(code))
    kernel32.CloseHandle(info.hProcess)

    ended = end_leftovers(desktop)
    user32.CloseDesktop(desktop)
    print(f"harness: exit code {code.value}; {ended} processes left behind, ended; log in {log_path}", flush=True)
    sys.exit(code.value if finished else 1)


if __name__ == "__main__":
    main()
