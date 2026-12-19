"""M4 end to end: Multivy's MCP server, as an AI client inside an instance uses it.

    python harness.py m4_mcp.py [--unity]

An instance with the folder view open; an MCP client (mcp_relay.py) started from the instance's taskbar, so it and
the server it starts are in the instance. Through the server: instance_info, list_windows, screenshot, ui_tree,
ui_invoke (the folder view's Up button), a dialog listed and answered, launch_app and close_window, the activity log,
and the permissions in settings.json. With --unity: the probe project's editor through unity_editor and the game
through unity_game.
"""
import base64
import ctypes
import ctypes.wintypes as wt
import json
import os
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import m35_e2e as m35  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

UNITY = "--unity" in sys.argv
RELAY = os.path.join(os.path.dirname(h.DATA), "mcp")
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenJobObjectW.restype = wt.HANDLE
k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
user32.FindWindowW.restype = wt.HWND
user32.FindWindowW.argtypes = [wt.LPCWSTR, wt.LPCWSTR]
counter = [0]


def rpc(method, params=None, timeout=120):
    counter[0] += 1
    n = counter[0]
    message = {"jsonrpc": "2.0", "id": n, "method": method, "params": params or {}}
    with open(os.path.join(RELAY, f"req-{n}.tmp"), "w", encoding="utf-8") as f:
        json.dump(message, f)
    os.replace(os.path.join(RELAY, f"req-{n}.tmp"), os.path.join(RELAY, f"req-{n}.json"))
    answer = os.path.join(RELAY, f"resp-{n}.json")
    h.wait(lambda: os.path.exists(answer), timeout, f"the answer to {method}")
    with open(answer, encoding="utf-8") as f:
        return json.load(f)


def tool(name, timeout=120, **arguments):
    result = rpc("tools/call", {"name": name, "arguments": arguments}, timeout)["result"]
    texts = [c["text"] for c in result["content"] if c["type"] == "text"]
    images = [c["data"] for c in result["content"] if c["type"] == "image"]
    return "\n".join(texts), images, result.get("isError", False)


def short(text, n=300):
    text = text.replace("\n", " | ")
    return text if len(text) <= n else text[:n] + "..."


# The instance, with the folder view open and the relay on its taskbar.
shutil.rmtree(RELAY, ignore_errors=True)
os.makedirs(RELAY)
pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
lnk = os.path.join(os.path.dirname(h.DATA), "MCP client.lnk")
relay = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mcp_relay.py")
subprocess.run(["powershell", "-NoProfile", "-Command",
                f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{lnk}'); $s.TargetPath='{pythonw}'; "
                f"$s.Arguments='\"{relay}\" \"{h.EXE}\" \"{RELAY}\"'; $s.Save()"], check=True)

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Agent")
win.child_window(auto_id="NewFolder").set_edit_text(PROJECT if UNITY else r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Agent", 15, "instance page")
win.child_window(title="File Explorer", control_type="Button", found_index=0).invoke()
fv = h.wait(lambda: folder_view(), 15, "folder view")[0]
m35.add_program(win, main, lnk)
h.wait(lambda: win.child_window(title="MCP client", control_type="Button").exists(), 10, "the client's pin")
m35.start_pin(win, "MCP client")
time.sleep(2)

# The protocol.
init = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})
h.log(f"initialize: server {init['result']['serverInfo']}; instructions: {short(init['result']['instructions'], 160)}")
rpc("notifications/initialized") if False else None
tools = [t["name"] for t in rpc("tools/list")["result"]["tools"]]
h.log(f"tools ({len(tools)}): {tools}")

# See.
text, _, error = tool("instance_info")
h.log(f"instance_info: {short(text, 500)}")
text, _, error = tool("list_windows")
h.log(f"list_windows: {short(text)}")
window = next(int(l.split()[0]) for l in text.splitlines() if "Multivy.exe" in l)
text, images, error = tool("screenshot", window=window, max_width=900)
if images:
    with open(os.path.join(OUT, "18-mcp-screenshot.png"), "wb") as f:
        f.write(base64.b64decode(images[0]))
