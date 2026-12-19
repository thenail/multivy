"""Doorway test: full interaction with an instance through a window-sized area.

A test window on the user's desktop shows the instance live (PrintWindow composite). Clicking into it switches
the screen to the instance desktop, which shows a screenshot of the user's desktop as its background and the
instance's real windows inside the window's area: real input, real rendering. Clicking outside that area
switches back and replays the click on the user's desktop.

    python doorway.py [interactive-seconds]

A watchdog process switches back to the user's desktop if this script dies. Ctrl+Alt+Home leaves too.
"""
import ctypes
import ctypes.wintypes as wt
import os
import queue
import struct
import subprocess
import sys
import threading
import time
import zlib

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
dwmapi = ctypes.WinDLL("dwmapi")
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))   # physical pixels everywhere

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import multivy  # noqa: E402

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "doorway")
os.makedirs(OUT, exist_ok=True)
INTERACTIVE = float(sys.argv[1]) if len(sys.argv) > 1 else 120

LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
WNDENUMPROC = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [("cbSize", wt.UINT), ("style", wt.UINT), ("lpfnWndProc", WNDPROC), ("cbClsExtra", ctypes.c_int),
                ("cbWndExtra", ctypes.c_int), ("hInstance", wt.HINSTANCE), ("hIcon", wt.HANDLE),
                ("hCursor", wt.HANDLE), ("hbrBackground", wt.HANDLE), ("lpszMenuName", wt.LPCWSTR),
                ("lpszClassName", wt.LPCWSTR), ("hIconSm", wt.HANDLE)]


class PAINTSTRUCT(ctypes.Structure):
    _fields_ = [("hdc", wt.HDC), ("fErase", wt.BOOL), ("rcPaint", wt.RECT), ("fRestore", wt.BOOL),
                ("fIncUpdate", wt.BOOL), ("rgbReserved", ctypes.c_byte * 32)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wt.LONG), ("dy", wt.LONG), ("mouseData", wt.DWORD), ("dwFlags", wt.DWORD),
                ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_size_t)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", wt.DWORD), ("mi", MOUSEINPUT)]


H = wt.HANDLE
user32.DefWindowProcW.restype = LRESULT
user32.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.CreateWindowExW.restype = wt.HWND
user32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_int, ctypes.c_int, wt.HWND, H, H, ctypes.c_void_p]
user32.RegisterClassExW.argtypes = [ctypes.POINTER(WNDCLASSEXW)]
user32.RegisterClassExW.restype = wt.WORD
user32.GetMessageW.argtypes = [ctypes.POINTER(wt.MSG), wt.HWND, wt.UINT, wt.UINT]
user32.TranslateMessage.argtypes = [ctypes.POINTER(wt.MSG)]
user32.DispatchMessageW.argtypes = [ctypes.POINTER(wt.MSG)]
user32.BeginPaint.restype = wt.HDC
user32.BeginPaint.argtypes = [wt.HWND, ctypes.POINTER(PAINTSTRUCT)]
user32.EndPaint.argtypes = [wt.HWND, ctypes.POINTER(PAINTSTRUCT)]
user32.SetTimer.argtypes = [wt.HWND, ctypes.c_size_t, wt.UINT, ctypes.c_void_p]
user32.InvalidateRect.argtypes = [wt.HWND, ctypes.c_void_p, wt.BOOL]
user32.UpdateWindow.argtypes = [wt.HWND]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.GetClientRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.CreateDesktopW.restype = H
user32.CreateDesktopW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ctypes.c_void_p, wt.DWORD, wt.DWORD, ctypes.c_void_p]
user32.OpenDesktopW.restype = H
user32.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
user32.SwitchDesktop.argtypes = [H]
user32.SetThreadDesktop.argtypes = [H]
user32.SendInput.argtypes = [wt.UINT, ctypes.c_void_p, ctypes.c_int]
user32.EnumDesktopWindows.argtypes = [H, WNDENUMPROC, wt.LPARAM]
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.IsZoomed.argtypes = [wt.HWND]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
user32.GetDC.restype = wt.HDC
user32.GetDC.argtypes = [wt.HWND]
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.SetForegroundWindow.argtypes = [wt.HWND]
user32.RegisterHotKey.argtypes = [wt.HWND, ctypes.c_int, wt.UINT, wt.UINT]
user32.DestroyWindow.argtypes = [wt.HWND]
user32.FillRect.argtypes = [wt.HDC, ctypes.POINTER(wt.RECT), H]
user32.LoadCursorW.restype = H
user32.LoadCursorW.argtypes = [H, ctypes.c_void_p]
user32.GetCursorPos.argtypes = [ctypes.POINTER(wt.POINT)]
kernel32.GetModuleHandleW.restype = H
dwmapi.DwmGetWindowAttribute.argtypes = [wt.HWND, wt.DWORD, ctypes.c_void_p, wt.DWORD]
gdi32.CreateCompatibleDC.restype = wt.HDC
gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.CreateCompatibleBitmap.restype = H
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateDIBSection.restype = H
gdi32.CreateDIBSection.argtypes = [wt.HDC, ctypes.c_void_p, wt.UINT, ctypes.POINTER(ctypes.c_void_p), H, wt.DWORD]
gdi32.SelectObject.restype = H
gdi32.SelectObject.argtypes = [wt.HDC, H]
gdi32.DeleteObject.argtypes = [H]
gdi32.DeleteDC.argtypes = [wt.HDC]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.HDC, ctypes.c_int,
                         ctypes.c_int, wt.DWORD]
