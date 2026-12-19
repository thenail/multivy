"""Contained test: an instance on the user's own desktop, kept in the left half by Multivy.

VS Code (own profile) and File Explorer run in a job object, placed in the left half. Multivy:
- gives the foreground back to the user's window when an instance window takes it without the user clicking it,
- moves new instance windows that appear outside the area into it,
- removes instance windows from the user's taskbar.
An app in the instance (provoke.py) steals focus and opens pop-ups on a schedule.

    python contained.py [settle-s] [free-s]
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import threading
import time

import comtypes
import comtypes.client
from comtypes import GUID, COMMETHOD, HRESULT, IUnknown

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
dwmapi = ctypes.WinDLL("dwmapi")
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import multivy  # noqa: E402  (clean_environment)

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "out", "contained")
os.makedirs(OUT, exist_ok=True)
EVENTS = os.path.join(OUT, "events.txt")
open(EVENTS, "w").close()
SETTLE = float(sys.argv[1]) if len(sys.argv) > 1 else 25
FREE = float(sys.argv[2]) if len(sys.argv) > 2 else 60
GAP = 8
CODE = os.path.expandvars(r"%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe")
PROFILE = r"C:\Users\krist\AppData\Local\Temp\claude\d6d5f6375fe6fe1a\e85b0a48-15a9-4280-9510-43a366346ad1\scratchpad\vscode-multivy"

H = wt.HANDLE
WINEVENTPROC = ctypes.WINFUNCTYPE(None, H, wt.DWORD, wt.HWND, wt.LONG, wt.LONG, wt.DWORD, wt.DWORD)
WNDENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
user32.SetWinEventHook.restype = H
user32.SetWinEventHook.argtypes = [wt.DWORD, wt.DWORD, H, WINEVENTPROC, wt.DWORD, wt.DWORD, wt.DWORD]
user32.GetForegroundWindow.restype = wt.HWND
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.GetAncestor.restype = wt.HWND
user32.GetAncestor.argtypes = [wt.HWND, wt.UINT]
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.EnumWindows.argtypes = [WNDENUMPROC, wt.LPARAM]
user32.GetWindowLongW.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindow.restype = wt.HWND
user32.GetWindow.argtypes = [wt.HWND, wt.UINT]
user32.SystemParametersInfoW.argtypes = [wt.UINT, wt.UINT, ctypes.c_void_p, wt.UINT]
user32.GetCursorPos.argtypes = [ctypes.POINTER(wt.POINT)]
user32.PostThreadMessageW.argtypes = [wt.DWORD, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.GetDC.restype = wt.HDC
user32.GetDC.argtypes = [wt.HWND]
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
kernel32.CreateJobObjectW.restype = H
kernel32.GetModuleHandleW.restype = H
kernel32.GetModuleHandleW.argtypes = [wt.LPCWSTR]
kernel32.OpenProcess.restype = H
kernel32.IsProcessInJob.argtypes = [H, H, ctypes.POINTER(wt.BOOL)]
kernel32.SetInformationJobObject.argtypes = [H, ctypes.c_int, ctypes.c_void_p, wt.DWORD]
kernel32.AssignProcessToJobObject.argtypes = [H, H]
kernel32.ResumeThread.argtypes = [H]
kernel32.CloseHandle.argtypes = [H]
dwmapi.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]


class LASTINPUTINFO(ctypes.Structure):
    _fields_ = [("cbSize", wt.UINT), ("dwTime", wt.DWORD)]


class ITaskbarList(IUnknown):
    _iid_ = GUID("{56FDF342-FD6D-11d0-958A-006097C9A090}")
    _methods_ = [COMMETHOD([], HRESULT, "HrInit"),
                 COMMETHOD([], HRESULT, "AddTab", (["in"], wt.HWND, "hwnd")),
                 COMMETHOD([], HRESULT, "DeleteTab", (["in"], wt.HWND, "hwnd")),
                 COMMETHOD([], HRESULT, "ActivateTab", (["in"], wt.HWND, "hwnd")),
                 COMMETHOD([], HRESULT, "SetActiveAlt", (["in"], wt.HWND, "hwnd"))]


def log(msg):
    with open(EVENTS, "a", encoding="utf-8") as f:
        f.write(f"{time.time():.3f} MULTIVY  {msg}\n")


# ---------------------------------------------------------------- the job (what belongs to the instance)

class IO_COUNTERS(ctypes.Structure):
    _fields_ = [(n, ctypes.c_ulonglong) for n in ("r", "w", "o", "rb", "wb", "ob")]


class JOBOBJECT_BASIC_LIMIT_INFORMATION(ctypes.Structure):
    _fields_ = [("PerProcessUserTimeLimit", ctypes.c_longlong), ("PerJobUserTimeLimit", ctypes.c_longlong),
                ("LimitFlags", wt.DWORD), ("MinimumWorkingSetSize", ctypes.c_size_t),
                ("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", wt.DWORD),
                ("Affinity", ctypes.c_size_t), ("PriorityClass", wt.DWORD), ("SchedulingClass", wt.DWORD)]


class JOBOBJECT_EXTENDED_LIMIT_INFORMATION(ctypes.Structure):
    _fields_ = [("Basic", JOBOBJECT_BASIC_LIMIT_INFORMATION), ("Io", IO_COUNTERS),
                ("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
                ("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]


JOB = kernel32.CreateJobObjectW(None, None)
_lim = JOBOBJECT_EXTENDED_LIMIT_INFORMATION()
_lim.Basic.LimitFlags = 0x2000                       # KILL_ON_JOB_CLOSE: the instance ends with Multivy
kernel32.SetInformationJobObject(JOB, 9, ctypes.byref(_lim), ctypes.sizeof(_lim))
_in_job = {}


def in_job(pid):
    if pid not in _in_job:
        h = kernel32.OpenProcess(0x1000, False, pid)
        res = wt.BOOL(False)
        if h:
            kernel32.IsProcessInJob(h, JOB, ctypes.byref(res))
            kernel32.CloseHandle(h)
        _in_job[pid] = bool(res.value)
    return _in_job[pid]


def launch(args):
    si = multivy.STARTUPINFOW()
    si.cb = ctypes.sizeof(si)
    pi = multivy.PROCESS_INFORMATION()
    buf = ctypes.create_unicode_buffer(subprocess.list2cmdline(args))
    env = ctypes.create_unicode_buffer(multivy.clean_environment())
    if not multivy.kernel32.CreateProcessW(None, buf, None, None, False, 0x4 | 0x400, env, None,   # SUSPENDED | UNICODE_ENV
                                           ctypes.byref(si), ctypes.byref(pi)):
        raise ctypes.WinError(ctypes.get_last_error())
    if not kernel32.AssignProcessToJobObject(JOB, H(pi.hProcess)):
        log(f"job assignment failed: {ctypes.get_last_error()}")
    kernel32.ResumeThread(H(pi.hThread))
    kernel32.CloseHandle(H(pi.hThread))
    kernel32.CloseHandle(H(pi.hProcess))
    return pi.dwProcessId


# ---------------------------------------------------------------- windows

def pid_of(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def text(hwnd):
    c, t = ctypes.create_unicode_buffer(128), ctypes.create_unicode_buffer(128)
    user32.GetClassNameW(hwnd, c, 128)
    user32.GetWindowTextW(hwnd, t, 128)
    return f"{c.value} \"{t.value[:50]}\""


def frame(hwnd):
    r = wt.RECT()
    if dwmapi.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r)) != 0:
        user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r


def place(hwnd, l, t, r, b):
    """Move a window so its visible frame is (l, t, r, b)."""
    wr, fb = wt.RECT(), frame(hwnd)
    user32.GetWindowRect(hwnd, ctypes.byref(wr))
    user32.SetWindowPos(hwnd, None, l - (fb.left - wr.left), t - (fb.top - wr.top),
                        (r - l) + (fb.left - wr.left) + (wr.right - fb.right),
                        (b - t) + (fb.top - wr.top) + (wr.bottom - fb.bottom), 0x4 | 0x10)


def instance_windows():
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd) and in_job(pid_of(hwnd)):
            fb = frame(hwnd)
            if fb.right - fb.left > 1 and fb.bottom - fb.top > 1:
                found.append(hwnd)
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found


WORK = wt.RECT()
user32.SystemParametersInfoW(0x30, 0, ctypes.byref(WORK), 0)
AREA = (WORK.left, WORK.top, (WORK.left + WORK.right) // 2, WORK.bottom)     # the left half is Multivy's


def in_area(x, y):
    return AREA[0] <= x < AREA[2] and AREA[1] <= y < AREA[3]


# ---------------------------------------------------------------- the guard

class Guard:
    history = []            # the user's foreground windows outside the instance, latest last
    steals = 0
    returned = 0
    allowed = 0
    busy = False
    last_fg_mine = False
    methods = {}


G = Guard()
TB = None


class MSLLHOOKSTRUCT(ctypes.Structure):
    _fields_ = [("pt", wt.POINT), ("mouseData", wt.DWORD), ("flags", wt.DWORD), ("time", wt.DWORD),
                ("dwExtraInfo", ctypes.c_size_t)]


HOOKPROC = ctypes.WINFUNCTYPE(ctypes.c_ssize_t, ctypes.c_int, wt.WPARAM, wt.LPARAM)
user32.SetWindowsHookExW.restype = H
user32.SetWindowsHookExW.argtypes = [ctypes.c_int, HOOKPROC, H, wt.DWORD]
user32.CallNextHookEx.restype = ctypes.c_ssize_t
user32.CallNextHookEx.argtypes = [H, ctypes.c_int, wt.WPARAM, wt.LPARAM]
user32.WindowFromPoint.restype = wt.HWND
user32.WindowFromPoint.argtypes = [wt.POINT]
LAST_CLICK = [0, None, False]      # tick, root window, is it the instance's


def click_watcher():
    """A low-level mouse hook on its own thread: which window did you last press a button on."""
    def proc(code, wp, lp):
        if code == 0 and wp in (0x201, 0x204, 0x207):          # L/R/M button down
            info = ctypes.cast(lp, ctypes.POINTER(MSLLHOOKSTRUCT)).contents
            root = user32.GetAncestor(user32.WindowFromPoint(info.pt), 2)
            LAST_CLICK[:] = [kernel32.GetTickCount(), root, bool(root) and in_job(pid_of(root))]
        return user32.CallNextHookEx(None, code, wp, lp)
    hook_proc = HOOKPROC(proc)
    user32.SetWindowsHookExW(14, hook_proc, kernel32.GetModuleHandleW(None), 0)    # WH_MOUSE_LL
    msg = wt.MSG()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        pass


def user_intended():
    now = kernel32.GetTickCount()
    since_click = now - LAST_CLICK[0]
    if since_click < 1000 and LAST_CLICK[2]:
        return True, f"you clicked an instance window {since_click} ms ago"
    li = LASTINPUTINFO(ctypes.sizeof(LASTINPUTINFO))
    user32.GetLastInputInfo(ctypes.byref(li))
    idle = now - li.dwTime
    if idle < 700 and any(user32.GetAsyncKeyState(vk) & 0x8000 for vk in (0x12, 0x5B, 0x5C)):
        return True, "Alt/Win held (Alt+Tab, Start)"
    if since_click < 1000:
        return False, f"your last click ({since_click} ms ago) was on your side"
    last = f"{since_click / 1000:.0f} s ago" if LAST_CLICK[0] else "never"
    return False, f"last click {last}, last input {idle} ms ago"


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wt.WORD), ("wScan", wt.WORD), ("dwFlags", wt.DWORD), ("time", wt.DWORD),
                ("dwExtraInfo", ctypes.c_size_t)]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wt.LONG), ("dy", wt.LONG), ("mouseData", wt.DWORD), ("dwFlags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_size_t)]


class _INPUTU(ctypes.Union):
    _fields_ = [("ki", KEYBDINPUT), ("mi", MOUSEINPUT)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", wt.DWORD), ("u", _INPUTU)]


VK_F24, HOTKEY_ID = 0x87, 0xB0B
user32.PeekMessageW.argtypes = [ctypes.POINTER(wt.MSG), wt.HWND, wt.UINT, wt.UINT, wt.UINT]
user32.SwitchToThisWindow.argtypes = [wt.HWND, wt.BOOL]
user32.IsWindow.argtypes = [wt.HWND]
user32.SendInput.argtypes = [wt.UINT, ctypes.c_void_p, ctypes.c_int]


def earn_foreground():
    """Multivy's own hotkey (F24, which no keyboard has), pressed by Multivy: the process that receives the last
    input event may set the foreground. The hotkey is consumed, so no app sees the key."""
    keys = (INPUT * 2)(INPUT(1, _INPUTU(ki=KEYBDINPUT(VK_F24, 0, 0, 0, 0))),
                       INPUT(1, _INPUTU(ki=KEYBDINPUT(VK_F24, 0, 2, 0, 0))))
    user32.SendInput(2, keys, ctypes.sizeof(INPUT))
    msg, end = wt.MSG(), time.perf_counter() + 0.25
    while time.perf_counter() < end:
        if user32.PeekMessageW(ctypes.byref(msg), None, 0x0312, 0x0312, 1):    # WM_HOTKEY, PM_REMOVE
            return True
        time.sleep(0.002)
    return False


def fg_is(target):
    return user32.GetForegroundWindow() == target


def give_back(target):
    """Returns the method that worked, or None."""
    fg = user32.GetForegroundWindow()
    tid = user32.GetWindowThreadProcessId(fg, None)
    me = kernel32.GetCurrentThreadId()
    user32.AttachThreadInput(me, tid, True)
    user32.SetForegroundWindow(target)
    user32.AttachThreadInput(me, tid, False)
    if fg_is(target):
        return "attach"
    if earn_foreground():
        user32.SetForegroundWindow(target)
        if fg_is(target):
            return "hotkey"
    user32.SwitchToThisWindow(target, True)
    time.sleep(0.02)
    if fg_is(target):
        return "switch"
    return None


def cloaked(h):
    c = wt.DWORD()
    dwmapi.DwmGetWindowAttribute(h, 14, ctypes.byref(c), 4)     # DWMWA_CLOAKED: e.g. hidden UWP frames
    return bool(c.value)


def yours(h):
    return h and user32.IsWindow(h) and user32.IsWindowVisible(h) and not cloaked(h) and not in_job(pid_of(h))


SHELL = ("Shell_TrayWnd", "Shell_SecondaryTrayWnd", "Progman", "WorkerW")


def your_window():
    """The window you last used outside the instance that still exists; else your top window outside the area."""
    for h in reversed(G.history):
        if yours(h):
            return h
    found = []

    def cb(h, _):
        if yours(h) and not text(h).startswith(SHELL):
            fb = frame(h)
            if fb.right - fb.left > 100 and not in_area((fb.left + fb.right) // 2, (fb.top + fb.bottom) // 2):
                found.append(h)
                return False
        return True
    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found[0] if found else None


def contain(hwnd, why):
    fb = frame(hwnd)
    l, t, r, b = AREA
    if fb.left >= l and fb.top >= t and fb.right <= r and fb.bottom <= b:
        return
    w, h = min(fb.right - fb.left, r - l), min(fb.bottom - fb.top, b - t)
    x, y = l + (r - l - w) // 2, t + (b - t - h) // 2
    before = (fb.left, fb.top, fb.right, fb.bottom)
    place(hwnd, x, y, x + w, y + h)
    log(f"MOVED into the area ({why}): {text(hwnd)} {before} -> {(x, y, x + w, y + h)}")


def on_event(hook, event, hwnd, id_object, id_child, thread, ms):
    try:
        if not hwnd or id_object != 0:
            return
        if user32.GetAncestor(hwnd, 2) != hwnd:      # GA_ROOT: top-level windows only
            return
        pid = pid_of(hwnd)
        mine = in_job(pid)
        if event == 0x0003:                          # EVENT_SYSTEM_FOREGROUND
            delay = kernel32.GetTickCount() - ms
            if not mine:
                G.last_fg_mine = False
                if not G.history or G.history[-1] != hwnd:
                    G.history = (G.history + [hwnd])[-20:]
                return
            ok, why = user_intended()
            if ok or G.last_fg_mine:
                G.allowed += 1
                G.last_fg_mine = True
                log(f"foreground -> instance {text(hwnd)}: allowed ({why if ok else 'the instance already had it'})")
                return
            if G.busy:
                log(f"  (during give-back) {text(hwnd)} took the foreground")
                return
            G.busy = True
            try:
                target, t, method = your_window(), time.perf_counter(), None
                if not in_job(pid_of(user32.GetForegroundWindow())):
                    log(f"  ({text(hwnd)} had the foreground only briefly; it's already back with you)")
                    return
                for _ in range(3):
                    if not target or not in_job(pid_of(user32.GetForegroundWindow())):
                        break
                    method = give_back(target)
                G.steals += 1
                G.returned += bool(method)
                G.methods[method] = G.methods.get(method, 0) + 1
                where = ("given back to " + text(target)) if method else ("NOT given back (to " + (text(target) if target else "nothing") + ")")
                log(f"STEAL  {text(hwnd)} took the foreground ({why}); seen after {delay} ms, {where}"
                    f" in {(time.perf_counter() - t) * 1000:.0f} ms" + (f" [{method}]" if method else ""))

                def later(target=target):
                    fg = user32.GetForegroundWindow()
                    state = "yours" if fg == target else "INSTANCE" if in_job(pid_of(fg)) else "another window"
                    log(f"  300 ms later the foreground is {state}: {text(fg)}")
                threading.Timer(0.3, later).start()
            finally:
                G.busy = False
            return
        if event == 0x8002 and mine:                 # EVENT_OBJECT_SHOW
            if TB:
                TB.DeleteTab(hwnd)
            contain(hwnd, "new window")
    except Exception as e:
        log(f"guard error {e!r}")


# ---------------------------------------------------------------- the run

def scenario(main_tid):
    t0 = time.time()
    log(f"area (left half) {AREA}; running as {os.path.basename(sys.executable)}, parent pid {os.getppid()}; starting VS Code in the instance")
    launch([CODE, "--user-data-dir", PROFILE, "--new-window", r"C:\Dev\Multivy"])
    vs = ex = None
    while time.time() - t0 < 60 and not vs:
        for h in instance_windows():
            c = text(h)
            if c.startswith("Chrome_WidgetWin_1") and "Visual Studio Code" in c:
                vs = vs or h
            if c.startswith("CabinetWClass"):
                ex = ex or h
        time.sleep(0.3)
    l, t, r, b = AREA
    split = t + (b - t) * 62 // 100
    if vs:
        user32.ShowWindow(vs, 9)
        place(vs, l, t, r, split)
    if ex:
        place(ex, l, split, r, b)
    log(f"placed VS Code {vs and hex(vs)} and File Explorer {ex and hex(ex)} in the left half")
    if not vs:
        log("VS Code didn't appear; ending")
        user32.PostThreadMessageW(main_tid, 0x0012, 0, 0)
        return
    log(f"--- {SETTLE:.0f} s to settle: watch your video on the right")
    time.sleep(SETTLE)
    p = launch([sys.executable, os.path.join(HERE, "provoke.py"), str(vs), CODE, PROFILE, EVENTS, str(GAP)])
    log(f"--- the instance starts misbehaving (pid {p}): 7 provocations, {GAP} s apart")
    time.sleep(7 * GAP + 2)
    log(f"--- free part, {FREE:.0f} s: click into VS Code / File Explorer on the left, type, go back to the video")
    time.sleep(FREE)
    log(f"--- end: {G.steals} steal(s), {G.returned} given back {G.methods}, {G.allowed} allowed foreground change(s)")
    for h in instance_windows():
        user32.PostMessageW(h, 0x0010, 0, 0)
    time.sleep(4)
    user32.PostThreadMessageW(main_tid, 0x0012, 0, 0)   # WM_QUIT


if __name__ == "__main__":
    TB = comtypes.client.CreateObject(GUID("{56FDF344-FD6D-11d0-958A-006097C9A090}"), interface=ITaskbarList)
    TB.HrInit()
    G.history = [user32.GetForegroundWindow()]
    if not user32.RegisterHotKey(None, HOTKEY_ID, 0x4000, VK_F24):
        log(f"F24 hotkey not registered: {ctypes.get_last_error()}")
    proc = WINEVENTPROC(on_event)
    h1 = user32.SetWinEventHook(0x0003, 0x0003, None, proc, 0, 0, 0x0002)   # foreground; OUTOFCONTEXT|SKIPOWNPROCESS
    h2 = user32.SetWinEventHook(0x8002, 0x8002, None, proc, 0, 0, 0x0002)   # show
    threading.Thread(target=click_watcher, daemon=True).start()
    threading.Thread(target=scenario, args=(kernel32.GetCurrentThreadId(),), daemon=True).start()
    msg = wt.MSG()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))
    kernel32.CloseHandle(JOB)       # ends anything left in the instance
    lines = sorted(open(EVENTS, encoding="utf-8").read().splitlines())
    start = float(lines[0].split()[0])
    with open(os.path.join(OUT, "result.txt"), "w", encoding="utf-8") as f:
        for line in lines:
            ts, rest = line.split(" ", 1)
            f.write(f"{float(ts) - start:7.2f}  {rest}\n")
