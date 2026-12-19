"""Multivy spike: a hidden desktop for an AI's test runs.

    python multivy.py start <exe> [args...]   create the desktop, start an app on it
    python multivy.py run <command...>        run a command on it, wait, print its output
    python multivy.py list                    top-level windows on it
    python multivy.py stop                    end every process with a window on it

Nothing here moves the mouse or opens anything on the user's desktop.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import tempfile
import time

DESKTOP = "Multivy"
GENERIC_ALL = 0x10000000
CREATE_NO_WINDOW = 0x08000000

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)


class STARTUPINFOW(ctypes.Structure):
    _fields_ = [
        ("cb", wt.DWORD), ("lpReserved", wt.LPWSTR), ("lpDesktop", wt.LPWSTR), ("lpTitle", wt.LPWSTR),
        ("dwX", wt.DWORD), ("dwY", wt.DWORD), ("dwXSize", wt.DWORD), ("dwYSize", wt.DWORD),
        ("dwXCountChars", wt.DWORD), ("dwYCountChars", wt.DWORD), ("dwFillAttribute", wt.DWORD),
        ("dwFlags", wt.DWORD), ("wShowWindow", wt.WORD), ("cbReserved2", wt.WORD),
        ("lpReserved2", ctypes.c_void_p), ("hStdInput", wt.HANDLE), ("hStdOutput", wt.HANDLE),
        ("hStdError", wt.HANDLE),
    ]


class PROCESS_INFORMATION(ctypes.Structure):
    _fields_ = [("hProcess", wt.HANDLE), ("hThread", wt.HANDLE), ("dwProcessId", wt.DWORD), ("dwThreadId", wt.DWORD)]


user32.CreateDesktopW.restype = wt.HANDLE
user32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
user32.OpenDesktopW.restype = wt.HANDLE
user32.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
user32.CloseDesktop.argtypes = [wt.HANDLE]
WNDENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
user32.EnumDesktopWindows.argtypes = [wt.HANDLE, WNDENUMPROC, wt.LPARAM]
kernel32.CreateProcessW.argtypes = [
    wt.LPCWSTR, wt.LPWSTR, ctypes.c_void_p, ctypes.c_void_p, wt.BOOL, wt.DWORD, ctypes.c_void_p,
    wt.LPCWSTR, ctypes.POINTER(STARTUPINFOW), ctypes.POINTER(PROCESS_INFORMATION)]


CREATE_UNICODE_ENVIRONMENT = 0x00000400
# Set inside VS Code's extension host (where an agent's shell often runs): they make Code.exe run as plain Node
# or hand its window to the running VS Code. Nothing started in the instance should inherit them.
LEAKY = ("ELECTRON_", "VSCODE_")


def clean_environment():
    pairs = sorted((k, v) for k, v in os.environ.items() if not k.upper().startswith(LEAKY))
    return "".join(f"{k}={v}\0" for k, v in pairs) + "\0"


def launch(command_line, cwd=None, flags=0):
    """CreateProcess with lpDesktop set: the process, and every window it or
    its children open, lives on the hidden desktop."""
    si = STARTUPINFOW()
    si.cb = ctypes.sizeof(si)
    si.lpDesktop = f"WinSta0\\{DESKTOP}"
    pi = PROCESS_INFORMATION()
    buf = ctypes.create_unicode_buffer(command_line)
    env = ctypes.create_unicode_buffer(clean_environment())
    if not kernel32.CreateProcessW(None, buf, None, None, False, flags | CREATE_UNICODE_ENVIRONMENT, env, cwd,
                                   ctypes.byref(si), ctypes.byref(pi)):
        raise ctypes.WinError(ctypes.get_last_error())
    kernel32.CloseHandle(pi.hThread)
    return pi.hProcess, pi.dwProcessId


def windows():
    desk = user32.OpenDesktopW(DESKTOP, 0, False, GENERIC_ALL)
    if not desk:
        return None
    found = []

    def cb(hwnd, _):
        title = ctypes.create_unicode_buffer(256)
        cls = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, title, 256)
        user32.GetClassNameW(hwnd, cls, 256)
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        found.append((hwnd, pid.value, bool(user32.IsWindowVisible(hwnd)), cls.value, title.value))
        return True

    user32.EnumDesktopWindows(desk, WNDENUMPROC(cb), 0)
    user32.CloseDesktop(desk)
    return found


def user_state():
    pt = wt.POINT()
    user32.GetCursorPos(ctypes.byref(pt))
    return (pt.x, pt.y), user32.GetForegroundWindow()


def cmd_start(args):
    # The desktop lives as long as a handle or a process on it does; the app
    # keeps it alive after this script exits.
    desk = user32.CreateDesktopW(DESKTOP, None, None, 0, GENERIC_ALL, None)
    if not desk:
        raise ctypes.WinError(ctypes.get_last_error())
    exe = args[0]
    line = subprocess.list2cmdline(args)
    before = user_state()
    _, pid = launch(line, cwd=os.path.dirname(exe))
    time.sleep(8)
    after = user_state()
    print(f"started pid {pid} on {DESKTOP}")
    print(f"user cursor {before[0]} -> {after[0]}, foreground {'unchanged' if before[1] == after[1] else 'CHANGED'}")
    user32.CloseDesktop(desk)
    cmd_list([])


def cmd_run(args):
    if windows() is None:            # a process started on a desktop that doesn't exist fails inside user32's DLL init
        print("no Multivy desktop (start something first)")
        sys.exit(1)
    log = os.path.join(tempfile.gettempdir(), "multivy-run.log")
    line = f'cmd.exe /c "{subprocess.list2cmdline(args)} > "{log}" 2>&1"'
    before = user_state()
    hproc, _ = launch(line, flags=CREATE_NO_WINDOW)
    kernel32.WaitForSingleObject(hproc, 0xFFFFFFFF)
    code = wt.DWORD()
    kernel32.GetExitCodeProcess(hproc, ctypes.byref(code))
    kernel32.CloseHandle(hproc)
    after = user_state()
    with open(log, "rb") as f:
        sys.stdout.buffer.write(f.read())
        sys.stdout.flush()
    print(f"--- exit {code.value}; user cursor {before[0]} -> {after[0]}, "
          f"foreground {'unchanged' if before[1] == after[1] else 'CHANGED'}")


def cmd_list(_):
    found = windows()
    if found is None:
        print("no Multivy desktop")
        return
    for hwnd, pid, visible, cls, title in found:
        if visible:
            print(f"  {hwnd:#010x} pid {pid:<6} {cls:<40} {title}")


def cmd_stop(_):
    # A Unity editor killed outright asks to recover scene backups next time: ask it to quit first.
    import socket
    editors = {w[1] for w in windows() or [] if w[3] == "UnityContainerWndClass"}
    deadline = time.time() + 30                 # it may be reloading scripts or importing for a while
    while editors and time.time() < deadline:
        try:
            with socket.create_connection(("127.0.0.1", 47810), timeout=5) as s:
                s.settimeout(30)
                s.sendall(b'{"id":"stop","cmd":"quit"}\n')
                if not s.makefile("rb").readline():
                    raise OSError("closed")
            break
        except OSError as e:
            last = e
            time.sleep(1)
    else:
        if editors:
            print(f"editor didn't take quit ({last}); ending it")
    for pid in editors:                          # the window goes first; wait for the process to finish saving
        h = kernel32.OpenProcess(0x00100000, False, pid)   # SYNCHRONIZE
        if h:
            exited = kernel32.WaitForSingleObject(h, 60000) == 0
            kernel32.CloseHandle(h)
            print(f"editor {pid} {'quit' if exited else 'still running after 60 s'}")
    # Other apps (VS Code, players): ask their main windows to close, give them a few seconds, then end what's left.
    user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
    closing = [w for w in windows() or [] if w[2] and w[4] and not w[3].startswith("UAC")]
    for hwnd, *_ in closing:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)   # WM_CLOSE
    for _ in range(20):
        if not any(w[2] and w[4] and not w[3].startswith("UAC") for w in windows() or []):
            break
        time.sleep(0.5)
    if closing:
        print(f"asked {len(closing)} window(s) to close")
    found = windows() or []
    me = os.getpid()
    for pid in sorted({w[1] for w in found} - {me, 0}):
        h = kernel32.OpenProcess(0x0001, False, pid)  # PROCESS_TERMINATE
        if h:
            kernel32.TerminateProcess(h, 0)
            kernel32.CloseHandle(h)
            print(f"ended pid {pid}")


def cmd_dialogs(args):
    """dialogs: list modal dialogs on the desktop. answer <title-part> <button>: press a button in one."""
    cmd_run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), "dialogs.py"), *args])


if __name__ == "__main__":
    {"start": cmd_start, "run": cmd_run, "list": cmd_list, "stop": cmd_stop,
     "dialogs": cmd_dialogs, "answer": cmd_dialogs}[sys.argv[1]](sys.argv[2:])
