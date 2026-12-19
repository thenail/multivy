"""Runs ON the hidden desktop (via `multivy.py run`). Finds a window by title,
drives it through UI Automation, and captures it with PrintWindow.

    python driver.py <title-part> <out-dir> [dump | invoke <automation-name>] [--cursor x,y]
"""
import ctypes
import ctypes.wintypes as wt
import os
import struct
import sys
import time
import zlib

user32 = ctypes.WinDLL("user32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # per-monitor v2: physical pixels

from pywinauto import Desktop  # noqa: E402 (after DPI awareness)


def desktop_name():
    hdesk = user32.GetThreadDesktop(ctypes.windll.kernel32.GetCurrentThreadId())
    buf = ctypes.create_unicode_buffer(256)
    user32.GetUserObjectInformationW(ctypes.c_void_p(hdesk), 2, buf, 512, None)  # UOI_NAME
    return buf.value


def write_png(path, w, h, bgra):
    px = bytearray(bgra)
    px[0::4], px[2::4] = px[2::4], px[0::4]
    px[3::4] = b"\xff" * (w * h)
    raw = b"".join(b"\x00" + bytes(px[y * w * 4:(y + 1) * w * 4]) for y in range(h))

    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", wt.DWORD), ("biWidth", wt.LONG), ("biHeight", wt.LONG), ("biPlanes", wt.WORD),
                ("biBitCount", wt.WORD), ("biCompression", wt.DWORD), ("biSizeImage", wt.DWORD),
                ("biXPelsPerMeter", wt.LONG), ("biYPelsPerMeter", wt.LONG), ("biClrUsed", wt.DWORD),
                ("biClrImportant", wt.DWORD)]


gdi32.CreateDIBSection.restype = wt.HANDLE
gdi32.CreateDIBSection.argtypes = [wt.HDC, ctypes.c_void_p, wt.UINT, ctypes.POINTER(ctypes.c_void_p), wt.HANDLE, wt.DWORD]
gdi32.CreateCompatibleDC.restype = wt.HDC
gdi32.CreateCompatibleDC.argtypes = [wt.HDC]
gdi32.SelectObject.argtypes = [wt.HDC, wt.HANDLE]
gdi32.DeleteObject.argtypes = [wt.HANDLE]
gdi32.DeleteDC.argtypes = [wt.HDC]
gdi32.BitBlt.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.HDC, ctypes.c_int, ctypes.c_int, wt.DWORD]
user32.PrintWindow.argtypes = [wt.HWND, wt.HDC, wt.UINT]
gdi32.CreateCompatibleBitmap.restype = wt.HANDLE
gdi32.CreateCompatibleBitmap.argtypes = [wt.HDC, ctypes.c_int, ctypes.c_int]
gdi32.SelectObject.restype = wt.HANDLE
user32.GetDC.restype = wt.HDC
user32.ReleaseDC.argtypes = [wt.HWND, wt.HDC]


def grab(w, h, draw):
    """Draw into a 32-bit top-down DIB section and return its pixels."""
    bmi = BITMAPINFOHEADER(ctypes.sizeof(BITMAPINFOHEADER), w, -h, 1, 32, 0, 0, 0, 0, 0, 0)
    bits = ctypes.c_void_p()
    screen = user32.GetDC(None)
    mem = gdi32.CreateCompatibleDC(screen)
    dib = gdi32.CreateDIBSection(screen, ctypes.byref(bmi), 0, ctypes.byref(bits), None, 0)
    old = gdi32.SelectObject(mem, dib)
    ok = draw(mem, screen)
    data = ctypes.string_at(bits, w * h * 4)
    gdi32.SelectObject(mem, old)
    gdi32.DeleteObject(dib)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(None, screen)
    return ok, data


def composite(left, top, right, bottom):
    """What would be on screen in the rectangle, put together from each window's own PrintWindow, bottom first: a
    hidden desktop has no screen to copy. Returns (width, height, pixels)."""
    w, h = right - left, bottom - top
    windows = []   # top first

    def each(hwnd, _):
        if user32.IsWindowVisible(hwnd):
            windows.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)

    def draw(mem, screen):
        for hwnd in reversed(windows):
            r = wt.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(r))
            ww, wh = r.right - r.left, r.bottom - r.top
            if ww <= 0 or wh <= 0 or r.right <= left or r.left >= right or r.bottom <= top or r.top >= bottom:
                continue
            dc = gdi32.CreateCompatibleDC(screen)
            bitmap = gdi32.CreateCompatibleBitmap(screen, ww, wh)
            old = gdi32.SelectObject(dc, bitmap)
            user32.PrintWindow(hwnd, dc, 2)   # PW_RENDERFULLCONTENT
            gdi32.BitBlt(mem, r.left - left, r.top - top, ww, wh, dc, 0, 0, 0x00CC0020)
            gdi32.SelectObject(dc, old)
            gdi32.DeleteObject(bitmap)
            gdi32.DeleteDC(dc)
        return True
    _, data = grab(w, h, draw)
    return w, h, data


