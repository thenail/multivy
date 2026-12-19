"""Spike C1: agent cursors. Each AI agent gets a visible cursor of its own over its instance's view, and clicks at a
point without the real mouse. Run only on a hidden desktop:

    python harness.py c1_cursors.py [--no-winui]

What it checks:
  1. A cursor is a small layered, click-through, non-activating window (WS_EX_LAYERED | TRANSPARENT | NOACTIVATE |
     TOOLWINDOW), drawn with per-pixel alpha (UpdateLayeredWindow).
  2. It never takes the foreground or the target app's focus.
  3. It is kept directly above its view's window and below every other window above that (the user's windows).
  4. Hit tests go through it: WindowFromPoint and UI Automation's ElementFromPoint find the app under it, not it.
  5. pointer_click(x, y): UI Automation's element at the point (Invoke / Toggle / SelectionItem / ExpandCollapse),
     else posted mouse messages for a plain Win32 window, else a refusal. A point outside the view, or covered by a
     window that isn't the view's, is refused.
  6. Two agents work at once, each in its own view, and nothing lands in the wrong app.
  7. The same click works on a WinUI 3 window (Multivy's own main window).
Screenshots are put together from each window's own PrintWindow, with the cursors blended in at their real place
and z-order (a hidden desktop has no screen): out/c1/*.png.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import m1_e2e_helpers as h  # noqa: E402  (refuses to run off the harness's desktop; per-monitor DPI via driver)
import comtypes  # noqa: E402
import comtypes.client  # noqa: E402
from PIL import Image, ImageChops, ImageDraw, ImageFont  # noqa: E402

comtypes.client.GetModule("UIAutomationCore.dll")
import comtypes.gen.UIAutomationClient as U  # noqa: E402

OUT = os.path.join(HERE, "out", "c1")
os.makedirs(OUT, exist_ok=True)

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
user32.DefWindowProcW.restype = LRESULT
user32.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.CreateWindowExW.restype = wt.HWND
user32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_int, wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID]
user32.GetWindow.restype = wt.HWND
user32.GetWindow.argtypes = [wt.HWND, wt.UINT]
user32.GetAncestor.restype = wt.HWND
user32.GetAncestor.argtypes = [wt.HWND, wt.UINT]
user32.WindowFromPoint.restype = wt.HWND
user32.WindowFromPoint.argtypes = [wt.POINT]
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.GetForegroundWindow.restype = wt.HWND
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.ScreenToClient.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.IsWindow.argtypes = [wt.HWND]
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.ShowWindow.argtypes = [wt.HWND, ctypes.c_int]
user32.DestroyWindow.argtypes = [wt.HWND]
user32.GetDC.restype = wt.HDC
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]
user32.PeekMessageW.argtypes = [ctypes.POINTER(wt.MSG), wt.HWND, wt.UINT, wt.UINT, wt.UINT]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
kernel32.GetModuleHandleW.restype = wt.HMODULE
gdi32.CreateCompatibleDC.restype = wt.HDC
gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.CreateDIBSection.restype = wt.HANDLE
gdi32.CreateDIBSection.argtypes = [wt.HDC, ctypes.c_void_p, wt.UINT, ctypes.POINTER(ctypes.c_void_p), wt.HANDLE, wt.DWORD]
gdi32.CreateCompatibleBitmap.restype = wt.HANDLE
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = wt.HANDLE
gdi32.SelectObject.argtypes = [wt.HDC, wt.HANDLE]
gdi32.DeleteObject.argtypes = [wt.HANDLE]
gdi32.DeleteDC.argtypes = [wt.HDC]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.HDC, ctypes.c_int, ctypes.c_int,
                         wt.DWORD]

GW_HWNDNEXT, GW_HWNDPREV, GA_ROOT = 2, 3, 2
SWP_NOSIZE, SWP_NOZORDER, SWP_NOACTIVATE, SWP_NOOWNERZORDER = 0x1, 0x4, 0x10, 0x200
WS_POPUP = 0x80000000
WS_EX_LAYERED, WS_EX_TRANSPARENT, WS_EX_NOACTIVATE, WS_EX_TOOLWINDOW = 0x80000, 0x20, 0x08000000, 0x80
WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP, MK_LBUTTON = 0x0200, 0x0201, 0x0202, 0x1
# Windows that read the real pointer, not posted messages: a posted click there would do nothing or half a thing.
NO_POSTED = ("Microsoft.UI.Content.DesktopChildSiteBridge", "WinUIDesktopWin32WindowClass", "Chrome_RenderWidgetHostHWND",
             "UnityWndClass", "UnityContainerWndClass", "Windows.UI.Core.CoreWindow")
SCALE = user32.GetDpiForSystem() / 96
TIP = int(18 * SCALE)        # where the arrow's tip is in the sprite: room for the press ring around it

RESULTS = []                 # (check, ok, detail)


def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok), detail))
    h.log(f"{'PASS' if ok else 'FAIL'}  {name}  {detail}")


def rect_of(hwnd):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r


def class_of(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, buf, 256)
    return buf.value


def pid_of(hwnd):
    pid = wt.DWORD()
    tid = user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value, tid


class GUITHREADINFO(ctypes.Structure):
    _fields_ = [("cbSize", wt.DWORD), ("flags", wt.DWORD), ("hwndActive", wt.HWND), ("hwndFocus", wt.HWND),
                ("hwndCapture", wt.HWND), ("hwndMenuOwner", wt.HWND), ("hwndMoveSize", wt.HWND), ("hwndCaret", wt.HWND),
                ("rcCaret", wt.RECT)]


def focus_state(hwnd):
    """The target thread's active and focus windows, and this desktop's foreground: none may change."""
    info = GUITHREADINFO(ctypes.sizeof(GUITHREADINFO))
    user32.GetGUIThreadInfo(pid_of(hwnd)[1], ctypes.byref(info))
    return (info.hwndActive or 0, info.hwndFocus or 0, user32.GetForegroundWindow() or 0)


# ---------------------------------------------------------------- the cursor sprite

def font(size):
    try:
        return ImageFont.truetype(r"C:\Windows\Fonts\segoeuisb.ttf", size)
    except OSError:
        return ImageFont.load_default()


def sprite_images(color, label):
    """The cursor (an arrow with a name tag) and the same with a press ring, as RGBA images."""
    f = font(int(12 * SCALE))
    pad = int(6 * SCALE)
    tw = int(f.getlength(label))
    w, hgt = TIP + int(16 * SCALE) + tw + 2 * pad + 4, TIP + int(44 * SCALE)
    images = []
    for pressed in (False, True):
        img = Image.new("RGBA", (w, hgt), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        if pressed:
            r = int(14 * SCALE)
            d.ellipse([TIP - r, TIP - r, TIP + r, TIP + r], outline=color + (220,), width=max(2, int(3 * SCALE)))
        s = SCALE
        arrow = [(0, 0), (0, 17), (4.5, 13), (7.5, 20), (10, 19), (7, 12.5), (12.5, 12.5)]
        d.polygon([(TIP + x * s * 1.3, TIP + y * s * 1.3) for x, y in arrow], fill=color + (255,), outline=(255, 255, 255, 255),
                  width=max(1, int(1.5 * s)))
        tx, ty = TIP + int(14 * s), TIP + int(22 * s)
        d.rounded_rectangle([tx, ty, tx + tw + 2 * pad, ty + int(20 * s)], radius=int(10 * s), fill=color + (235,))
        d.text((tx + pad, ty + int(10 * s)), label, font=f, fill=(255, 255, 255, 255), anchor="lm")
        images.append(img)
    return images


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


class BLENDFUNCTION(ctypes.Structure):
    _fields_ = [("BlendOp", ctypes.c_ubyte), ("BlendFlags", ctypes.c_ubyte), ("SourceConstantAlpha", ctypes.c_ubyte),
                ("AlphaFormat", ctypes.c_ubyte)]


user32.UpdateLayeredWindow.argtypes = [wt.HWND, wt.HDC, ctypes.POINTER(wt.POINT), ctypes.POINTER(wt.SIZE), wt.HDC,
                                       ctypes.POINTER(wt.POINT), wt.DWORD, ctypes.POINTER(BLENDFUNCTION), wt.DWORD]


def premultiplied_bgra(img):
    r, g, b, a = img.split()
    return Image.merge("RGBA", (ImageChops.multiply(b, a), ImageChops.multiply(g, a), ImageChops.multiply(r, a), a)).tobytes()


SPRITES = set()              # every cursor window, so z-order placement can step over the others
_class_lock = threading.Lock()
_class_proc = WNDPROC(lambda hwnd, msg, wp, lp: user32.DefWindowProcW(hwnd, msg, wp, lp))
_class_done = False


class Cursor:
    """One agent's cursor: a small layered window that follows the agent's point, kept just above its view."""

    def __init__(self, color, label, view):
        global _class_done
        self.view = view
        self.images = sprite_images(color, label)
        self.w, self.h = self.images[0].size
        instance = kernel32.GetModuleHandleW(None)
        with _class_lock:
            if not _class_done:
                class WNDCLASSW(ctypes.Structure):
                    _fields_ = [("style", wt.UINT), ("lpfnWndProc", WNDPROC), ("cbClsExtra", ctypes.c_int),
                                ("cbWndExtra", ctypes.c_int), ("hInstance", wt.HINSTANCE), ("hIcon", wt.HICON),
                                ("hCursor", wt.HANDLE), ("hbrBackground", wt.HBRUSH), ("lpszMenuName", wt.LPCWSTR),
                                ("lpszClassName", wt.LPCWSTR)]
                user32.RegisterClassW(ctypes.byref(WNDCLASSW(0, _class_proc, 0, 0, instance, None, None, None, None,
                                                             "MultivyAgentCursor")))
                _class_done = True
        self.hwnd = user32.CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                           "MultivyAgentCursor", label, WS_POPUP, 0, 0, self.w, self.h, None, None,
                                           instance, None)
        SPRITES.add(int(self.hwnd))
        r = rect_of(view)
        self.x, self.y = (r.left + r.right) // 2, (r.top + r.bottom) // 2
        self.pressed = False
        self.frame_ms = []
        self._paint()
        user32.ShowWindow(self.hwnd, 4)   # SW_SHOWNOACTIVATE
        self.place()

    def _paint(self):
        img = self.images[1 if self.pressed else 0]
        data = premultiplied_bgra(img)
        screen = user32.GetDC(None)
        mem = gdi32.CreateCompatibleDC(screen)
        bits = ctypes.c_void_p()
        bmi = BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), self.w, -self.h, 1, 32, 0, 0, 0, 0, 0, 0)
        dib = gdi32.CreateDIBSection(screen, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
        ctypes.memmove(bits, data, len(data))
        old = gdi32.SelectObject(mem, dib)
        dst = wt.POINT(self.x - TIP, self.y - TIP)
        user32.UpdateLayeredWindow(self.hwnd, screen, ctypes.byref(dst), ctypes.byref(wt.SIZE(self.w, self.h)), mem,
                                   ctypes.byref(wt.POINT(0, 0)), 0, ctypes.byref(BLENDFUNCTION(0, 0, 255, 1)), 2)  # ULW_ALPHA
        gdi32.SelectObject(mem, old)
        gdi32.DeleteObject(dib)
        gdi32.DeleteDC(mem)
        user32.ReleaseDC(None, screen)

    def place(self):
        """Just above the view's window: below whatever (other than cursors) is above it - the user's windows."""
        above = user32.GetWindow(self.view, GW_HWNDPREV)
        while above and int(above) in SPRITES:
            above = user32.GetWindow(above, GW_HWNDPREV)
        flags = SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER
        if above and int(above) == int(self.hwnd):
            flags |= SWP_NOZORDER
        user32.SetWindowPos(self.hwnd, above or wt.HWND(0), self.x - TIP, self.y - TIP, 0, 0, flags)

    def pump(self):
        msg = wt.MSG()
        while user32.PeekMessageW(ctypes.byref(msg), None, 0, 0, 1):   # PM_REMOVE
            user32.TranslateMessage(ctypes.byref(msg))
            user32.DispatchMessageW(ctypes.byref(msg))

    def move_to(self, x, y, ms=260):
        x0, y0 = self.x, self.y
        steps = max(1, ms // 16)
        for i in range(1, steps + 1):
            t = i / steps
            e = 1 - (1 - t) ** 3   # ease out
            self.x, self.y = int(x0 + (x - x0) * e), int(y0 + (y - y0) * e)
            t0 = time.perf_counter()
            self.place()
            self.frame_ms.append((time.perf_counter() - t0) * 1000)
            self.pump()
            time.sleep(0.016)

    def press(self, down):
        self.pressed = down
        self._paint()
        self.place()
        self.pump()

    def close(self):
        SPRITES.discard(int(self.hwnd))
        user32.DestroyWindow(self.hwnd)


# ---------------------------------------------------------------- pointer_click

PATTERNS = [(10000, U.IUIAutomationInvokePattern, "Invoke", lambda p: p.Invoke()),
            (10015, U.IUIAutomationTogglePattern, "Toggle", lambda p: p.Toggle()),
            (10010, U.IUIAutomationSelectionItemPattern, "Select", lambda p: p.Select()),
            (10005, U.IUIAutomationExpandCollapsePattern, "ExpandCollapse",
             lambda p: p.Collapse() if p.CurrentExpandCollapseState == 1 else p.Expand())]


class Agent:
    """What the MCP server would do for one agent's pointer_* tools in one view."""

    def __init__(self, name, color, label, view):
        self.name, self.view = name, view
        self.view_pid = pid_of(view)[0]
        try:
            comtypes.CoInitializeEx(comtypes.COINIT_MULTITHREADED)
        except OSError:
            pass   # the main thread is already initialised (pywinauto's apartment)
        self.uia = comtypes.client.CreateObject(U.CUIAutomation, interface=U.IUIAutomation)
        self.cursor = Cursor(color, label, view)
        self.uia_ms = []
        self.steps = []

    def click(self, x, y):
        """Click at a screen point of the view without the real mouse. Returns (how, detail); how is 'uia', 'posted'
        or 'refused'."""
        r = rect_of(self.view)
        if not (r.left <= x < r.right and r.top <= y < r.bottom):
            return "refused", "outside the view"
        step = {}
        self.steps.append(step)
        t = time.perf_counter()
        self.cursor.move_to(x, y)
        step["move"] = (time.perf_counter() - t) * 1000
        t = time.perf_counter()
        hit = user32.WindowFromPoint(wt.POINT(x, y))
        root = user32.GetAncestor(hit, GA_ROOT) if hit else None
        if int(hit or 0) in SPRITES:
            return "refused", "hit test found a cursor window"
        if not root or int(root) != int(self.view):
            return "refused", f"the point is covered by another window ({class_of(root) if root else 'none'})"
        step["hit"] = (time.perf_counter() - t) * 1000
        self.cursor.press(True)
        try:
            t0 = time.perf_counter()
            element = self.uia.ElementFromPoint(U.tagPOINT(x, y))
            self.uia_ms.append((time.perf_counter() - t0) * 1000)
            step["uia"] = self.uia_ms[-1]
            t0 = time.perf_counter()
            walker = self.uia.ControlViewWalker
            e = element
            for _ in range(10):
                if not e or e.CurrentProcessId != self.view_pid:
                    break
                for ident, iface, kind, act in PATTERNS:
                    unknown = e.GetCurrentPattern(ident)
                    if unknown:
                        act(unknown.QueryInterface(iface))
                        step["act"] = (time.perf_counter() - t0) * 1000
                        return "uia", f"{kind} on {e.CurrentControlType}:{e.CurrentName!r}"
                if e.CurrentNativeWindowHandle:   # an HWND of its own: don't climb out into a parent's actions
                    break
                e = walker.GetParentElement(e)
            cls = class_of(hit)
            if cls in NO_POSTED:
                return "refused", f"nothing at the point takes a click without the real mouse ({cls})"
            pt = wt.POINT(x, y)
            user32.ScreenToClient(hit, ctypes.byref(pt))
            lp = (pt.y & 0xFFFF) << 16 | (pt.x & 0xFFFF)
            user32.PostMessageW(hit, WM_MOUSEMOVE, 0, lp)
            user32.PostMessageW(hit, WM_LBUTTONDOWN, MK_LBUTTON, lp)
            user32.PostMessageW(hit, WM_LBUTTONUP, 0, lp)
            return "posted", f"to {cls} at {pt.x},{pt.y}"
        finally:
            time.sleep(0.12)
            self.cursor.press(False)

    def element_names_at(self, x, y):
        e = self.uia.ElementFromPoint(U.tagPOINT(x, y))
        return e.CurrentProcessId, e.CurrentName, e.CurrentClassName


