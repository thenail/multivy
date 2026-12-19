"""M3: a single-instance app already running outside the instance. Adding it to the taskbar through the picker, then
starting it in the instance: Multivy reports that the start went to the copy outside."""
import os
import subprocess
import sys
import threading
import ctypes
import ctypes.wintypes as wt
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from pywinauto import Desktop  # noqa: E402
from m3_helpers import *  # noqa: E402,F403


user32.GetDlgItem.restype = wt.HWND
user32.GetDlgItem.argtypes = [wt.HWND, ctypes.c_int]
user32.FindWindowExW.restype = wt.HWND
user32.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]
user32.SendMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPCWSTR]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]


def run(win, main):
    pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
    single = os.path.join(os.path.dirname(os.path.abspath(__file__)), "single.py")
    lnk = os.path.join(SCRATCH, "Single test.lnk")
    subprocess.run(["powershell", "-NoProfile", "-Command",
                    f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{lnk}'); $s.TargetPath='{pythonw}'; "
                    f"$s.Arguments='\"{single}\"'; $s.Save()"], check=True)
    outside = subprocess.Popen([pythonw, single])
    h.wait(lambda: user32.FindWindowW(None, "Single test"), 10, "the outside copy")

    win.child_window(title="Add an app", control_type="Button").invoke()
    item = h.wait(lambda: [i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
                           if i.element_info.name.startswith("A program")], 5, "the add menu")[0]
    # The picker is modal: the invoke only returns once it is closed.
    threading.Thread(target=lambda: item.invoke(), daemon=True).start()
    picker = h.wait(lambda: user32.FindWindowW("#32770", "Add a program to this instance's taskbar"), 10, "file dialog")
    # Window messages, not UI Automation: with the picker modal inside a WinUI click handler, UI Automation can't
    # reach the process.
    time.sleep(1)
    name_box = user32.GetDlgItem(picker, 1148)
    edit = user32.FindWindowExW(name_box, None, "ComboBox", None) or name_box
    edit = user32.FindWindowExW(edit, None, "Edit", None) or edit
    user32.SendMessageW(edit, 0x000C, 0, lnk)        # WM_SETTEXT
    user32.PostMessageW(user32.GetDlgItem(picker, 1), 0x00F5, 0, 0)   # BM_CLICK
    h.wait(lambda: win.child_window(title="Single test", control_type="Button").exists(), 10, "the new pin")
    h.log("pin added")
    win.child_window(title="Single test", control_type="Button").invoke()
    problem = win.child_window(auto_id="LaunchProblem")

    def texts():
        return [t.window_text() for t in problem.wrapper_object().descendants(control_type="Text")]
    h.wait(lambda: "outside" in " ".join(texts()), 25, "the hand-off reported")
    h.log(f"reported: {texts()}")
    shot(main, "6-handed-off.png")
    return outside


if __name__ == "__main__":
    h.fresh_start()
    win = h.main_window()
    main = win.wrapper_object().handle
    win.child_window(auto_id="EmptyNewButton").invoke()
    h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
    win.child_window(auto_id="NewName").set_edit_text("Hand-off")
    win.child_window(auto_id="CreateButton").invoke()
    h.wait(lambda: h.text_of(win, "InstanceName") == "Hand-off", 5, "instance page")
    run(win, main).kill()
    h.kill_multivy()
    for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
        if "instances:" in line:
            print("   ", line[14:220])
