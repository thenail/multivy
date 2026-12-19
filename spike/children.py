"""Runs ON the hidden desktop: lists a window's child windows and captures the
whole window by compositing PrintWindow of each visible child onto the parent's
capture (for apps like the Unity editor whose panes are separate D3D windows).

    python children.py <title-part> <out.png>
"""
import ctypes
import ctypes.wintypes as wt
import sys

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
import driver  # noqa: E402
user32 = driver.user32

title, out = sys.argv[1], sys.argv[2]
top = []


@ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
def each_top(h, _):
    t = ctypes.create_unicode_buffer(300)
    user32.GetWindowTextW(h, t, 300)
    if title.lower() in t.value.lower() and user32.IsWindowVisible(h):
        top.append(h)
    return True


user32.EnumWindows(each_top, 0)
hwnd = top[0]
root = wt.RECT()
user32.GetWindowRect(hwnd, ctypes.byref(root))
W, H = root.right - root.left, root.bottom - root.top
kids = []


@ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
def each_child(h, _):
    if user32.IsWindowVisible(h):
        r = wt.RECT()
        user32.GetWindowRect(h, ctypes.byref(r))
        c = ctypes.create_unicode_buffer(100)
        user32.GetClassNameW(h, c, 100)
        kids.append((h, r.left - root.left, r.top - root.top, r.right - r.left, r.bottom - r.top, c.value))
    return True


user32.EnumChildWindows(hwnd, each_child, 0)
print(f"{len(kids)} visible child windows")
for h, x, y, w, hh, cls in kids[:15]:
    print(f"  {h:#x} {cls:<28} {x},{y} {w}x{hh}")

# ask everything to paint first: a window on a desktop that isn't shown may never get WM_PAINT
RDW = 0x0001 | 0x0004 | 0x0080 | 0x0100 | 0x0400  # INVALIDATE | INTERNALPAINT | ALLCHILDREN | UPDATENOW | FRAME
user32.RedrawWindow.argtypes = [wt.HWND, ctypes.c_void_p, ctypes.c_void_p, wt.UINT]
user32.RedrawWindow(hwnd, None, None, RDW)
import time  # noqa: E402
time.sleep(2)

# parent first, then each child pasted at its offset
_, base = driver.grab(W, H, lambda mem, _: user32.PrintWindow(hwnd, mem, 2))
canvas = bytearray(base)
filled = 0
for h, x, y, w, hh, cls in kids:
    if w <= 0 or hh <= 0:
        continue
    ok, px = driver.grab(w, hh, lambda mem, _: user32.PrintWindow(h, mem, 2))
    if not ok or not driver.nonblank(px):
        continue
    filled += 1
    for row in range(hh):
        ty = y + row
        if 0 <= ty < H:
            x0, x1 = max(0, x), min(W, x + w)
            if x1 > x0:
                canvas[(ty * W + x0) * 4:(ty * W + x1) * 4] = px[(row * w + (x0 - x)) * 4:(row * w + (x1 - x)) * 4]
print(f"children with content: {filled}")
driver.write_png(out, W, H, bytes(canvas))
print("->", out)
