"""M3.5: dragging a window of the user's into an instance's view, and back out.

A real drag needs the mouse; this raises the same events a drag does (EVENT_SYSTEM_MOVESIZESTART/END, through
NotifyWinEvent) around a move, with the pointer parked over the drop point for that moment and put back after.
"""
import ctypes
import ctypes.wintypes as wt
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.NotifyWinEvent.argtypes = [wt.DWORD, wt.HWND, wt.LONG, wt.LONG]
MOVESIZESTART, MOVESIZEEND = 0x000A, 0x000B


def drag(hwnd, to_x, to_y):
    """A move of hwnd's top-left corner to (to_x, to_y), dropped with the pointer just inside its caption."""
    saved = wt.POINT()
    user32.GetCursorPos(ctypes.byref(saved))
    user32.NotifyWinEvent(MOVESIZESTART, hwnd, 0, 0)
    user32.SetWindowPos(hwnd, None, to_x, to_y, 0, 0, 0x1 | 0x4 | 0x10)
    user32.SetCursorPos(to_x + 60, to_y + 15)
    user32.NotifyWinEvent(MOVESIZEEND, hwnd, 0, 0)
    time.sleep(0.4)
    user32.SetCursorPos(saved.x, saved.y)


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Drag")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Drag", 5, "instance page")
time.sleep(1)

# A window of the user's, outside every instance.
app = subprocess.Popen([sys.executable, "-c",
                        "import tkinter;r=tkinter.Tk();r.title('Dragged in');r.geometry('480x260+40+40');r.mainloop()"])
mine = h.wait(lambda: user32.FindWindowW(None, "Dragged in"), 10, "the user's window")
time.sleep(1)
m = window_rect(main)
h.log(f"main {m}; the user's window {frame(mine)}, tool window {tool(mine)}")

# Dropped on the view.
drag(mine, (m[0] + m[2]) // 2 - 200, (m[1] + m[3]) // 2 - 100)
time.sleep(1)
h.log(f"dropped on the view: tool window {tool(mine)}, frame {frame(mine)}")
names = [b.element_info.name for b in win.wrapper_object().descendants(control_type="Button")]
h.log(f"on the instance's taskbar: {'Dragged in' in names}")
shot(main, "14-dragged-in.png")

# Moving the main window: it follows, as the instance's own do.
before = frame(mine)
user32.SetWindowPos(main, None, m[0] + 60, m[1] + 40, 0, 0, 0x1 | 0x4 | 0x10)
time.sleep(0.8)
after = frame(mine)
h.log(f"main moved by (60, 40): the window moved by ({after[0] - before[0]}, {after[1] - before[1]})")

# Dragged back out.
drag(mine, 40, 40)
time.sleep(1)
h.log(f"dragged out: tool window {tool(mine)}, visible {bool(user32.IsWindowVisible(mine))}, frame {frame(mine)}")
names = [b.element_info.name for b in win.wrapper_object().descendants(control_type="Button")]
h.log(f"still on the instance's taskbar: {'Dragged in' in names}")

# A resize that ends over the view doesn't bring it in.
user32.NotifyWinEvent(MOVESIZESTART, mine, 0, 0)
m = window_rect(main)
user32.SetWindowPos(mine, None, 0, 0, (m[0] + m[2]) // 2, 400, 0x2 | 0x4 | 0x10)
saved = wt.POINT()
user32.GetCursorPos(ctypes.byref(saved))
user32.SetCursorPos((m[0] + m[2]) // 2 - 5, 300)
user32.NotifyWinEvent(MOVESIZEEND, mine, 0, 0)
time.sleep(0.4)
user32.SetCursorPos(saved.x, saved.y)
time.sleep(0.6)
h.log(f"resized across the view: tool window {tool(mine)}")

app.kill()
h.kill_multivy()
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "borrow" in line or "gave back" in line:
        print("   ", line[14:200])
