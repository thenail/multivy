"""An instance as an app of its own (Native/StartMenu.h), on the harness's hidden desktop.

The pin button puts a shortcut in Start (a test run's: the data folder's "Start Menu", never the user's) that starts
Multivy.exe --open=<id> under the instance's AppUserModelID. Running that opens the instance in a window of its own,
with that AppUserModelID and a relaunch command, so its taskbar button is the instance's. Rename renames the
shortcut; Delete removes it; the button takes it out again.
"""
import glob
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import pythoncom  # noqa: E402
from win32com.propsys import propsys, pscon  # noqa: E402
from win32com.shell import shell  # noqa: E402

FOLDER = os.path.join(h.DATA, "Start Menu")
APP_ID = "Multivy.Instance.Test.i1"
failures = []


def check(ok, what):
    h.log(f"{'ok    ' if ok else 'FAILED'}  {what}")
    if not ok:
        failures.append(what)


def shortcuts():
    return sorted(os.path.basename(p) for p in glob.glob(os.path.join(FOLDER, "*.lnk")))


def read_shortcut(path):
    link = pythoncom.CoCreateInstance(shell.CLSID_ShellLink, None, pythoncom.CLSCTX_INPROC_SERVER, shell.IID_IShellLink)
    link.QueryInterface(pythoncom.IID_IPersistFile).Load(path)
    store = link.QueryInterface(propsys.IID_IPropertyStore)
    app_id = store.GetValue(pscon.PKEY_AppUserModel_ID).GetValue()
    return link.GetPath(0)[0], link.GetArguments(), app_id


def window_props(hwnd):
    store = propsys.SHGetPropertyStoreForWindow(hwnd, propsys.IID_IPropertyStore)
    return {k: store.GetValue(getattr(pscon, "PKEY_AppUserModel_" + k)).GetValue()
            for k in ("ID", "RelaunchCommand", "RelaunchDisplayNameResource")}


h.fresh_start()
win = h.main_window()
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Shortcut game")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Shortcut game", 15, "instance page")

# 1. The pin button: a shortcut in Start.
check(not shortcuts(), "no shortcut before")
button = win.child_window(auto_id="StartMenuButton")
check(button.exists() and button.window_text() == "Add to Start menu", f"the button offers it ({button.window_text()!r})")
button.invoke()
h.wait(lambda: shortcuts(), 5, "the shortcut")
check(shortcuts() == ["Shortcut game.lnk"], f"the shortcut has the instance's name ({shortcuts()})")
target, args, app_id = read_shortcut(os.path.join(FOLDER, "Shortcut game.lnk"))
check(target.lower() == h.EXE.lower() and args == "--open=i1" and app_id == APP_ID,
      f"it opens the instance under its own AppUserModelID ({target}, {args!r}, {app_id})")
h.wait(lambda: button.window_text() == "Remove from Start menu", 5, "the button to say remove")
check(True, "the button now offers to remove it")

# 2. Rename: the shortcut follows.
win.child_window(auto_id="RenameButton").invoke()
dialog = win.child_window(title="Rename instance", control_type="Window")
h.wait(lambda: dialog.exists(), 5, "rename dialog")
dialog.child_window(control_type="Edit").wrapper_object().set_edit_text("Renamed: game?")
dialog.child_window(title="Rename", control_type="Button").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Renamed: game?", 5, "renamed")
time.sleep(1)
check(shortcuts() == ["Renamed_ game_.lnk"], f"rename renamed the shortcut, made a file name ({shortcuts()})")

# 3. What the shortcut starts: the instance in its own window, its own taskbar button.
subprocess.Popen([h.EXE, "--open=i1"], env=h.env())
own = h.wait(lambda: next((w for w in __import__("pywinauto").Desktop(backend="uia").windows()
                           if w.window_text() == "Renamed: game? – Multivy"), None), 15, "the instance's own window")
props = window_props(own.handle)
h.log(f"window properties: {props}")
check(props["ID"] == APP_ID, "the window has the instance's AppUserModelID")
check(props["RelaunchCommand"] == f'"{h.EXE}" --open=i1', "pinned, it starts the instance again")
check(props["RelaunchDisplayNameResource"] == "Renamed: game?", "pinned, it has the instance's name")

# A second time, with it open: the same window, not another.
subprocess.Popen([h.EXE, "--open=i1"], env=h.env())
time.sleep(3)
count = sum(1 for w in __import__("pywinauto").Desktop(backend="uia").windows() if w.window_text() == "Renamed: game? – Multivy")
check(count == 1, f"opened again: still one window ({count})")
import ctypes  # noqa: E402
user32 = ctypes.WinDLL("user32")
user32.PostMessageW(own.handle, 0x0010, 0, 0)   # WM_CLOSE
h.wait(lambda: not user32.IsWindow(own.handle), 5, "the own window to close")

# 4. The button takes it out; again puts it back; Delete removes it.
h.select_nav(win, "Renamed: game?")
button = win.child_window(auto_id="StartMenuButton")
button.invoke()
time.sleep(1)
check(not shortcuts(), "the button took it out of Start")
button.invoke()
h.wait(lambda: shortcuts(), 5, "the shortcut again")
win.child_window(auto_id="DeleteButton").invoke()
dialog = win.child_window(title="Delete Renamed: game??", control_type="Window")
h.wait(lambda: dialog.exists(), 5, "delete dialog")
dialog.child_window(title="Delete", control_type="Button").invoke()
time.sleep(1.5)
check(not shortcuts(), f"Delete removed the shortcut ({shortcuts()})")

# 5. A shortcut left over for an instance that's gone: the main window, no error.
subprocess.Popen([h.EXE, "--open=i9"], env=h.env())
time.sleep(2)
check(h.main_window() is not None, "an unknown instance opens the main window")

h.log(f"failures: {failures or 'none'}")
h.kill_multivy()
sys.exit(1 if failures else 0)