gdi32.StretchBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.HDC, ctypes.c_int,
                             ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.DWORD]
gdi32.SetStretchBltMode.argtypes = [wt.HDC, ctypes.c_int]
gdi32.SetDIBitsToDevice.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, wt.DWORD, wt.DWORD, ctypes.c_int,
                                    ctypes.c_int, wt.UINT, wt.UINT, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
gdi32.CreateSolidBrush.restype = H
gdi32.CreateSolidBrush.argtypes = [wt.DWORD]

WM_DESTROY, WM_MOVE, WM_SIZE, WM_PAINT, WM_CLOSE, WM_ERASEBKGND = 0x2, 0x3, 0x5, 0xF, 0x10, 0x14
WM_MOUSEACTIVATE, WM_TIMER, WM_LBUTTONUP, WM_RBUTTONUP, WM_HOTKEY = 0x21, 0x113, 0x202, 0x205, 0x312
SRCCOPY, CAPTUREBLT = 0x00CC0020, 0x40000000
HWND_BOTTOM = wt.HWND(1)
SWP_NOZORDER, SWP_NOACTIVATE, SWP_SHOWWINDOW = 0x4, 0x10, 0x40
DARK = gdi32.CreateSolidBrush(0x00202020)

VX, VY, VW, VH = (user32.GetSystemMetrics(i) for i in (76, 77, 78, 79))
T0 = time.perf_counter()
LOG = []


def log(msg):
    line = f"{time.perf_counter() - T0:7.2f}  {msg}"
    LOG.append(line)
    print(line, flush=True)


class State:
    region = (0, 0, 0, 0)      # screen rect of the test window's client area = the instance's area
    frame = None               # (w, h, bgra) live composite of the instance, for the test window
    backdrop = None            # bgra of the user's screen, for the instance's background
    inside = False
    explorer = None
    placed = set()
    contained = {}
    done = False


S = State()
qA, qB = queue.Queue(), queue.Queue()      # work for the user's-desktop thread / the instance thread


def bmi(w, h):
    return BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), w, -h, 1, 32, 0, 0, 0, 0, 0, 0)


def grab(w, h, draw):
    """Draw into a 32-bit top-down DIB on this thread's desktop; return its pixels."""
    info = bmi(w, h)
    bits = ctypes.c_void_p()
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    dib = gdi32.CreateDIBSection(screen, ctypes.byref(info), 0, ctypes.byref(bits), None, 0)
    old = gdi32.SelectObject(mem, dib)
    draw(mem, screen)
    data = ctypes.string_at(bits, w * h * 4)
    gdi32.SelectObject(mem, old)
    gdi32.DeleteObject(dib)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    return data


def write_png(path, w, h, bgra):
    px = bytearray(bgra)
    px[0::4], px[2::4] = px[2::4], px[0::4]
    px[3::4] = b"\xff" * (w * h)
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 1)) + chunk(b"IEND", b""))


