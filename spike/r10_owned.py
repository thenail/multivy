"""R10: owned windows in place of tool windows (DESIGN.md section 9).

Instance windows are made tool windows to keep them off the taskbar, out of Alt+Tab and out of tiling tools' hands, but
that leaves apps with a standard caption with only a small close button. An owned window - owner set with
GWLP_HWNDPARENT from another process - is also off the taskbar and out of Alt+Tab, and keeps its own caption. Here, on
the hidden desktop: an owner window in a separate process (as the host would make one, each on a thread of its own), two
apps with a standard caption (System Information, Character Map) owned by it, then:
  - the owner took, the style untouched, the window still answering;
  - maximize and minimize through the window's own commands;
  - the owner's process killed: the apps' windows must stay (if they went with it, a Multivy crash would close the apps);
  - ownership given back (owner 0) works too.
Pictures of the windows in out/r10."""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import driver  # noqa: E402

u32 = ctypes.WinDLL("user32", use_last_error=True)
u32.GetWindow.restype = wt.HWND
u32.GetWindow.argtypes = [wt.HWND, wt.UINT]
u32.SetWindowLongPtrW.restype = ctypes.c_ssize_t
u32.SetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int, ctypes.c_ssize_t]
u32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
u32.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
u32.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM, wt.UINT, wt.UINT, ctypes.POINTER(ctypes.c_size_t)]
u32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
u32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
u32.IsWindow.argtypes = [wt.HWND]
u32.IsWindowVisible.argtypes = [wt.HWND]
u32.IsIconic.argtypes = [wt.HWND]
u32.IsZoomed.argtypes = [wt.HWND]
u32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "r10")
os.makedirs(OUT, exist_ok=True)
START = time.time()
failures = []

OWNER = r'''
import ctypes, ctypes.wintypes as wt, sys, threading
u32 = ctypes.WinDLL("user32")
u32.CreateWindowExW.restype = wt.HWND
u32.CreateWindowExW.argtypes = [wt.DWORD, wt.LPCWSTR, wt.LPCWSTR, wt.DWORD, ctypes.c_int, ctypes.c_int, ctypes.c_int,
                                ctypes.c_int, wt.HWND, wt.HMENU, wt.HINSTANCE, wt.LPVOID]
def run():
    h = u32.CreateWindowExW(0, "Static", "Multivy.Owner", 0x80000000, 0, 0, 0, 0, None, None, None, None)  # WS_POPUP, hidden
    print(int(h), flush=True)
    msg = wt.MSG()
    while u32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        u32.TranslateMessage(ctypes.byref(msg)); u32.DispatchMessageW(ctypes.byref(msg))
for _ in range(int(sys.argv[1])):
    threading.Thread(target=run, daemon=True).start()
import time
time.sleep(600)
'''


def log(text):
    print(f"{time.time() - START:6.1f}  {text}", flush=True)


def check(ok, text):
    log(("ok    " if ok else "FAIL  ") + text)
    if not ok:
        failures.append(text)


def top_windows(pid):
    found = []

    def each(hwnd, _):
        p = wt.DWORD()
        u32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        style = u32.GetWindowLongPtrW(hwnd, -16)
        if p.value == pid and u32.IsWindowVisible(hwnd) and style & 0x00C00000:  # WS_CAPTION
            found.append(hwnd)
        return True
    u32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def wait(fn, seconds, what):
    end = time.time() + seconds
    while time.time() < end:
        v = fn()
        if v:
            return v
        time.sleep(0.2)
    raise TimeoutError(what)


def answers(hwnd):
    r = ctypes.c_size_t()
    return bool(u32.SendMessageTimeoutW(hwnd, 0, 0, 0, 0x0002, 2000, ctypes.byref(r)))  # WM_NULL, SMTO_ABORTIFHUNG


def rect(hwnd):
    r = wt.RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(r))
    return (r.left, r.top, r.right, r.bottom)


def picture(hwnd, name):
    w, h, data = driver.composite(*rect(hwnd))
    driver.write_png(os.path.join(OUT, name), w, h, data)


owner_proc = subprocess.Popen([sys.executable, "-c", OWNER, "2"], stdout=subprocess.PIPE, text=True)
owners = [int(owner_proc.stdout.readline()) for _ in range(2)]
log(f"owners {[hex(o) for o in owners]} in pid {owner_proc.pid}")

