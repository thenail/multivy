"""R1: glue an instance's windows to a Multivy view in another process.

    python r1_glue.py [interactive-seconds]

A stand-in for Multivy's instance window (the "view", a plain window in a process of its own, as the UI is)
and a keeper (this process, as the host is). VS Code (its own profile) and Character Map run in a job and
are kept over the view's content area: they follow it when it moves or is resized, come to the front with it,
and hide with it when it is minimized. Nothing here re-parents or owns another app's window.

The automatic part moves, resizes, activates and minimizes the view and measures how long the apps take
to follow. Then the user can drag and snap the view for a while.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import threading
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
dwmapi = ctypes.WinDLL("dwmapi")
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

H = wt.HANDLE
LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
WINEVENTPROC = ctypes.WINFUNCTYPE(None, H, wt.DWORD, wt.HWND, wt.LONG, wt.LONG, wt.DWORD, wt.DWORD)
WNDENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

for name, res, args in [
    ("DefWindowProcW", LRESULT, [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]),
    ("CreateWindowExW", wt.HWND, [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int,
                                  ctypes.c_int, ctypes.c_int, wt.HWND, H, H, ctypes.c_void_p]),
    ("SetWinEventHook", H, [wt.DWORD, wt.DWORD, H, WINEVENTPROC, wt.DWORD, wt.DWORD, wt.DWORD]),
    ("GetWindowThreadProcessId", wt.DWORD, [wt.HWND, ctypes.POINTER(wt.DWORD)]),
    ("SetWindowPos", wt.BOOL, [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]),
    ("BeginDeferWindowPos", H, [ctypes.c_int]),
    ("DeferWindowPos", H, [H, wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]),
    ("EndDeferWindowPos", wt.BOOL, [H]),
    ("GetWindowRect", wt.BOOL, [wt.HWND, ctypes.POINTER(wt.RECT)]),
    ("GetClientRect", wt.BOOL, [wt.HWND, ctypes.POINTER(wt.RECT)]),
    ("ClientToScreen", wt.BOOL, [wt.HWND, ctypes.POINTER(wt.POINT)]),
    ("ShowWindow", wt.BOOL, [wt.HWND, ctypes.c_int]),
    ("IsWindowVisible", wt.BOOL, [wt.HWND]),
    ("IsIconic", wt.BOOL, [wt.HWND]),
    ("IsZoomed", wt.BOOL, [wt.HWND]),
    ("GetWindow", wt.HWND, [wt.HWND, wt.UINT]),
    ("GetAncestor", wt.HWND, [wt.HWND, wt.UINT]),
    ("GetForegroundWindow", wt.HWND, []),
    ("SetForegroundWindow", wt.BOOL, [wt.HWND]),
    ("EnumWindows", wt.BOOL, [WNDENUMPROC, wt.LPARAM]),
    ("GetClassNameW", ctypes.c_int, [wt.HWND, wt.LPWSTR, ctypes.c_int]),
    ("GetWindowTextW", ctypes.c_int, [wt.HWND, wt.LPWSTR, ctypes.c_int]),
    ("FindWindowW", wt.HWND, [wt.LPCWSTR, wt.LPCWSTR]),
    ("PostMessageW", wt.BOOL, [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]),
    ("SystemParametersInfoW", wt.BOOL, [wt.UINT, wt.UINT, ctypes.c_void_p, wt.UINT]),
    ("BeginPaint", wt.HDC, [wt.HWND, ctypes.c_void_p]),
    ("EndPaint", wt.BOOL, [wt.HWND, ctypes.c_void_p]),
    ("FillRect", ctypes.c_int, [wt.HDC, ctypes.POINTER(wt.RECT), H]),
    ("DrawTextW", ctypes.c_int, [wt.HDC, wt.LPCWSTR, ctypes.c_int, ctypes.POINTER(wt.RECT), wt.UINT]),
    ("PostThreadMessageW", wt.BOOL, [wt.DWORD, wt.UINT, wt.WPARAM, wt.LPARAM]),
    ("GetWindowLongPtrW", ctypes.c_ssize_t, [wt.HWND, ctypes.c_int]),
    ("SetWindowLongPtrW", ctypes.c_ssize_t, [wt.HWND, ctypes.c_int, ctypes.c_ssize_t]),
]:
    f = getattr(user32, name)
    f.restype, f.argtypes = res, args
gdi32.CreateSolidBrush.restype = H
gdi32.SetBkMode.argtypes = [wt.HDC, ctypes.c_int]
gdi32.SetTextColor.argtypes = [wt.HDC, wt.DWORD]
dwmapi.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]
kernel32.CreateJobObjectW.restype = H
kernel32.OpenProcess.restype = H
kernel32.IsProcessInJob.argtypes = [H, H, ctypes.POINTER(wt.BOOL)]
kernel32.AssignProcessToJobObject.argtypes = [H, H]
kernel32.ResumeThread.argtypes = [H]
kernel32.CloseHandle.argtypes = [H]

VIEW_TITLE = "Multivy view (R1 test)"
TASKBAR = 56          # the instance taskbar strip at the bottom of the view, in pixels
HERE = os.path.dirname(os.path.abspath(__file__))
LOG = []
T0 = time.perf_counter()


def log(msg):
    line = f"{time.perf_counter() - T0:7.2f}  {msg}"
    LOG.append(line)
    print(line, flush=True)


# ---------------------------------------------------------------- the view (its own process)

class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [("cbSize", wt.UINT), ("style", wt.UINT), ("lpfnWndProc", WNDPROC), ("cbClsExtra", ctypes.c_int),
                ("cbWndExtra", ctypes.c_int), ("hInstance", H), ("hIcon", H), ("hCursor", H), ("hbrBackground", H),
                ("lpszMenuName", wt.LPCWSTR), ("lpszClassName", wt.LPCWSTR), ("hIconSm", H)]


def run_view():
    content = gdi32.CreateSolidBrush(0x00302824)
    strip = gdi32.CreateSolidBrush(0x00453c36)

    def proc(hwnd, msg, wp, lp):
        if msg == 0x000F:                                   # WM_PAINT
            ps = (ctypes.c_byte * 72)()
            hdc = user32.BeginPaint(hwnd, ps)
            rc = wt.RECT()
            user32.GetClientRect(hwnd, ctypes.byref(rc))
            bar = wt.RECT(rc.left, rc.bottom - TASKBAR, rc.right, rc.bottom)
            rc.bottom -= TASKBAR
            user32.FillRect(hdc, ctypes.byref(rc), content)
            user32.FillRect(hdc, ctypes.byref(bar), strip)
            gdi32.SetBkMode(hdc, 1)
            gdi32.SetTextColor(hdc, 0x00D0D0D0)
            user32.DrawTextW(hdc, "  the instance's taskbar would be here", -1, ctypes.byref(bar), 0x24)
            user32.EndPaint(hwnd, ps)
            return 0
        if msg == 0x0014:                                   # WM_ERASEBKGND
            return 1
        if msg == 0x0002:                                   # WM_DESTROY
            user32.PostQuitMessage(0)
            return 0
        return user32.DefWindowProcW(hwnd, msg, wp, lp)

    wndproc = WNDPROC(proc)
    wc = WNDCLASSEXW(ctypes.sizeof(WNDCLASSEXW), 3, wndproc, 0, 0, kernel32.GetModuleHandleW(None), None,
                     user32.LoadCursorW(None, ctypes.c_void_p(32512)), None, None, "MultivyR1View", None)
    user32.RegisterClassExW(ctypes.byref(wc))
    work = wt.RECT()
    user32.SystemParametersInfoW(0x30, 0, ctypes.byref(work), 0)
    w, h = 1700, 1150
    hwnd = user32.CreateWindowExW(0, "MultivyR1View", VIEW_TITLE, 0x10CF0000, work.left + 120, work.top + 120, w, h,
                                  None, None, None, None)
    msg = wt.MSG()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))


# ---------------------------------------------------------------- the keeper (this process)

def rect_of(r):
    return (r.left, r.top, r.right, r.bottom)


def frame(hwnd):
    r = wt.RECT()
    if dwmapi.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r)) != 0:
        user32.GetWindowRect(hwnd, ctypes.byref(r))
    return rect_of(r)


def window_rect(hwnd):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return rect_of(r)


def class_name(hwnd):
    b = ctypes.create_unicode_buffer(128)
    user32.GetClassNameW(hwnd, b, 128)
    return b.value


def pid_of(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def fit_inside(f, area):
    w, h = min(f[2] - f[0], area[2] - area[0]), min(f[3] - f[1], area[3] - area[1])
    left = max(area[0], min(f[0], area[2] - w))
    top = max(area[1], min(f[1], area[3] - h))
    return (left, top, left + w, top + h)


def window_for(hwnd, target_frame):
    """The window rectangle that puts this window's visible frame at target_frame (Core's WindowRectFor)."""
    wr, fr = window_rect(hwnd), frame(hwnd)
    b = (fr[0] - wr[0], fr[1] - wr[1], wr[2] - fr[2], wr[3] - fr[3])
    return (target_frame[0] - b[0], target_frame[1] - b[1], target_frame[2] + b[2], target_frame[3] + b[3])


class Keeper:
    def __init__(self):
        self.job = kernel32.CreateJobObjectW(None, None)
        self.view = None
        self.view_pid = 0
        self.area = None
        self.in_job = {}
        self.windows = []          # the instance's top-level windows, as placed
        self.hidden = False
        self.follow_ms = []        # event to done, per follow
        self.raise_ms = []

    def owns(self, hwnd):
        pid = pid_of(hwnd)
        if pid not in self.in_job:
            h = kernel32.OpenProcess(0x1000, False, pid)
            r = wt.BOOL(False)
            if h:
                kernel32.IsProcessInJob(h, self.job, ctypes.byref(r))
                kernel32.CloseHandle(h)
            self.in_job[pid] = bool(r.value)
        return self.in_job[pid]

    def launch(self, args):
        sys.path.insert(0, HERE)
        import multivy
        si = multivy.STARTUPINFOW()
        si.cb = ctypes.sizeof(si)
        pi = multivy.PROCESS_INFORMATION()
        buf = ctypes.create_unicode_buffer(subprocess.list2cmdline(args))
        env = ctypes.create_unicode_buffer(multivy.clean_environment())
        if not multivy.kernel32.CreateProcessW(None, buf, None, None, False, 0x4 | 0x400, env, None,
                                               ctypes.byref(si), ctypes.byref(pi)):
            raise ctypes.WinError(ctypes.get_last_error())
        kernel32.AssignProcessToJobObject(self.job, H(pi.hProcess))
        kernel32.ResumeThread(H(pi.hThread))
        return pi.dwProcessId

    def claim(self, hwnd):
        """Marks an instance window as a tool window: off the taskbar and Alt+Tab, and - the signal every window
        manager already respects - not an app window to arrange."""
        ex = user32.GetWindowLongPtrW(hwnd, -20)
        new = (ex | 0x80) & ~0x40000                        # + WS_EX_TOOLWINDOW, - WS_EX_APPWINDOW
        if new != ex:
            user32.SetWindowLongPtrW(hwnd, -20, new)
            user32.SetWindowPos(hwnd, None, 0, 0, 0, 0, 0x1 | 0x2 | 0x4 | 0x10 | 0x20)   # FRAMECHANGED
            log(f"claimed {class_name(hwnd)} {hwnd:#x} as a tool window")

    def view_area(self):
        rc, p = wt.RECT(), wt.POINT(0, 0)
        user32.GetClientRect(self.view, ctypes.byref(rc))
        user32.ClientToScreen(self.view, ctypes.byref(p))
        return (p.x, p.y, p.x + rc.right, p.y + rc.bottom - TASKBAR)

    def instance_windows(self):
        found = []

        def cb(h, _):
            if user32.IsWindowVisible(h) and self.owns(h):
                f = frame(h)
                if f[2] - f[0] > 1 and f[3] - f[1] > 1:
                    found.append(h)
            return True
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        return found                                        # top of the z-order first

    def place_all(self, targets, flags=0x4 | 0x10):
        """targets: [(hwnd, frame)] -> one DeferWindowPos batch."""
        hdwp = user32.BeginDeferWindowPos(len(targets))
        for hwnd, f in targets:
            wr = window_for(hwnd, f)
            hdwp = user32.DeferWindowPos(hdwp, hwnd, None, wr[0], wr[1], wr[2] - wr[0], wr[3] - wr[1], flags)
            if not hdwp:
                break
        if hdwp:
            user32.EndDeferWindowPos(hdwp)

    def follow(self, event_tick):
        new = self.view_area()
        old = self.area
        if old == new or self.hidden:
            return
        self.area = new
        dx, dy = new[0] - old[0], new[1] - old[1]
        targets = []
        for h in self.instance_windows():
            f = frame(h)
            moved = (f[0] + dx, f[1] + dy, f[2] + dx, f[3] + dy)
            if user32.IsZoomed(h):
                moved = new
            targets.append((h, fit_inside(moved, new)))
        self.place_all(targets)
        self.follow_ms.append(kernel32.GetTickCount() - event_tick)

    def raise_group(self, event_tick):
        """The view came to the front: its apps go directly above it, keeping their own order."""
        wins = self.instance_windows()
        if not wins:
            return
        above = user32.GetWindow(self.view, 3)              # GW_HWNDPREV: what is just above the view
        insert_after = above if above and above not in wins else wt.HWND(0)   # HWND_TOP
        hdwp = user32.BeginDeferWindowPos(len(wins))
        for h in reversed(wins):                             # bottom one first, each placed above the last
            hdwp = user32.DeferWindowPos(hdwp, h, insert_after, 0, 0, 0, 0, 0x1 | 0x2 | 0x10)   # NOSIZE|NOMOVE|NOACTIVATE
        user32.EndDeferWindowPos(hdwp)
        self.raise_ms.append(kernel32.GetTickCount() - event_tick)

    def on_event(self, hook, event, hwnd, obj, child, thread, tick):
        try:
            if obj != 0 or not hwnd:
                return
            if hwnd == self.view:
                if event == 0x800B and not user32.IsIconic(hwnd):   # LOCATIONCHANGE
                    self.follow(tick)
                elif event == 0x0003:                                # FOREGROUND
                    self.raise_group(tick)
                elif event == 0x0016:                                # MINIMIZESTART
                    # Hidden with their place in the view remembered, as offsets from its corner.
                    self.hidden = True
                    self.windows = []
                    for h in reversed(self.instance_windows()):
                        f = frame(h)
                        self.windows.append((h, (f[0] - self.area[0], f[1] - self.area[1], f[2] - self.area[0], f[3] - self.area[1])))
                        user32.ShowWindow(h, 0)
                    log("view minimized: instance windows hidden")
                elif event == 0x0017:                                # MINIMIZEEND
                    self.hidden = False
                    self.area = a = self.view_area()
                    targets = []
                    for h, r in self.windows:
                        user32.ShowWindow(h, 8)                     # SW_SHOWNA, bottom one first
                        targets.append((h, fit_inside((a[0] + r[0], a[1] + r[1], a[0] + r[2], a[1] + r[3]), a)))
                    self.place_all(targets)
                    log("view restored: instance windows shown in their places")
            elif event == 0x8002 and user32.GetAncestor(hwnd, 2) == hwnd and self.owns(hwnd) and self.area:
                self.claim(hwnd)
                f = frame(hwnd)
                if not (f[0] >= self.area[0] and f[1] >= self.area[1] and f[2] <= self.area[2] and f[3] <= self.area[3]):
                    self.place_all([(hwnd, fit_inside(f, self.area))])
        except Exception as e:
            log(f"keeper error {e!r}")


def wait_for(cond, seconds):
    end = time.time() + seconds
    while time.time() < end:
        r = cond()
        if r:
            return r
        time.sleep(0.05)
    return None


def measure_follow(k, vs, move):
    """Moves the view by `move` and times how long VS Code's frame takes to land where it should."""
    before = frame(vs)
    wr = window_rect(k.view)
    t = time.perf_counter()
    user32.SetWindowPos(k.view, None, wr[0] + move[0], wr[1] + move[1], 0, 0, 0x1 | 0x4 | 0x10)
    expect = (before[0] + move[0], before[1] + move[1])
    while time.perf_counter() - t < 1.0:
        f = frame(vs)
        if (f[0], f[1]) == expect:
            return (time.perf_counter() - t) * 1000
        time.sleep(0.001)
    return None


