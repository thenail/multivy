"""M1 end to end, through UI Automation (no mouse): create an instance, start VS Code from its taskbar, see it
run in the instance's job, stop it, and open the tray flyout. Uses a throwaway data folder (MULTIVY_DATA).

    python m1_e2e.py
"""
import ctypes
import json
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import driver  # noqa: E402  (per-monitor DPI, PrintWindow)
import m1_e2e_helpers as h  # noqa: E402  (also: refuses to run outside the harness)
from pywinauto import Desktop  # noqa: E402

EXE = r"C:\Dev\Multivy\build\x64\Debug\Multivy\Multivy.exe"
DATA = r"C:\Users\krist\AppData\Local\Temp\claude\d6d5f6375fe6fe1a\e85b0a48-15a9-4280-9510-43a366346ad1\scratchpad\mvdata"
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "m1")
os.makedirs(OUT, exist_ok=True)
T0 = time.time()


def log(msg):
    print(f"{time.time() - T0:6.1f}  {msg}", flush=True)


def wait(cond, seconds, what):
    end = time.time() + seconds
    while time.time() < end:
        try:
            r = cond()
            if r:
                return r
        except Exception:
            pass
        time.sleep(0.25)
    raise TimeoutError(what)


def main_window():
    return Desktop(backend="uia").window(title="Multivy", class_name="WinUIDesktopWin32WindowClass", found_index=0)


def shot(win, name):
    handle = win.handle if hasattr(win, "handle") else win.wrapper_object().handle
    driver.capture_window(handle, os.path.join(OUT, name))


def text_of(win, auto_id):
    return win.child_window(auto_id=auto_id).wrapper_object().window_text()


shutil.rmtree(DATA, ignore_errors=True)
env = dict(os.environ, MULTIVY_DATA=DATA)
env = {k: v for k, v in env.items() if not k.upper().startswith(("ELECTRON_", "VSCODE_"))}
subprocess.Popen([EXE], env=env)
wait(lambda: main_window().exists(), 15, "main window")
win = main_window()
log("main window open")
shot(win, "1-empty.png")

# Create an instance.
win.child_window(auto_id="EmptyNewButton").invoke()
wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new instance page")
win.child_window(auto_id="NewName").set_edit_text("Test game")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
wait(lambda: os.path.exists(os.path.join(DATA, "instances.json")), 5, "instances.json")
saved = json.load(open(os.path.join(DATA, "instances.json"), encoding="utf-8"))["instances"]
log(f"instances.json: {[(i['id'], i['name'], i['color'], i['slot'], len(i['taskbar'])) for i in saved]}")
wait(lambda: text_of(win, "InstanceName") == "Test game", 5, "instance page")
log(f"instance page: {text_of(win, 'InstanceName')!r}, {text_of(win, 'InstanceStatus')!r}")
time.sleep(0.5)
shot(win, "2-instance.png")

# A duplicate name is refused.
h.select_nav(win, "New instance")
wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new instance page")
win.child_window(auto_id="NewName").set_edit_text("test GAME")
win.child_window(auto_id="CreateButton").invoke()
problem = wait(lambda: text_of(win, "NewProblem"), 5, "duplicate refused")
log(f"duplicate name: {problem!r}")
h.select_nav(win, "Test game")

# Start VS Code from the instance's taskbar.
wait(lambda: text_of(win, "InstanceName") == "Test game", 5, "instance page again")
code = win.child_window(title="Visual Studio Code", control_type="Button")
explorer = win.child_window(title="File Explorer", control_type="Button")
log(f"taskbar: VS Code enabled={code.wrapper_object().is_enabled()}, File Explorer enabled={explorer.wrapper_object().is_enabled()}")
code.invoke()
status = wait(lambda: "Running" in text_of(win, "InstanceStatus") and text_of(win, "InstanceStatus"), 30, "running")
log(f"after starting VS Code: {status!r}")
time.sleep(6)
procs = subprocess.run(["powershell", "-NoProfile", "-Command",
                        "Get-CimInstance Win32_Process -Filter \"Name='Code.exe'\" | Where-Object { $_.CommandLine -match 'mvdata' } | "
                        "Select-Object -First 1 -ExpandProperty CommandLine"], capture_output=True, text=True).stdout.strip()
log(f"VS Code's command line: {procs[:220]}")
log(f"status a little later: {text_of(win, 'InstanceStatus')!r}")
shot(win, "3-running.png")

# Stop it.
win.child_window(auto_id="StopButton").invoke()
log(f"stopping: {text_of(win, 'InstanceStatus')!r}")
status = wait(lambda: text_of(win, "InstanceStatus").startswith("Not running") and text_of(win, "InstanceStatus"), 20, "stopped")
log(f"after Stop: {status!r}")

# Rename, through its dialog.
win.child_window(auto_id="RenameButton").invoke()
dialog = win.child_window(title="Rename instance", control_type="Window")
wait(lambda: dialog.exists(), 5, "rename dialog")
dialog.child_window(control_type="Edit").wrapper_object().set_edit_text("Renamed game")
dialog.child_window(title="Rename", control_type="Button").invoke()
wait(lambda: text_of(win, "InstanceName") == "Renamed game", 5, "renamed")
saved = json.load(open(os.path.join(DATA, "instances.json"), encoding="utf-8"))["instances"]
log(f"after rename: page {text_of(win, 'InstanceName')!r}, file {[i['name'] for i in saved]}")

# Delete, through its confirmation.
win.child_window(auto_id="DeleteButton").invoke()
dialog = win.child_window(title="Delete Renamed game?", control_type="Window")
wait(lambda: dialog.exists(), 5, "delete dialog")
dialog.child_window(title="Delete", control_type="Button").invoke()
wait(lambda: not json.load(open(os.path.join(DATA, "instances.json"), encoding="utf-8"))["instances"], 5, "deleted")
log(f"after delete: file empty, empty page shown: {win.child_window(auto_id='EmptyNewButton').exists()}")

# Quit, then start the host with the flyout open and pinned.
h.select_nav(win, "Settings")
time.sleep(0.5)
# Through the whole tree: the Settings page is long, and a direct search misses what is scrolled out of view.
h.wait(lambda: [c for c in win.wrapper_object().descendants() if c.element_info.automation_id == "QuitButton"], 15, "Quit")[0].invoke()
wait(lambda: not subprocess.run(["tasklist", "/FI", "IMAGENAME eq Multivy.exe"], capture_output=True, text=True).stdout.count("Multivy.exe"), 10, "quit")
log("quit")
subprocess.Popen([EXE, "--show", "--pin"], env=env)
time.sleep(4)
flyouts = [w for w in Desktop(backend="uia").windows(class_name="WinUIDesktopWin32WindowClass") if w.window_text() == "Multivy"]
for w in flyouts:
    shot(w, "4-flyout.png")
log(f"flyout windows: {len(flyouts)}")
trace = open(os.path.join(DATA, "trace.txt"), encoding="utf-8").read().splitlines()
log("trace (instances): " + " | ".join(l[14:] for l in trace if "instances:" in l))
h.kill_multivy()
