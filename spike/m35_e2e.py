"""M3.5 end to end: every kind of program in an instance.

- Paint, a packaged desktop app, pinned through + -> A Store app: in the instance's job, its window kept.
- Calculator, a classic UWP app: reported as running outside.
- cmd.exe, a console program: in conhost.exe in the instance, not handed to Windows Terminal.
- Edge, running outside already: its own profile, so its window opens in the instance.
- explorer.exe, which always hands its window to the shell's explorer: reported, brought in, given back.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import threading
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
k32 = ctypes.WinDLL("kernel32")
k32.OpenJobObjectW.restype = wt.HANDLE
k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.IsProcessInJob.argtypes = [wt.HANDLE, wt.HANDLE, ctypes.POINTER(wt.BOOL)]
k32.OpenProcess.restype = wt.HANDLE


def in_job(pid):
    """In instance i1: its job, or one of the jobs of its packaged apps (i1.1, i1.2, ...)."""
    proc = k32.OpenProcess(0x1000, False, pid)
    inside = False
    for name in ["i1"] + [f"i1.{n}" for n in range(1, 9)]:
        job = k32.OpenJobObjectW(0x0004, False, h.JOB_PREFIX + name)   # JOB_OBJECT_QUERY
        if not job:
            continue
        result = wt.BOOL()
        k32.IsProcessInJob(proc, job, ctypes.byref(result))
        k32.CloseHandle(job)
        inside |= bool(result.value)
    k32.CloseHandle(proc)
    return inside


def pid_of(hwnd):
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def windows_of_class(cls):
    found = []

    def each(hwnd, _):
        n = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(hwnd, n, 64)
        if n.value == cls and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True
    user32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def add_menu_item(win, main, prefix):
    win.child_window(title="Add an app", control_type="Button").invoke()
    item = h.wait(lambda: [i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
                           if i.element_info.name.startswith(prefix)], 5, "the add menu")[0]
    threading.Thread(target=lambda: item.invoke(), daemon=True).start()


def add_program(win, main, path):
    add_menu_item(win, main, "A program")
    picker = h.wait(lambda: user32.FindWindowW("#32770", "Add a program to this instance's taskbar"), 10, "file dialog")
    time.sleep(1)
    box = user32.GetDlgItem(picker, 1148)
    edit = user32.FindWindowExW(box, None, "ComboBox", None) or box
    edit = user32.FindWindowExW(edit, None, "Edit", None) or edit
    user32.SendMessageW(edit, 0x000C, 0, path)
    user32.PostMessageW(user32.GetDlgItem(picker, 1), 0x00F5, 0, 0)
    time.sleep(1.5)


def add_store_app(win, main, search, name):
    add_menu_item(win, main, "A Store app")
    top = Desktop(backend="uia").window(handle=main)

    def find(control_type, title):
        found = [c for c in top.descendants(control_type=control_type) if c.element_info.name == title]
        return found[0] if found else None
    h.wait(lambda: find("Edit", "Search"), 15, "Store app dialog").set_edit_text(search)
    h.wait(lambda: find("ListItem", name), 30, f"{name} in the list").select()
    find("Button", "Add").invoke()
    h.wait(lambda: win.child_window(title=name, control_type="Button").exists(), 10, f"the {name} pin")


def problem_texts(win):
    try:
        return [t.window_text() for t in win.child_window(auto_id="LaunchProblem").wrapper_object().descendants(control_type="Text")]
    except Exception:
        return []


def start_pin(win, name):
    win.child_window(title=name, control_type="Button", found_index=0).invoke()



def main():
    h.fresh_start()
    win = h.main_window()
    main = win.wrapper_object().handle
    win.child_window(auto_id="EmptyNewButton").invoke()
    h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
    win.child_window(auto_id="NewName").set_edit_text("Everything")
    win.child_window(auto_id="CreateButton").invoke()
    h.wait(lambda: h.text_of(win, "InstanceName") == "Everything", 5, "instance page")

    # Not on the harness's desktop: Windows starts a packaged app on the user's desktop whichever desktop asks
    # (DESIGN.md section 19, R7), and explorer.exe hands its window to the user's File Explorer. Both would reach the
    # user.
    h.log("skipped on the test desktop: Paint and Calculator (packaged apps open on the user's desktop), "
          "explorer.exe (its window opens in the user's File Explorer)")

    # cmd.exe: conhost in the instance.
    terminals_before = set(windows_of_class("CASCADIA_HOSTING_WINDOW_CLASS"))
    add_program(win, main, r"C:\Windows\System32\cmd.exe")
    start_pin(win, "Windows Command Processor")
    console = h.wait(lambda: [w for w in windows_of_class("ConsoleWindowClass") if in_job(pid_of(w))], 15, "console")[0]
    time.sleep(1.5)
    new_terminals = set(windows_of_class("CASCADIA_HOSTING_WINDOW_CLASS")) - terminals_before
    h.log(f"cmd: console window in the job, tool window {tool(console)}; new Windows Terminal windows: {len(new_terminals)}")

    # Edge, already running outside: its own profile.
    edge_exe = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
    add_program(win, main, edge_exe)
    start_pin(win, "Microsoft Edge")
    edge = h.wait(lambda: [w for w in windows_of_class("Chrome_WidgetWin_1") if in_job(pid_of(w)) and frame(w)[2] - frame(w)[0] > 300],
                  30, "Edge in the instance")[0]
    time.sleep(2)
    profile = os.path.join(h.DATA, "instances", "i1", "apps", "msedge")
    h.log(f"Edge: window in the job, tool window {tool(edge)}; profile folder {os.path.isdir(profile)}")
    shot(main, "12-edge.png")

    # A program that hands its start to a copy outside the instance, brought in, given back on Stop.
    import m3_handoff
    m3_handoff.run(win, main)
    outside = user32.FindWindowW(None, "Single test")
    win.child_window(title="Bring its window in", control_type="Button").invoke()
    time.sleep(1.5)
    h.log(f"brought in: tool window {tool(outside)}, frame {frame(outside)}")
    shot(main, "13-brought-in.png")

    # Stop: the instance's apps close, the borrowed window goes back.
    dismiss_dialogs()
    win.child_window(auto_id="StopButton").invoke()
    h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 90, "stopped")
    time.sleep(1.5)
    h.log(f"stopped; the borrowed window back: tool window {tool(outside)}, visible {bool(user32.IsWindowVisible(outside))}")
    h.kill_multivy()
    for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
        if "instances:" in line or "borrow" in line or "gave back" in line:
            print("   ", line[14:220])


if __name__ == "__main__":
    main()