# ---------------------------------------------------------------- helpers for the checks

def is_above(a, b):
    """a is above b in the z-order."""
    w = user32.GetWindow(a, GW_HWNDNEXT)
    while w:
        if int(w) == int(b):
            return True
        w = user32.GetWindow(w, GW_HWNDNEXT)
    return False


def just_above(cursor_hwnd, view):
    """Nothing but cursors between the cursor and its view."""
    w = user32.GetWindow(cursor_hwnd, GW_HWNDNEXT)
    while w:
        if int(w) == int(view):
            return True
        if int(w) not in SPRITES:
            return False
        w = user32.GetWindow(w, GW_HWNDNEXT)
    return False


def composite(path, cursors, left, top, right, bottom):
    """The rectangle as it would be on screen: each window's PrintWindow bottom first, the cursors' own images blended
    in at their z-order."""
    images = {int(c.cursor.hwnd): c.cursor for c in cursors}
    windows = []

    def each(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            windows.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    canvas = Image.new("RGBA", (right - left, bottom - top), (32, 32, 32, 255))
    screen = user32.GetDC(None)
    for hwnd in reversed(windows):
        r = rect_of(hwnd)
        ww, wh = r.right - r.left, r.bottom - r.top
        if ww <= 0 or wh <= 0 or r.right <= left or r.left >= right or r.bottom <= top or r.top >= bottom:
            continue
        if int(hwnd) in images:
            c = images[int(hwnd)]
            canvas.alpha_composite(c.images[1 if c.pressed else 0], (r.left - left, r.top - top))
            continue
        if int(hwnd) in SPRITES:
            continue
        dc = gdi32.CreateCompatibleDC(screen)
        bits = ctypes.c_void_p()
        bmi = BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), ww, -wh, 1, 32, 0, 0, 0, 0, 0, 0)
        dib = gdi32.CreateDIBSection(screen, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
        old = gdi32.SelectObject(dc, dib)
        user32.PrintWindow(hwnd, dc, 2)
        img = Image.frombuffer("RGBA", (ww, wh), ctypes.string_at(bits, ww * wh * 4), "raw", "BGRA", 0, 1).copy()
        img.putalpha(255)
        gdi32.SelectObject(dc, old)
        gdi32.DeleteObject(dib)
        gdi32.DeleteDC(dc)
        canvas.paste(img, (r.left - left, r.top - top))
    user32.ReleaseDC(None, screen)
    canvas.convert("RGB").save(path)
    h.log(f"screenshot -> {path}")


def start_target(title, x, y, w, hgt):
    log_path = os.path.join(OUT, f"{title.split()[-1].lower()}.log")
    open(log_path, "w").close()
    proc = subprocess.Popen([sys.executable, os.path.join(HERE, "c1_target.py"), title, log_path, str(x), str(y), str(w),
                             str(hgt)])
    line = h.wait(lambda: next((ln for ln in open(log_path) if ln.startswith("ready")), None), 10, title)
    return proc, int(line.split()[1]), log_path


def events(log_path):
    return [ln.strip() for ln in open(log_path) if not ln.startswith("ready")]


def child_point(view, dx, dy):
    """A screen point dx, dy into the view's client area."""
    pt = wt.POINT(dx, dy)
    user32.ClientToScreen(view, ctypes.byref(pt))
    return pt.x, pt.y


# ---------------------------------------------------------------- the run

def win32_part():
    s = SCALE
    # Two instance views, and a window of the user's that overlaps the first one's lower right.
    pa, view_a, log_a = start_target("Instance view A", 60, 60, int(560 * s), int(400 * s))
    pb, view_b, log_b = start_target("Instance view B", int(700 * s), 60, int(560 * s), int(400 * s))
    pu, user_win, log_u = start_target("User window U", int(420 * s), int(300 * s), int(420 * s), int(320 * s))
    user32.SetWindowPos(user_win, wt.HWND(0), 0, 0, 0, 0, SWP_NOSIZE | 0x2 | SWP_NOACTIVATE)   # HWND_TOP, SWP_NOMOVE
    time.sleep(0.5)
    before = {int(v): focus_state(v) for v in (view_a, view_b, user_win)}
    agents = {}
    try:
        a = Agent("A", (232, 116, 59), "Claude · Ashen Souls", view_a)
        agents["A"] = a
        # 1-3: the window itself.
        ex = user32.GetWindowLongW(a.cursor.hwnd, -20)
        check("cursor is layered, click-through, non-activating, tool window",
              ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW) ==
              (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW), hex(ex))
        check("cursor is just above its view", just_above(a.cursor.hwnd, view_a))
        check("the user's window stays above the cursor", is_above(user_win, a.cursor.hwnd))

        # 4: hit tests over the cursor's name tag find the app under it.
        ax, ay = child_point(view_a, 60, 140)        # on the canvas
        a.cursor.move_to(ax, ay)
        tag = (ax + int(40 * s), ay + int(30 * s))                    # over the name tag, still on the canvas
        hit = user32.GetAncestor(user32.WindowFromPoint(wt.POINT(*tag)), GA_ROOT)
        check("WindowFromPoint goes through the cursor", int(hit or 0) == int(view_a), class_of(hit) if hit else "none")
        epid, ename, ecls = a.element_names_at(*tag)
        check("UI Automation's ElementFromPoint goes through the cursor", epid == a.view_pid, f"{ename!r} {ecls!r}")

        # 5: pointer_click in one view.
        bx = lambda dx, dy: child_point(view_a, dx, dy)   # noqa: E731  (the target lays out in unscaled pixels)
        results = [a.click(*bx(80, 38)),             # Alpha
                   a.click(*bx(360, 38)),            # Check
                   a.click(*bx(120, 160)),           # canvas (no UIA action: posted)
                   a.click(*bx(220, 38))]            # Beta
        for r in results:
            h.log(f"   A: {r}")
        check("buttons and checkbox through UI Automation", [r[0] for r in results] == ["uia", "uia", "posted", "uia"],
              str([r[0] for r in results]))
        time.sleep(0.4)
        ev = events(log_a)
        check("view A got exactly those clicks, in order",
              len(ev) == 5 and ev[0] == "click Alpha" and ev[1] == "click Check checked=1" and ev[2].startswith("canvas down")
              and ev[3].startswith("canvas up") and ev[4] == "click Beta", str(ev))
        check("the cursor stayed just above its view after clicking", just_above(a.cursor.hwnd, view_a))

        # Refusals: outside the view, and a point of the view covered by the user's window.
        ra = rect_of(view_a)
        out = a.click(ra.right + 50, ra.top + 50)
        covered = a.click(ra.right - int(30 * s), ra.bottom - int(30 * s))
        check("a point outside the view is refused", out[0] == "refused", out[1])
        check("a point covered by the user's window is refused", covered[0] == "refused", covered[1])
        check("the cursor is under the user's window while over it", is_above(user_win, a.cursor.hwnd))
        composite(os.path.join(OUT, "overlap.png"), [a], 0, 0, int(1300 * s), int(700 * s))
        check("the user's window got nothing", events(log_u) == [], str(events(log_u)))

        # 6: two agents at once.
        open(log_a, "w").close()
        b_ready = threading.Event()
        b_out = {}
        b_done = threading.Event()   # a window dies with the thread that made it: B's thread lives until the end

        def run_b():
            b = Agent("B", (59, 130, 232), "Claude · WattStrada", view_b)
            agents["B"] = b
            b_ready.set()
            pts = [(220, 38), (300, 200), (360, 38), (80, 38), (200, 120)]
            b_out["r"] = [b.click(*child_point(view_b, dx, dy)) for dx, dy in pts]
            b_out["finished"] = True
            while not b_done.wait(0.05):
                b.cursor.pump()
            b.cursor.close()
        t = threading.Thread(target=run_b)
        t.start()
        b_ready.wait(10)
        a_seq = [a.click(*bx(*p)) for p in ((360, 38), (80, 38), (60, 250), (360, 38), (220, 38))]
        h.wait(lambda: b_out.get("finished"), 30, "agent B")
        h.log(f"   A: {a_seq}")
        h.log(f"   B: {b_out.get('r')}")
        time.sleep(0.4)
        ea, eb = events(log_a), events(log_b)
        check("two agents at once: view A got only A's clicks",
              [e.split(" ")[0] + " " + e.split(" ")[1] for e in ea] ==
              ["click Check", "click Alpha", "canvas down", "canvas up", "click Check", "click Beta"], str(ea))
        check("two agents at once: view B got only B's clicks",
              [e.split(" ")[0] + " " + e.split(" ")[1] for e in eb] ==
              ["click Beta", "canvas down", "canvas up", "click Check", "click Alpha", "canvas down", "canvas up"], str(eb))
        check("both cursors just above their own views",
              just_above(a.cursor.hwnd, view_a) and "B" in agents and just_above(agents["B"].cursor.hwnd, view_b))
        composite(os.path.join(OUT, "agents.png"), list(agents.values()), 0, 0, int(1300 * s), int(700 * s))

        after = {int(v): focus_state(v) for v in (view_a, view_b, user_win)}
        check("no foreground or active-window change in any app",
              all(before[k][0] == after[k][0] and before[k][2] == after[k][2] for k in before), f"{before} -> {after}")
        moved = [k for k in before if before[k][1] != after[k][1]]
        h.log(f"FINDING  keyboard focus inside the app moved in {len(moved)} of 3 windows (expected in A and B, the "
              f"clicked apps; never in U): {moved}")
        check("the user's window kept its keyboard focus", int(user_win) not in moved)
        for ag in agents.values():
            steps = ag.steps
            for key in ("move", "hit", "uia", "act"):
                vals = sorted(x[key] for x in steps if key in x)
                if vals:
                    h.log(f"   {ag.name} {key}: median {vals[len(vals) // 2]:.0f} ms, max {vals[-1]:.0f} ms")
        frames = [f for ag in agents.values() for f in ag.cursor.frame_ms]
        uia = [f for ag in agents.values() for f in ag.uia_ms]
        h.log(f"cursor frame (place): median {sorted(frames)[len(frames) // 2]:.2f} ms, max {max(frames):.2f} ms over {len(frames)}")
        h.log(f"ElementFromPoint: median {sorted(uia)[len(uia) // 2]:.1f} ms, max {max(uia):.1f} ms over {len(uia)}")
    finally:
        if "A" in agents:
            agents["A"].cursor.close()
        if "b_done" in locals():
            b_done.set()
            t.join(5)
        for p in (pa, pb, pu):
            p.kill()