apps = []
for exe in (r"C:\Windows\System32\msinfo32.exe", r"C:\Windows\System32\charmap.exe"):
    p = subprocess.Popen([exe])
    hwnd = wait(lambda: top_windows(p.pid), 20, exe)[0]
    apps.append((os.path.basename(exe), p, hwnd))
    log(f"{os.path.basename(exe)}: window {hwnd:X} at {rect(hwnd)}")
time.sleep(2)

for (name, p, hwnd), owner in zip(apps, owners):
    style, ex = u32.GetWindowLongPtrW(hwnd, -16), u32.GetWindowLongPtrW(hwnd, -20)
    picture(hwnd, f"{name}-before.png")
    ctypes.set_last_error(0)
    u32.SetWindowLongPtrW(hwnd, -8, owner)  # GWLP_HWNDPARENT: the owner
    err = ctypes.get_last_error()
    got = u32.GetWindow(hwnd, 4)  # GW_OWNER
    check(got == owner, f"{name}: owned by the other process's window (error {err})")
    check(u32.GetWindowLongPtrW(hwnd, -16) == style and u32.GetWindowLongPtrW(hwnd, -20) == ex,
          f"{name}: style untouched (ex {ex:X})")
    check(answers(hwnd), f"{name}: answers")
    time.sleep(0.5)
    picture(hwnd, f"{name}-owned.png")

name, p, hwnd = apps[0]
u32.PostMessageW(hwnd, 0x0112, 0xF030, 0)  # SC_MAXIMIZE
time.sleep(1)
check(u32.IsZoomed(hwnd), f"{name}: maximized by its own command, at {rect(hwnd)}")
picture(hwnd, f"{name}-maximized.png")
u32.PostMessageW(hwnd, 0x0112, 0xF120, 0)  # SC_RESTORE
time.sleep(1)
u32.PostMessageW(hwnd, 0x0112, 0xF020, 0)  # SC_MINIMIZE
time.sleep(1)
check(u32.IsIconic(hwnd), f"{name}: minimized, at {rect(hwnd)}")
u32.PostMessageW(hwnd, 0x0112, 0xF120, 0)
time.sleep(1)
check(not u32.IsIconic(hwnd) and u32.IsWindowVisible(hwnd), f"{name}: restored, at {rect(hwnd)}")

# One owner window closed (DestroyWindow), as Multivy quitting would.
name, p, hwnd = apps[1]
u32.PostMessageW(owners[1], 0x0010, 0, 0)  # WM_CLOSE
time.sleep(1.5)
check(not u32.IsWindow(owners[1]), "the owner window closed")
check(u32.IsWindow(hwnd) and u32.IsWindowVisible(hwnd) and answers(hwnd),
      f"{name}: window still there after its owner window was closed; owner now {u32.GetWindow(hwnd, 4) or 0:X}")
u32.SetWindowLongPtrW(hwnd, -8, owners[0])

# The owner's process killed, as a crash would.
owner_proc.kill()
owner_proc.wait()
time.sleep(2)
for name, p, hwnd in apps:
    alive = u32.IsWindow(hwnd)
    check(alive and u32.IsWindowVisible(hwnd), f"{name}: window still there after the owner's process died "
                                               f"(exists {bool(alive)}, process running {p.poll() is None})")
    if alive:
        check(answers(hwnd), f"{name}: answers after; owner now {u32.GetWindow(hwnd, 4) or 0:X}")

# A new owner, then given back.
owner_proc = subprocess.Popen([sys.executable, "-c", OWNER, "1"], stdout=subprocess.PIPE, text=True)
owner = int(owner_proc.stdout.readline())
name, p, hwnd = apps[1]
if u32.IsWindow(hwnd):
    u32.SetWindowLongPtrW(hwnd, -8, owner)
    check(u32.GetWindow(hwnd, 4) == owner, f"{name}: owned again")
    u32.SetWindowLongPtrW(hwnd, -8, 0)
    check(not u32.GetWindow(hwnd, 4), f"{name}: given back (no owner)")
owner_proc.kill()

for name, p, hwnd in apps:
    p.kill()
log("FAILED: " + "; ".join(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