def automatic(k, vs, cm, main_tid, interactive):
    try:
        time.sleep(3)
        # 0. left alone? Another window manager may still be arranging them.
        log(f"STABLE after 3 s: VS Code fills the area: {frame(vs) == k.area} (VS Code {frame(vs)}, area {k.area})")
        sys.path.insert(0, HERE)
        import driver
        driver.capture_window(vs, os.path.join(HERE, "out", "r1-vscode-toolwindow.png"))
        # 1. a drag: 60 steps of 12 px, one per 16 ms
        lags = []
        for i in range(60):
            lag = measure_follow(k, vs, (12, 4) if i < 30 else (-12, -4))
            lags.append(lag)
            time.sleep(0.016)
        ok = [x for x in lags if x is not None]
        log(f"DRAG  60 steps: VS Code followed {len(ok)}/60, lag median {sorted(ok)[len(ok)//2]:.0f} ms, "
            f"max {max(ok):.0f} ms" if ok else "DRAG  VS Code never followed")
        time.sleep(1)

        # 2. resize the view smaller: windows fit inside
        wr = window_rect(k.view)
        user32.SetWindowPos(k.view, None, 0, 0, (wr[2] - wr[0]) * 2 // 3, (wr[3] - wr[1]) * 2 // 3, 0x2 | 0x4 | 0x10)
        time.sleep(0.6)
        inside = all(fit_inside(frame(h), k.area) == frame(h) for h in (vs, cm))
        log(f"RESIZE view to 2/3: both windows inside the area: {inside} (area {k.area}, VS Code {frame(vs)})")
        user32.SetWindowPos(k.view, None, 0, 0, wr[2] - wr[0], wr[3] - wr[1], 0x2 | 0x4 | 0x10)
        time.sleep(0.6)

        # 3. something else to the front, then the view: are the apps directly above it?
        others = []

        def cb(h, _):
            t = ctypes.create_unicode_buffer(64)
            user32.GetWindowTextW(h, t, 64)
            if (user32.IsWindowVisible(h) and t.value and h != k.view and not k.owns(h)
                    and class_name(h) not in ("Shell_TrayWnd", "Progman", "WorkerW")):
                others.append(h)
            return True
        user32.EnumWindows(WNDENUMPROC(cb), 0)
        if others:
            user32.SetForegroundWindow(others[0])
            time.sleep(0.5)
        k.raise_ms.clear()
        user32.SetForegroundWindow(k.view)
        time.sleep(0.5)
        order, h = [], user32.GetWindow(k.view, 3)
        while h and len(order) < 6:
            if user32.IsWindowVisible(h):
                order.append(h)
            h = user32.GetWindow(h, 3)
        log(f"ACTIVATE view: raised in {k.raise_ms} ms; just above the view: "
            f"{[class_name(x) for x in order[:3]]} (VS Code and Character Map expected first)")

        # 4. minimize and restore
        user32.ShowWindow(k.view, 6)
        time.sleep(1)
        log(f"MINIMIZE: VS Code visible={bool(user32.IsWindowVisible(vs))}, Character Map visible={bool(user32.IsWindowVisible(cm))}")
        user32.ShowWindow(k.view, 9)
        time.sleep(1)
        log(f"RESTORE: VS Code visible={bool(user32.IsWindowVisible(vs))} at {frame(vs)}, area {k.area}")

        # 5. maximize the view: VS Code, maximized-in-area, fills the new area
        user32.ShowWindow(k.view, 3)
        time.sleep(1)
        log(f"MAXIMIZE view: area {k.area}, VS Code {frame(vs)}")
        user32.ShowWindow(k.view, 9)
        time.sleep(1)

        k.follow_ms.clear()
        log(f"--- your turn for {interactive} s: drag the view by its title bar, snap it (Win+arrows or drag to an "
            f"edge), resize it, click VS Code, click another app and then the view")
        time.sleep(interactive)
        if k.follow_ms:
            s = sorted(k.follow_ms)
            log(f"during your part: {len(s)} follows, event-to-placed median {s[len(s)//2]} ms, 95% {s[int(len(s)*0.95)]} ms, max {s[-1]} ms")
    except Exception as e:
        log(f"script error {e!r}")
    finally:
        user32.PostThreadMessageW(main_tid, 0x0012, 0, 0)


def main():
    interactive = int(sys.argv[1]) if len(sys.argv) > 1 else 60
    k = Keeper()
    view_proc = subprocess.Popen([sys.executable, os.path.abspath(__file__), "--view"])
    k.view = wait_for(lambda: user32.FindWindowW("MultivyR1View", VIEW_TITLE), 10)
    k.view_pid = view_proc.pid
    k.area = k.view_area()
    log(f"view {k.view:#x} (pid {view_proc.pid}), content area {k.area}")

    profile = r"C:\Users\krist\AppData\Local\Temp\claude\d6d5f6375fe6fe1a\e85b0a48-15a9-4280-9510-43a366346ad1\scratchpad\vscode-multivy"
    code = os.path.expandvars(r"%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe")
    k.launch([code, "--user-data-dir", profile, "--new-window", r"C:\Dev\Multivy"])
    k.launch([r"C:\Windows\System32\charmap.exe"])

    proc = WINEVENTPROC(k.on_event)
    hooks = [user32.SetWinEventHook(0x800B, 0x800B, None, proc, view_proc.pid, 0, 0),     # location, the view's process
             user32.SetWinEventHook(0x0003, 0x0003, None, proc, 0, 0, 0),
             user32.SetWinEventHook(0x0016, 0x0017, None, proc, view_proc.pid, 0, 0),
             user32.SetWinEventHook(0x8002, 0x8002, None, proc, 0, 0, 0)]

    def ready():
        vs = cm = None
        for h in k.instance_windows():
            c = class_name(h)
            vs = h if c == "Chrome_WidgetWin_1" and not vs else vs
            cm = h if c == "#32770" and not cm else cm
        return (vs, cm) if vs and cm else None

    # Pump while waiting, so the show events place them.
    found, msg, end = None, wt.MSG(), time.time() + 60
    while not found and time.time() < end:
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):
            user32.DispatchMessageW(ctypes.byref(msg))
        found = ready()
        time.sleep(0.05)
    if not found:
        log("VS Code or Character Map didn't appear")
        return
    vs, cm = found
    k.claim(vs)
    k.claim(cm)
    a = k.area
    user32.ShowWindow(vs, 9)
    k.place_all([(vs, a), (cm, (a[0] + 40, a[1] + 40, a[0] + 40 + (frame(cm)[2] - frame(cm)[0]),
                                a[1] + 40 + (frame(cm)[3] - frame(cm)[1])))])
    user32.SetForegroundWindow(k.view)
    log(f"VS Code {vs:#x} fills the area, Character Map {cm:#x} on top of it")

    threading.Thread(target=automatic, args=(k, vs, cm, kernel32.GetCurrentThreadId(), interactive), daemon=True).start()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))

    for h in k.instance_windows():
        user32.PostMessageW(h, 0x0010, 0, 0)
    time.sleep(3)
    kernel32.CloseHandle(k.job)
    view_proc.kill()
    for h in k.instance_windows():
        pass
    subprocess.run(["taskkill", "/F", "/T", "/PID", str(view_proc.pid)], capture_output=True)
    with open(os.path.join(HERE, "out", "r1.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(LOG) + "\n")


if __name__ == "__main__":
    run_view() if "--view" in sys.argv else main()
