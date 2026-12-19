"""M3.6 end to end: saving, closing and restoring an instance.

    python m36_e2e.py [--unity]

VS Code, the folder view and Edge in an instance. The folder view is put in a place of its own (as a user's drag
would) and browsed to a subfolder. Pause: windows hidden, every thread frozen. Resume: back, in place. Stop, then
Start: the folder view comes back in its place at the subfolder, VS Code filling the view, Edge restoring its session.
With --unity: the probe project's editor, and "Save Unity scenes, then stop".
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from pywinauto import Desktop  # noqa: E402
from m3_helpers import *  # noqa: E402,F403
import m35_e2e as m35  # noqa: E402

user32.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wt.UINT]
user32.NotifyWinEvent.argtypes = [wt.DWORD, wt.HWND, wt.LONG, wt.LONG]
user32.GetDlgItem.restype = wt.HWND
user32.SendMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPCWSTR]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
UNITY = "--unity" in sys.argv
FOLDER = r"C:\Dev\Multivy"


def capped():
    """The instance's job held to a share of the processor: (on, rate in hundredths of a percent)."""
    k32 = ctypes.WinDLL("kernel32")
    k32.OpenJobObjectW.restype = wt.HANDLE
    k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
    job = k32.OpenJobObjectW(0x0004, False, h.JOB_PREFIX + "i1")
    info = (wt.DWORD * 2)()
    k32.QueryInformationJobObject(job, 15, ctypes.byref(info), ctypes.sizeof(info), None)
    k32.CloseHandle(job)
    return bool(info[0] & 1), info[1]


def place_by_hand(hwnd, left, top, width, height):
    """What the user's drag or resize does, as far as Multivy sees it."""
    user32.NotifyWinEvent(0x000A, hwnd, 0, 0)
    user32.SetWindowPos(hwnd, None, left, top, width, height, 0x4 | 0x10)
    user32.NotifyWinEvent(0x000B, hwnd, 0, 0)


def edge_window():
    found = [w for w in m35.windows_of_class("Chrome_WidgetWin_1") if m35.in_job(m35.pid_of(w)) and
             frame(w)[2] - frame(w)[0] > 300 and "Edge" in title(w)]
    return found[0] if found else None


def reopen():
    return json.load(open(os.path.join(h.DATA, "instances.json"), encoding="utf-8"))["instances"][0]["reopen"]


h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Keep")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT if UNITY else FOLDER)
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Keep", 5, "instance page")

win.child_window(title="Visual Studio Code", control_type="Button", found_index=0).invoke()
vs = h.wait(vscode, 40, "VS Code")[0]
m35.add_program(win, main, r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe")
m35.start_pin(win, "Microsoft Edge")
edge = h.wait(edge_window, 30, "Edge")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv = h.wait(folder_view, 15, "folder view")[0]
if UNITY:
    win.child_window(title="Unity", control_type="Button", found_index=0).invoke()
    time.sleep(1)
    win.child_window(title="MultivyProbe", control_type="MenuItem").invoke()
    h.wait(editor, 240, "editor")
time.sleep(3)

# The folder view: a place of its own, and a subfolder.
area = frame(vs)   # VS Code fills the view
place_by_hand(fv, area[0] + 80, area[1] + 60, 900, 600)
time.sleep(0.8)
box = user32.GetDlgItem(fv, 104)
sub = os.path.join(PROJECT if UNITY else FOLDER, "Assets" if UNITY else "spike")
user32.SendMessageW(box, 0x000C, 0, sub)
user32.PostMessageW(box, 0x0100, 0x0D, 0)   # Enter
h.wait(lambda: title(fv) == os.path.basename(sub), 10, "the folder view in the subfolder")
placed = frame(fv)
h.log(f"view {area}; folder view placed at {placed}, showing {title(fv)!r}")

# Pause.
fv_pid, code_pid = m35.pid_of(fv), m35.pid_of(vs)
win.child_window(title="Pause", control_type="Button").invoke()
time.sleep(2)
h.log(f"paused: status {h.text_of(win, 'InstanceStatus')!r}; visible: VS Code {bool(user32.IsWindowVisible(vs))}, "
      f"folder view {bool(user32.IsWindowVisible(fv))}, Edge {bool(user32.IsWindowVisible(edge))}")
h.log(f"  the instance's processor cap (on, 1/100 %): {capped()}")
user32.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM, wt.UINT, wt.UINT, ctypes.c_void_p]
t0 = time.time()
answered = user32.SendMessageTimeoutW(fv, 0, 0, 0, 0x2, 5000, None)
h.log(f"  the paused folder view still answers a message: {bool(answered)} in {time.time() - t0:.2f}s")
shot(main, "15-paused.png")