def winui_part():
    h.fresh_start()
    spec = h.main_window()
    win = spec.wrapper_object()
    view = int(win.handle)
    user32.SetWindowPos(view, wt.HWND(0), 60, 60, int(1000 * SCALE), int(680 * SCALE), SWP_NOACTIVATE)
    time.sleep(1.0)
    before = focus_state(view)
    c = Agent("C", (46, 160, 90), "Claude · Kabelpost", view)
    try:
        item = spec.child_window(title="New instance", control_type="ListItem").wrapper_object().rectangle()
        r = c.click((item.left + item.right) // 2, (item.top + item.bottom) // 2)
        h.log(f"   C: {r}")
        ok = False
        try:
            h.wait(lambda: spec.child_window(auto_id="NewName").is_visible(), 5, "new instance page")
            ok = True
        except TimeoutError:
            pass
        check("WinUI 3: a click on a nav item opens its page", r[0] == "uia" and ok, r[1])
        name = spec.child_window(auto_id="NewName").wrapper_object().rectangle()
        r2 = c.click(name.left + 10, (name.top + name.bottom) // 2)
        h.log(f"   C on a text box: {r2}")
        check("WinUI 3: a text box isn't 'clicked' through posted messages", r2[0] != "posted", r2[1])
        check("WinUI 3: the cursor is just above the window", just_above(c.cursor.hwnd, view))
        check("WinUI 3: no foreground or focus change", before == focus_state(view), f"{before} -> {focus_state(view)}")
        composite(os.path.join(OUT, "winui.png"), [c], 0, 0, int(1100 * SCALE), int(780 * SCALE))
    finally:
        c.cursor.close()
        h.kill_multivy()


def main():
    h.log(f"desktop scale {SCALE:.2f}")
    win32_part()
    if "--no-winui" not in sys.argv:
        winui_part()
    failed = [r for r in RESULTS if not r[1]]
    h.log(f"{len(RESULTS) - len(failed)}/{len(RESULTS)} checks passed")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
