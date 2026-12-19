"""M3: what a background process may do to the z-order of a foreground window and another app's window - the case
the keeper hit: the view's window foreground, an instance window under it."""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

user32.GetWindow.restype = wt.HWND
user32.GetWindow.argtypes = [wt.HWND, wt.UINT]
user32.GetTopWindow.restype = wt.HWND
user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.GetForegroundWindow.restype = wt.HWND
NOMOVE_NOSIZE_NOACTIVATE = 0x1 | 0x2 | 0x10


def order(*hwnds):
    pos, w, i = {}, user32.GetTopWindow(None), 0
    while w and i < 5000:
        if w in hwnds:
            pos[w] = i
        w = user32.GetWindow(w, 2)
        i += 1
    return [pos.get(x) for x in hwnds]


# Two plain windows of other processes: one foreground (the "view's window"), one under it (the "instance window").
def notepadish(title):
    return subprocess.Popen([sys.executable, "-c",
                             f"import tkinter;r=tkinter.Tk();r.title('{title}');r.geometry('500x300+200+200');r.mainloop()"])


a = notepadish("Raise test owner")
b = notepadish("Raise test instance")
owner = h.wait(lambda: user32.FindWindowW(None, "Raise test owner"), 10, "owner")
inst = h.wait(lambda: user32.FindWindowW(None, "Raise test instance"), 10, "instance")
time.sleep(1)
# The owner foreground, on top.
user32.keybd_event(0x12, 0, 0, 0)
user32.SetForegroundWindow(owner)
user32.keybd_event(0x12, 0, 2, 0)
time.sleep(0.5)
h.log(f"start: foreground is owner {user32.GetForegroundWindow() == owner}; owner, instance at {order(owner, inst)}")
user32.SetWindowPos(inst, owner, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)   # instance under owner
time.sleep(0.3)
h.log(f"instance put under: {order(owner, inst)}")

ok = user32.SetWindowPos(inst, None, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)   # HWND_TOP = 0
time.sleep(0.3)
h.log(f"HWND_TOP from a background process: ok {ok}, now {order(owner, inst)}")

user32.SetWindowPos(inst, owner, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)
time.sleep(0.3)
above = user32.GetWindow(owner, 3)  # GW_HWNDPREV
ok = user32.SetWindowPos(inst, above, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)
time.sleep(0.3)
h.log(f"after the window above the owner: ok {ok}, now {order(owner, inst)}")

user32.SetWindowPos(inst, owner, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)
time.sleep(0.3)
ok = user32.SetWindowPos(owner, inst, 0, 0, 0, 0, NOMOVE_NOSIZE_NOACTIVATE)
time.sleep(0.3)
h.log(f"owner put under the instance: ok {ok}, now {order(owner, inst)}; foreground still owner {user32.GetForegroundWindow() == owner}")
a.kill()
b.kill()