def click():
    down = INPUT(0, MOUSEINPUT(0, 0, 0, 0x0002, 0, 0))
    up = INPUT(0, MOUSEINPUT(0, 0, 0, 0x0004, 0, 0))
    arr = (INPUT * 2)(down, up)
    return user32.SendInput(2, arr, ctypes.sizeof(INPUT))


def frame_bounds(hwnd):
    r = wt.RECT()
    if dwmapi.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(r), ctypes.sizeof(r)) != 0:   # DWMWA_EXTENDED_FRAME_BOUNDS
        user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r


def class_name(hwnd):
    buf = ctypes.create_unicode_buffer(128)
    user32.GetClassNameW(hwnd, buf, 128)
    return buf.value


# ---------------------------------------------------------------- windows

_procs = []


def make_window(cls, style, exstyle, x, y, w, h, handler, title=""):
    proc = WNDPROC(lambda hwnd, msg, wp, lp: _dispatch(handler, hwnd, msg, wp, lp))
    _procs.append(proc)
    wc = WNDCLASSEXW(ctypes.sizeof(WNDCLASSEXW), 0, proc, 0, 0, kernel32.GetModuleHandleW(None), None,
                     user32.LoadCursorW(None, ctypes.c_void_p(32512)), None, None, cls, None)
    user32.RegisterClassExW(ctypes.byref(wc))
    return user32.CreateWindowExW(exstyle, cls, title, style, x, y, w, h, None, None, None, None)


def _dispatch(handler, hwnd, msg, wp, lp):
    try:
        r = handler(hwnd, msg, wp, lp)
        if r is not None:
            return r
    except Exception as e:      # an exception escaping a WNDPROC is swallowed by ctypes
        log(f"ERROR in handler: {e!r}")
    return user32.DefWindowProcW(hwnd, msg, wp, lp)


def loop():
    msg = wt.MSG()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))


def point(hwnd, lp):
    p = wt.POINT(ctypes.c_short(lp & 0xFFFF).value, ctypes.c_short((lp >> 16) & 0xFFFF).value)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    return p.x, p.y


def inside_region(x, y):
    l, t, r, b = S.region
    return l <= x < r and t <= y < b


# ---------------------------------------------------------------- the instance desktop (thread B)

def instance_windows(backdrop):
    found = []

    def cb(hwnd, _):
        if hwnd != backdrop and user32.IsWindowVisible(hwnd):
            cloaked = wt.DWORD()
            dwmapi.DwmGetWindowAttribute(hwnd, 14, ctypes.byref(cloaked), 4)
            fb = frame_bounds(hwnd)
            if not cloaked.value and fb.right > fb.left and fb.bottom > fb.top:
                found.append(hwnd)
        return True

    user32.EnumDesktopWindows(HDESK, WNDENUMPROC(cb), 0)
    return found            # top of the z-order first


def compose(backdrop):
    l, t, r, b = S.region
    w, h = r - l, b - t

    def draw(mem, screen):
        rc = wt.RECT(0, 0, w, h)
        user32.FillRect(mem, ctypes.byref(rc), DARK)
        for hwnd in reversed(instance_windows(backdrop)):
            wr, fb = wt.RECT(), frame_bounds(hwnd)
            user32.GetWindowRect(hwnd, ctypes.byref(wr))
            ww, wh = wr.right - wr.left, wr.bottom - wr.top
            m2 = gdi32.CreateCompatibleDC(screen)
            bmp = gdi32.CreateCompatibleBitmap(screen, ww, wh)
            old = gdi32.SelectObject(m2, bmp)
            user32.PrintWindow(hwnd, m2, 2)
            gdi32.BitBlt(mem, fb.left - l, fb.top - t, fb.right - fb.left, fb.bottom - fb.top, m2,
                         fb.left - wr.left, fb.top - wr.top, SRCCOPY)
            gdi32.SelectObject(m2, old)
            gdi32.DeleteObject(bmp)
            gdi32.DeleteDC(m2)

    S.frame = (w, h, grab(w, h, draw))