# Resume.
win.child_window(title="Resume", control_type="Button").invoke()
time.sleep(2)
h.log(f"resumed: status {h.text_of(win, 'InstanceStatus')!r}; visible: VS Code {bool(user32.IsWindowVisible(vs))}, "
      f"folder view {bool(user32.IsWindowVisible(fv))}; folder view at {frame(fv)} (was {placed}); "
      f"cap: {capped()}")
user32.SendMessageW(box, 0x000C, 0, sub)   # it answers again
h.log(f"  the folder view answers: {title(fv)!r}")

# Stop - with Unity, saving its scenes first.
if UNITY:
    stop = win.child_window(auto_id="StopButton").wrapper_object()
    stop.expand()
    time.sleep(0.8)
    [i for i in Desktop(backend="uia").window(handle=main).descendants(control_type="MenuItem")
     if i.element_info.name.startswith("Save Unity scenes")][0].invoke()
    # An untitled scene: Unity asks for a name. Answered as the user would, with window messages.
    unity_pids = {p for p, c in processes("Unity.exe") if "MultivyProbe" in c and "-batchmode" not in c}
    save_as = None
    for _ in range(30):
        found = [w for w in top_windows(unity_pids, "#32770", min_width=0)]
        if found:
            save_as = found[0]
            break
        if h.text_of(win, "InstanceStatus").startswith("Not running"):
            break
        time.sleep(0.5)
    if save_as:
        h.log(f"Unity asks where to save: {title(save_as)!r}")
        time.sleep(1)
        # The file name box: the dialog's first Edit, whatever its id (old- and new-style dialogs differ).
        edits = []

        def each(hwnd, _):
            n = ctypes.create_unicode_buffer(32)
            user32.GetClassNameW(hwnd, n, 32)
            if n.value == "Edit" and user32.IsWindowVisible(hwnd):
                edits.append(hwnd)
            return True
        user32.EnumChildWindows(save_as, ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
        h.log(f"  its name boxes: {[hex(e) for e in edits]}")
        if edits:
            user32.SendMessageW(edits[0], 0x000C, 0, os.path.join(PROJECT, "Assets", "Probe.unity"))
            user32.PostMessageW(user32.GetDlgItem(save_as, 1), 0x00F5, 0, 0)
else:
    dismiss_dialogs()
    win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
entries = reopen()
h.log("stopped; reopen list:")
for e in entries:
    h.log(f"    {e['pin']}: target {e.get('target', '')!r}, place {e.get('place')}")

# Start: back as they were.
win.child_window(auto_id="StartButton").invoke()
fv2 = h.wait(folder_view, 30, "folder view again")[0]
vs2 = h.wait(vscode, 60, "VS Code again")[0]
h.wait(edge_window, 30, "Edge again")
if UNITY:
    h.wait(editor, 240, "editor again")
time.sleep(4)
area2 = frame(vs2)
h.log(f"started again: folder view at {frame(fv2)} showing {title(fv2)!r}; VS Code {area2}")
h.log(f"  the folder view's place in the view: before {(placed[0] - area[0], placed[1] - area[1])}, "
      f"now {(frame(fv2)[0] - area2[0], frame(fv2)[1] - area2[1])}")
edge_cmd = [c for p, c in processes("msedge.exe") if "mvdata" in c and "--type=" not in c]
h.log(f"  Edge restores its session: {any('--restore-last-session' in c for c in edge_cmd)}")
shot(main, "16-restored.png")
dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped again")
h.kill_multivy()
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "instances:" in line and ("paus" in line or "resum" in line or "where it was" in line or "saved" in line
                                 or "stopp" in line):
        print("   ", line[14:200])
h.log("done")