h.log(f"screenshot: {text!r}, {len(images)} image(s), error {error}")
text, _, error = tool("ui_tree", window=window, depth=8, filter="Up")
h.log(f"ui_tree filtered on 'Up': {short(text, 400)}")
up = next(w for l in text.splitlines() for w in l.split() if w.startswith("e") and w[1:].isdigit() and '"Up"' in l)

# Act: the folder view goes up a level.
before = title(fv)
text, _, error = tool("ui_invoke", element=up)
time.sleep(1.5)
h.log(f"ui_invoke Up: {text!r}; the folder view went from {before!r} to {title(fv)!r}")
text, _, error = tool("ui_invoke", element="e999")
h.log(f"an element that isn't there: {text!r} (error {error})")

# A dialog waiting in the instance.
job = k32.OpenJobObjectW(0x1F001F, False, h.JOB_PREFIX + "i1")
waiting = h.popen_for_job([sys.executable, "-c", "import ctypes;ctypes.WinDLL('user32').MessageBoxW(None,"
                           "'Save changes to the level?','Unsaved level',0x23)"])
k32.AssignProcessToJobObject(job, int(waiting._handle))
ctypes.WinDLL("ntdll").NtResumeProcess(wt.HANDLE(int(waiting._handle)))
dialog = h.wait(lambda: user32.FindWindowW("#32770", "Unsaved level"), 10, "the dialog")
time.sleep(1)
text, _, error = tool("list_dialogs")
h.log(f"list_dialogs: {short(text, 400)}")
t0 = time.perf_counter()
text, _, error = tool("answer_dialog", dialog=int(dialog), button="No")
answered = (time.perf_counter() - t0) * 1000
gone = h.wait(lambda: not user32.IsWindow(dialog) and time.perf_counter(), 5, "the dialog to close")
# A Win32 button pressed through UIA's Invoke made the app wait 2 s (spike C1); the default action is quick.
h.log(f"answer_dialog No: {text!r}; returned after {answered:.0f} ms, the dialog gone after {(gone - t0) * 1000:.0f} ms")

# Launch and close.
text, _, error = tool("launch_app", app="File Explorer", target=r"C:\Dev\Multivy\unity")
h.log(f"launch_app: {short(text)}")
second = next((int(l.split()[0]) for l in text.splitlines() if '"unity"' in l), None)
if second:
    text, _, error = tool("close_window", window=second)
    h.log(f"close_window: {text!r}")

if UNITY:
    text, _, error = tool("launch_app", app="Unity", target=PROJECT, timeout=300)
    h.log(f"launch_app Unity: {short(text)}")
    text, _, error = tool("unity_editor", timeout=600, command="refresh")
    h.log(f"unity_editor refresh: {short(text)} (error {error})")
    text, _, error = tool("unity_editor", timeout=300, command="play")
    h.log(f"unity_editor play: {short(text)}")
    text, _, error = tool("unity_game", command="ui")
    h.log(f"unity_game ui: {short(text)}")
    text, images, error = tool("unity_game", command="screenshot")
    h.log(f"unity_game screenshot: {text!r}, {len(images)} image(s)")
    text, _, error = tool("unity_editor", timeout=300, command="stop")
    h.log(f"unity_editor stop: {short(text)}")

# The activity log, and the user's say.
log = open(os.path.join(h.DATA, "mcp-activity.jsonl"), encoding="utf-8").read().splitlines()
h.log(f"activity log: {len(log)} entries; last: {log[-1]}")
settings = os.path.join(h.DATA, "settings.json")
with open(settings, "w", encoding="utf-8") as f:
    json.dump({"mcp": {"act": False}}, f)
tools = [t["name"] for t in rpc("tools/list")["result"]["tools"]]
text, _, error = tool("ui_invoke", element=up)
h.log(f"with act off: ui_invoke listed {'ui_invoke' in tools}; calling it: {text!r} (error {error})")
os.remove(settings)

dismiss_dialogs()
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "mcp:" in line:
        print("   ", line[14:200])
h.kill_multivy()
h.log("done")