def contain(backdrop):
    """Keep the instance's windows in the area: a maximized window fills the area, not the screen."""
    l, t, r, b = S.region
    for hwnd in instance_windows(backdrop):
        if class_name(hwnd) == "CabinetWClass" and hwnd not in S.placed:
            S.placed.add(hwnd)
            S.explorer = S.explorer or hwnd
            w, h = r - l, b - t
            user32.SetWindowPos(hwnd, None, l + 60, t + 60, int(w * 0.7), int(h * 0.7), SWP_NOZORDER | SWP_NOACTIVATE)
            log(f"instance: File Explorer {hwnd:#x} placed in the area")
        if user32.IsZoomed(hwnd):
            wr, fb = wt.RECT(), frame_bounds(hwnd)
            user32.GetWindowRect(hwnd, ctypes.byref(wr))
            if max(abs(fb.left - l), abs(fb.top - t), abs(fb.right - r), abs(fb.bottom - b)) > 2:
                before = (fb.left, fb.top, fb.right, fb.bottom)
                user32.SetWindowPos(hwnd, None, l - (fb.left - wr.left), t - (fb.top - wr.top),
                                    (r - l) + (fb.left - wr.left) + (wr.right - fb.right),
                                    (b - t) + (fb.top - wr.top) + (wr.bottom - fb.bottom), SWP_NOZORDER | SWP_NOACTIVATE)
                after = frame_bounds(hwnd)
                log(f"instance: maximized {class_name(hwnd)} {before} -> {(after.left, after.top, after.right, after.bottom)}"
                    f" (area {S.region})")


def instance_thread(ready):
    if not user32.SetThreadDesktop(HDESK):
        log(f"SetThreadDesktop failed: {ctypes.get_last_error()}")
        ready.set()
        return
    info = bmi(VW, VH)

    def leave(pt, inject):
        t = time.perf_counter()
        ok = user32.SwitchDesktop(HDEFAULT)
        dt = (time.perf_counter() - t) * 1000
        S.inside = False
        user32.ShowWindow(backdrop, 0)
        log(f"LEAVE  switch to your desktop ok={bool(ok)} in {dt:.0f} ms" + (f", click at {pt} replayed" if inject else ""))
        qA.put(("left", pt, inject))

    def enter(pt, inject, px):
        S.backdrop = px
        t = time.perf_counter()
        user32.SetWindowPos(backdrop, HWND_BOTTOM, VX, VY, VW, VH, SWP_SHOWWINDOW | SWP_NOACTIVATE)
        user32.UpdateWindow(backdrop)
        paint = (time.perf_counter() - t) * 1000
        t = time.perf_counter()
        ok = user32.SwitchDesktop(HDESK)
        dt = (time.perf_counter() - t) * 1000
        S.inside = True
        extra = ""
        if inject:
            time.sleep(0.03)
            extra = f", click at {pt} replayed into the instance (SendInput -> {click()})"
        elif S.explorer:
            extra = f", SetForegroundWindow(explorer) -> {user32.SetForegroundWindow(S.explorer)}"
        log(f"ENTER  background painted in {paint:.0f} ms, switch ok={bool(ok)} in {dt:.0f} ms{extra}")

    def handler(hwnd, msg, wp, lp):
        if msg == WM_PAINT:
            ps = PAINTSTRUCT()
            hdc = user32.BeginPaint(hwnd, ctypes.byref(ps))
            if S.backdrop:
                gdi32.SetDIBitsToDevice(hdc, 0, 0, VW, VH, 0, 0, 0, VH, S.backdrop, ctypes.byref(info), 0)
            user32.EndPaint(hwnd, ctypes.byref(ps))
            return 0
        if msg == WM_ERASEBKGND:
            return 1
        if msg == WM_MOUSEACTIVATE:
            return 3                    # MA_NOACTIVATE: the background never comes in front of the apps
        if msg in (WM_LBUTTONUP, WM_RBUTTONUP) and S.inside:
            x, y = point(hwnd, lp)
            if inside_region(x, y):
                log(f"click on the instance's empty area at {(x, y)}")
            else:
                leave((x, y), msg == WM_LBUTTONUP)
            return 0
        if msg == WM_HOTKEY and S.inside:
            leave(None, False)
            log("(left with Ctrl+Alt+Home)")
            return 0
        if msg == WM_TIMER and wp == 1:
            while not qB.empty():
                job = qB.get()
                if job[0] == "enter":
                    enter(*job[1:])
                elif job[0] == "leave" and S.inside:
                    leave(None, False)
                elif job[0] == "maximize" and S.explorer:
                    user32.ShowWindow(S.explorer, 3)
                    log("instance: File Explorer maximized (SW_MAXIMIZE)")
                elif job[0] == "move":
                    for h in instance_windows(backdrop):
                        r = wt.RECT()
                        user32.GetWindowRect(h, ctypes.byref(r))
                        user32.SetWindowPos(h, None, r.left + job[1], r.top + job[2], 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | 0x1)
                elif job[0] == "snapshot":
                    w2, h2 = VW // 2, VH // 2

                    def draw(mem, screen):
                        gdi32.SetStretchBltMode(mem, 4)
                        gdi32.StretchBlt(mem, 0, 0, w2, h2, screen, VX, VY, VW, VH, SRCCOPY | CAPTUREBLT)
                    write_png(os.path.join(OUT, "inside.png"), w2, h2, grab(w2, h2, draw))
                    log("snapshot of the real screen while inside: out/doorway/inside.png")
                    job[1].set()
                elif job[0] == "close":
                    for h in instance_windows(backdrop):
                        user32.PostMessageW(h, WM_CLOSE, 0, 0)
                    user32.DestroyWindow(backdrop)
            return 0
        if msg == WM_TIMER and wp == 2:
            contain(hwnd)
            if not S.inside:
                compose(hwnd)
            return 0
        if msg == WM_DESTROY:
            user32.PostQuitMessage(0)
            return 0
        return None

    backdrop = make_window("MultivyBackdrop", 0x80000000, 0x80 | 0x08000000, VX, VY, VW, VH, handler)  # WS_POPUP; TOOLWINDOW|NOACTIVATE
    hk = user32.RegisterHotKey(backdrop, 1, 0x2 | 0x1 | 0x4000, 0x24)   # Ctrl+Alt+Home, no repeat
    log(f"instance thread on the Multivy desktop; Ctrl+Alt+Home hotkey registered={bool(hk)}")
    user32.SetTimer(backdrop, 1, 30, None)
    user32.SetTimer(backdrop, 2, 250, None)
    ready.set()
    loop()


