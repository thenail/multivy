"""Full window mode test: shows the Multivy desktop on the real screen for a few
seconds, captures it while it is shown, then switches back to the user's desktop.

A separate watchdog process switches back to the user's desktop after 20 s
whatever happens to this script. Ctrl+Alt+Del is the manual way out.
"""
import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import time

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.OpenDesktopW.restype = wt.HANDLE
user32.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
user32.SwitchDesktop.argtypes = [wt.HANDLE]
DESKTOP_SWITCHDESKTOP = 0x0100

WATCHDOG = r"""
import ctypes, ctypes.wintypes as wt, time
u = ctypes.WinDLL("user32")
u.OpenDesktopW.restype = wt.HANDLE
u.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
u.SwitchDesktop.argtypes = [wt.HANDLE]
time.sleep(20)
u.SwitchDesktop(u.OpenDesktopW("Default", 0, False, 0x0100))
"""


def switch(name):
    h = user32.OpenDesktopW(name, 0, False, DESKTOP_SWITCHDESKTOP)
    ok = user32.SwitchDesktop(h)
    return ok, ctypes.get_last_error()


def run_on_multivy(*args):
    out = subprocess.run([sys.executable, "multivy.py", "run", *args], capture_output=True, text=True, encoding="utf-8", errors="replace")
    return out.stdout.strip().splitlines()


subprocess.Popen([sys.executable, "-c", WATCHDOG], creationflags=0x00000008 | 0x08000000)  # DETACHED_PROCESS | CREATE_NO_WINDOW

t0 = time.time()
print("switch to Multivy:", switch("Multivy"))
try:
    time.sleep(3)
    print(*run_on_multivy(sys.executable, "-c",
                          "import driver; driver.capture_screen(r'C:\\Dev\\Multivy\\spike\\out\\full\\screen.png')"), sep="\n")
    print(*run_on_multivy(sys.executable, r"C:\Dev\Multivy\spike\children.py", "MultivyProbe - Untitled",
                          r"C:\Dev\Multivy\spike\out\full\editor-shown.png")[-3:], sep="\n")
    time.sleep(max(0, 10 - (time.time() - t0)))
finally:
    print("switch back:", switch("Default"), f"after {time.time() - t0:.1f}s")

time.sleep(2)
print(*run_on_multivy(sys.executable, r"C:\Dev\Multivy\spike\children.py", "MultivyProbe - Untitled",
                      r"C:\Dev\Multivy\spike\out\full\editor-hidden-again.png")[-3:], sep="\n")
