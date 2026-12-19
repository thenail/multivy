"""A small Win32 app for the agent-cursor spike (c1_cursors.py): buttons and a checkbox (which UI Automation can press)
and a custom-drawn canvas (which it can't). Every event it gets is appended to a log file, one line each.

    python c1_target.py <title> <log-file> <x> <y> <width> <height>
"""
import ctypes
import ctypes.wintypes as wt
import sys

user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
gdi32 = ctypes.WinDLL("gdi32", use_last_error=True)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))

LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(LRESULT, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
user32.DefWindowProcW.restype = LRESULT
user32.DefWindowProcW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.CreateWindowExW.restype = wt.HWND
user32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                   ctypes.c_int, wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID]
user32.SendMessageW.restype = LRESULT
user32.SendMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
kernel32.GetModuleHandleW.restype = wt.HMODULE


class WNDCLASSW(ctypes.Structure):
    _fields_ = [("style", wt.UINT), ("lpfnWndProc", WNDPROC), ("cbClsExtra", ctypes.c_int), ("cbWndExtra", ctypes.c_int),
                ("hInstance", wt.HINSTANCE), ("hIcon", wt.HICON), ("hCursor", wt.HANDLE), ("hbrBackground", wt.HBRUSH),
                ("lpszMenuName", wt.LPCWSTR), ("lpszClassName", wt.LPCWSTR)]


title, log_path = sys.argv[1], sys.argv[2]
x, y, w, h = (int(v) for v in sys.argv[3:7])
log = open(log_path, "a", buffering=1, encoding="utf-8")
WM_COMMAND, WM_LBUTTONDOWN, WM_LBUTTONUP, WM_DESTROY, BM_GETCHECK = 0x0111, 0x0201, 0x0202, 0x0002, 0x00F0
names = {101: "Alpha", 102: "Beta", 103: "Check"}
controls = {}


def main_proc(hwnd, msg, wparam, lparam):
    if msg == WM_COMMAND and (wparam >> 16) == 0 and (wparam & 0xFFFF) in names:   # BN_CLICKED
        ident = wparam & 0xFFFF
        extra = f" checked={user32.SendMessageW(controls[ident], BM_GETCHECK, 0, 0)}" if ident == 103 else ""
        log.write(f"click {names[ident]}{extra}\n")
    elif msg == WM_DESTROY:
        user32.PostQuitMessage(0)
    return user32.DefWindowProcW(hwnd, msg, wparam, lparam)


def canvas_proc(hwnd, msg, wparam, lparam):
    if msg in (WM_LBUTTONDOWN, WM_LBUTTONUP):
        px, py = ctypes.c_short(lparam & 0xFFFF).value, ctypes.c_short((lparam >> 16) & 0xFFFF).value
        log.write(f"canvas {'down' if msg == WM_LBUTTONDOWN else 'up'} {px},{py}\n")
    return user32.DefWindowProcW(hwnd, msg, wparam, lparam)


instance = kernel32.GetModuleHandleW(None)
procs = [WNDPROC(main_proc), WNDPROC(canvas_proc)]
for name, proc, brush in (("C1Target", procs[0], 16), ("C1Canvas", procs[1], 13)):   # COLOR_BTNFACE+1, COLOR_HIGHLIGHTTEXT+1... any
    wc = WNDCLASSW(0, proc, 0, 0, instance, None, user32.LoadCursorW(None, ctypes.c_void_p(32512)), wt.HBRUSH(brush), None, name)
    user32.RegisterClassW(ctypes.byref(wc))

WS_OVERLAPPEDWINDOW, WS_VISIBLE, WS_CHILD, WS_BORDER = 0x00CF0000, 0x10000000, 0x40000000, 0x00800000
main = user32.CreateWindowExW(0, "C1Target", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, y, w, h, None, None, instance, None)
for ident, label, style, cx in ((101, "Alpha", 0, 20), (102, "Beta", 0, 160), (103, "Check", 3, 300)):   # BS_AUTOCHECKBOX=3
    controls[ident] = user32.CreateWindowExW(0, "BUTTON", label, WS_CHILD | WS_VISIBLE | style, cx, 20, 120, 36, main,
                                             wt.HMENU(ident), instance, None)
user32.CreateWindowExW(0, "C1Canvas", "Canvas", WS_CHILD | WS_VISIBLE | WS_BORDER, 20, 80, 400, 220, main, wt.HMENU(104),
                       instance, None)
log.write(f"ready {int(main)}\n")

msg = wt.MSG()
while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
    user32.TranslateMessage(ctypes.byref(msg))
    user32.DispatchMessageW(ctypes.byref(msg))