# ---------------------------------------------------------------- the user's desktop (main thread)

def test_window():
    w, h = 1600, 1000
    x, y = VX + (VW - w) // 2, VY + (VH - h) // 2

    def update_region(hwnd):
        rc, p = wt.RECT(), wt.POINT(0, 0)
        user32.GetClientRect(hwnd, ctypes.byref(rc))
        user32.ClientToScreen(hwnd, ctypes.byref(p))
        new = (p.x, p.y, p.x + rc.right, p.y + rc.bottom)
        if S.region != (0, 0, 0, 0) and S.region[:2] != new[:2]:
            qB.put(("move", new[0] - S.region[0], new[1] - S.region[1]))
        S.region = new

    def enter(pt, inject):
        if S.inside:
            return
        S.inside = True
        t = time.perf_counter()
        px = bytearray(grab(VW, VH, lambda mem, screen: gdi32.BitBlt(mem, 0, 0, VW, VH, screen, VX, VY, SRCCOPY | CAPTUREBLT)))
        l, t2, r, b = S.region
        row = b"\x20\x20\x20\xff" * (r - l)
        for yy in range(t2 - VY, b - VY):
            o = yy * VW * 4 + (l - VX) * 4
            px[o:o + len(row)] = row
        log(f"your screen captured for the background in {(time.perf_counter() - t) * 1000:.0f} ms")
        qB.put(("enter", pt, inject, bytes(px)))

    def handler(hwnd, msg, wp, lp):
        if msg == WM_PAINT:
            ps = PAINTSTRUCT()
            hdc = user32.BeginPaint(hwnd, ctypes.byref(ps))
            f = S.frame
            if f:
                fw, fh, bits = f
                gdi32.SetDIBitsToDevice(hdc, 0, 0, fw, fh, 0, 0, 0, fh, bits, ctypes.byref(bmi(fw, fh)), 0)
            user32.EndPaint(hwnd, ctypes.byref(ps))
            return 0
        if msg == WM_ERASEBKGND:
            return 1
        if msg in (WM_MOVE, WM_SIZE) and not S.inside:
            update_region(hwnd)
        if msg == WM_LBUTTONUP:
            enter(point(hwnd, lp), True)
            return 0
        if msg == WM_TIMER and wp == 1:
            while not qA.empty():
                job = qA.get()
                if job[0] == "left":
                    if job[2]:
                        time.sleep(0.03)
                        log(f"click replayed on your desktop (SendInput -> {click()})")
                    user32.InvalidateRect(hwnd, None, False)
                elif job[0] == "enter":
                    enter(job[1], False)
            if S.done:
                user32.DestroyWindow(hwnd)
            return 0
        if msg == WM_TIMER and wp == 2:
            user32.InvalidateRect(hwnd, None, False)
            return 0
        if msg == WM_CLOSE:
            log("test window closed")
            S.done = True
            return 0
        if msg == WM_DESTROY:
            user32.PostQuitMessage(0)
            return 0
        return None

    hwnd = make_window("MultivyTestWindow", 0x00CF0000 | 0x10000000, 0, x, y, w, h, handler,
                       "Multivy doorway test - click inside to use the instance, outside to return")
    update_region(hwnd)
    user32.SetTimer(hwnd, 1, 30, None)
    user32.SetTimer(hwnd, 2, 250, None)
    log(f"test window: instance area {S.region}")
    return hwnd