def nonblank(data):
    sample = data[::4097]
    return len(set(sample)) > 3


def capture_window(hwnd, path):
    r = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    w, h = r.right - r.left, r.bottom - r.top
    ok, data = grab(w, h, lambda mem, _: user32.PrintWindow(hwnd, mem, 2))  # PW_RENDERFULLCONTENT
    write_png(path, w, h, data)
    print(f"PrintWindow {w}x{h}: ok={bool(ok)} has-content={nonblank(data)} -> {path}")


def capture_screen(path):
    w, h = user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)
    ok, data = grab(w, h, lambda mem, screen: gdi32.BitBlt(mem, 0, 0, w, h, screen, 0, 0, 0x00CC0020))
    write_png(path, w, h, data)
    print(f"screen BitBlt (what pyautogui.screenshot does) {w}x{h}: ok={bool(ok)} has-content={nonblank(data)}")


def try_mouse(x, y):
    """What a pyautogui script would do. Both calls aim at where the user's
    cursor already is, so nothing visible can happen either way."""
    ok = user32.SetCursorPos(x, y)
    err = ctypes.get_last_error()

    class MOUSEINPUT(ctypes.Structure):
        _fields_ = [("dx", wt.LONG), ("dy", wt.LONG), ("mouseData", wt.DWORD), ("dwFlags", wt.DWORD),
                    ("time", wt.DWORD), ("dwExtraInfo", ctypes.c_void_p)]

    class INPUT(ctypes.Structure):
        _fields_ = [("type", wt.DWORD), ("mi", MOUSEINPUT), ("pad", ctypes.c_byte * 8)]

    inp = INPUT(0, MOUSEINPUT(0, 0, 0, 0x0001, 0, None))  # relative move by 0,0
    sent = user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
    print(f"SetCursorPos -> {bool(ok)} (error {err}); SendInput -> {sent} event(s) accepted "
          f"(error {ctypes.get_last_error()})")


def main():
    title, out = sys.argv[1], sys.argv[2]
    rest = sys.argv[3:]
    os.makedirs(out, exist_ok=True)
    print(f"driver on desktop: {desktop_name()}")

    if "--cursor" in rest:
        x, y = map(int, rest[rest.index("--cursor") + 1].split(","))
        try_mouse(x, y)

    t = time.time()
    tops = Desktop(backend="uia").windows()
    print(f"UIA top-level windows ({time.time() - t:.2f}s): {[w.window_text() for w in tops]}")
    win = next(w for w in tops if title.lower() in w.window_text().lower())
    print(f"target: '{win.window_text()}' class={win.class_name()} pid={win.process_id()}")

    if rest and rest[0] == "invoke":
        name = rest[1]
        ctrl = next(c for c in win.descendants() if c.window_text() == name)
        info = ctrl.element_info
        print(f"acting on {info.control_type} '{name}' (automation id '{info.automation_id}')")
        iface = ctrl.iface_invoke if ctrl.is_keyboard_focusable() and _has(ctrl, "iface_invoke") else None
        if iface:
            iface.Invoke()
            print("  -> Invoke pattern")
        elif _has(ctrl, "iface_selection_item"):
            ctrl.iface_selection_item.Select()
            print("  -> SelectionItem pattern")
        elif _has(ctrl, "iface_expand_collapse"):
            ctrl.iface_expand_collapse.Expand()
            print("  -> ExpandCollapse pattern")
        else:
            raise SystemExit("no pattern to act with")
        time.sleep(2)
        tag = "after"
    else:
        print("controls:")
        for c in win.descendants()[:120]:
            i = c.element_info
            if i.name or i.automation_id:
                print(f"  {i.control_type:<14} name='{i.name}' id='{i.automation_id}'")
        tag = "before"

    capture_window(win.handle, os.path.join(out, f"window-{tag}.png"))
    capture_screen(os.path.join(out, f"screen-{tag}.png"))


def _has(ctrl, attr):
    try:
        getattr(ctrl, attr)
        return True
    except Exception:
        return False


if __name__ == "__main__":
    main()