def script():
    """The automatic part, then the user's turn."""
    end = time.time() + 30
    while not S.explorer and time.time() < end:
        time.sleep(0.2)
    if not S.explorer:
        log("File Explorer didn't appear in the instance")
        S.done = True
        return
    time.sleep(1.5)
    qB.put(("maximize",))
    time.sleep(2.5)
    l, t, r, b = S.region
    qA.put(("enter", ((l + r) // 2, t + 10)))
    end = time.time() + 5
    while not S.inside and time.time() < end:
        time.sleep(0.05)
    time.sleep(1.5)
    snap = threading.Event()
    qB.put(("snapshot", snap))
    snap.wait(15)
    time.sleep(0.5)
    qB.put(("leave",))
    time.sleep(1.0)
    log(f"--- automatic part done; your turn for {INTERACTIVE:.0f} s (close the test window to finish early)")
    end = time.time() + INTERACTIVE
    while time.time() < end and not S.done:
        time.sleep(0.5)
    if S.inside:
        qB.put(("leave",))
        time.sleep(1.0)
    S.done = True


WATCHDOG = r"""
import ctypes, ctypes.wintypes as wt, sys
u, k = ctypes.WinDLL("user32"), ctypes.WinDLL("kernel32")
u.OpenDesktopW.restype = wt.HANDLE
u.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
u.SwitchDesktop.argtypes = [wt.HANDLE]
k.OpenProcess.restype = wt.HANDLE
k.WaitForSingleObject.argtypes = [wt.HANDLE, wt.DWORD]
h = k.OpenProcess(0x00100000, False, int(sys.argv[1]))
k.WaitForSingleObject(h, int(sys.argv[2]) * 1000)
u.SwitchDesktop(u.OpenDesktopW("Default", 0, False, 0x0100))
"""

if __name__ == "__main__":
    HDESK = user32.CreateDesktopW(multivy.DESKTOP, None, None, 0, multivy.GENERIC_ALL, None)
    HDEFAULT = user32.OpenDesktopW("Default", 0, False, 0x0100)
    if not HDESK or not HDEFAULT:
        sys.exit(f"desktop handles failed: {ctypes.get_last_error()}")
    subprocess.Popen([sys.executable, "-c", WATCHDOG, str(os.getpid()), str(int(INTERACTIVE + 90))],
                     creationflags=0x00000008 | 0x08000000)
    log(f"screen {VW}x{VH}; watchdog armed")
    ready = threading.Event()
    threading.Thread(target=instance_thread, args=(ready,), daemon=True).start()
    ready.wait(10)
    _, pid = multivy.launch(r"explorer.exe /separate,C:\Dev\Multivy")
    log(f"File Explorer started in the instance (pid {pid})")
    test_window()
    threading.Thread(target=script, daemon=True).start()
    try:
        loop()
    finally:
        user32.SwitchDesktop(HDEFAULT)
        qB.put(("close",))
        time.sleep(1.5)
        with open(os.path.join(OUT, "log.txt"), "w", encoding="utf-8") as f:
            f.write("\n".join(LOG) + "\n")
        log("done; log in out/doorway/log.txt")
