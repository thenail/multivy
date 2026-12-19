"""M5.5 end to end: agent cursors, as an AI client inside an instance uses them.

    python harness.py m55_cursors.py

An instance with a small Win32 app in it (c1_target.py: buttons, a checkbox, a custom-drawn canvas, logging every event
it gets) and an MCP client (mcp_relay.py, named claude-code) started from the instance's taskbar. Through the server:
pointer_click on a button (UI Automation) at full size and from a scaled-down screenshot, on the canvas (window
messages), pointer_drag on the canvas, pointer_move, a spot outside the window, ui_invoke moving the cursor, and
user_activity. The host's cursor window: layered, click-through, non-activating, named after the agent and the
instance, just above the window it points at. Then Settings > AI > "Show agents' cursors" off: no cursor.

What a hidden desktop can't show: the user working in an app (the wait), and the cursor on the real screen.
"""
import atexit
import ctypes
import ctypes.wintypes as wt
import json
import os
import re
import shutil
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import m35_e2e as m35  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

RELAY = os.path.join(os.path.dirname(h.DATA), "mcp")
TARGET_LOG = os.path.join(os.path.dirname(h.DATA), "m55-target.log")
HERE = os.path.dirname(os.path.abspath(__file__))
k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.OpenJobObjectW.restype = wt.HANDLE
k32.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k32.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
u32 = ctypes.WinDLL("user32", use_last_error=True)
u32.GetWindow.restype = wt.HWND
u32.GetWindow.argtypes = [wt.HWND, wt.UINT]
u32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
u32.ClientToScreen.argtypes = [wt.HWND, ctypes.POINTER(wt.POINT)]
u32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
u32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
u32.IsWindowVisible.argtypes = [wt.HWND]
u32.GetWindowLongW.argtypes = [wt.HWND, ctypes.c_int]
counter = [0]
failures = []


def check(ok, what):
    h.log(("ok      " if ok else "FAILED  ") + what)
    if not ok:
        failures.append(what)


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


def class_of(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    u32.GetClassNameW(hwnd, buf, 256)
    return buf.value


def title_of(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    u32.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def cursors(visible_only=True):
    found = []

    def each(hwnd, _):
        if class_of(hwnd) == "Multivy.AgentCursor" and (not visible_only or u32.IsWindowVisible(hwnd)):
            found.append(hwnd)
        return True
    u32.EnumWindows(ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def just_above(cursor, window):
    """Nothing but cursors between the cursor and the window, in the z-order."""
    w = u32.GetWindow(cursor, 2)   # GW_HWNDNEXT
    while w:
        if w == window:
            return True
        if class_of(w) != "Multivy.AgentCursor":
            return False
        w = u32.GetWindow(w, 2)
    return False


def rect(hwnd):
    r = wt.RECT()
    u32.GetWindowRect(hwnd, ctypes.byref(r))
    return r


def picture_point(window, cx, cy):
    """A client point of the target, as pixels of the window's full-size screenshot (its window rect)."""
    p = wt.POINT(cx, cy)
    u32.ClientToScreen(window, ctypes.byref(p))
    r = rect(window)
    return p.x - r.left, p.y - r.top


def events():
    return [l.strip() for l in open(TARGET_LOG, encoding="utf-8") if not l.startswith("ready")]


def end_relays():
    """Relays an earlier run left: they have no window, so the harness doesn't end them, and they would answer this
    run's requests. Only the test's own (its script's path on their command line)."""
    pids = subprocess.run(["powershell", "-NoProfile", "-Command",
                           "Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -match 'spike\\\\mcp_relay\\.py' } | "
                           "ForEach-Object { $_.ProcessId }"], capture_output=True, text=True).stdout.split()
    for pid in pids:
        subprocess.run(["taskkill", "/F", "/T", "/PID", pid], capture_output=True)


end_relays()
atexit.register(end_relays)

# The instance, with the relay on its taskbar.
shutil.rmtree(RELAY, ignore_errors=True)
os.makedirs(RELAY)
pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
lnk = os.path.join(os.path.dirname(h.DATA), "MCP client.lnk")
relay = os.path.join(HERE, "mcp_relay.py")
subprocess.run(["powershell", "-NoProfile", "-Command",
                f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{lnk}'); $s.TargetPath='{pythonw}'; "
                f"$s.Arguments='\"{relay}\" \"{h.EXE}\" \"{RELAY}\"'; $s.Save()"], check=True)
target_lnk = os.path.join(os.path.dirname(h.DATA), "Cursor target.lnk")
subprocess.run(["powershell", "-NoProfile", "-Command",
                f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{target_lnk}'); $s.TargetPath='{pythonw}'; "
                f"$s.Arguments='\"{os.path.join(HERE, 'c1_target.py')}\" \"Cursor target\" \"{TARGET_LOG}\" 200 200 640 420'; $s.Save()"],
               check=True)

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Agent")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Agent", 15, "instance page")
m35.add_program(win, main, lnk)
h.wait(lambda: win.child_window(title="MCP client", control_type="Button").exists(), 10, "the client's pin")

# The client first: starting it starts the instance, and with it the instance's job.
m35.start_pin(win, "MCP client")
time.sleep(2)

# The app the agent points at: a second pin, so Multivy starts it in the instance's job.
open(TARGET_LOG, "w").close()
m35.add_program(win, main, target_lnk)
h.wait(lambda: win.child_window(title="Cursor target", control_type="Button").exists(), 10, "the target's pin")
m35.start_pin(win, "Cursor target")
line = h.wait(lambda: next((l for l in open(TARGET_LOG) if l.startswith("ready")), None), 20, "the target app")
target = int(line.split()[1])
job = k32.OpenJobObjectW(0x1F001F, False, h.JOB_PREFIX + "i1")
check(bool(job), "the instance's job is there")
time.sleep(2)   # the keeper takes it into the view

init = rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                          "clientInfo": {"name": "claude-code", "version": "2"}})
check("pointer_click" in init["result"]["instructions"], "the instructions mention pointer_click")
tools = [t["name"] for t in rpc("tools/list")["result"]["tools"]]
check(all(t in tools for t in ("pointer_move", "pointer_click", "pointer_drag", "user_activity")),
      f"the pointer tools are listed ({len(tools)} tools)")
text, _, _ = tool("list_windows")
check(str(target) in text, "list_windows has the target app's window")

# 1. A button, at full size: UI Automation, and the cursor.
ax, ay = picture_point(target, 80, 38)
text, _, error = tool("pointer_click", window=target, x=ax, y=ay)
h.log(f"pointer_click Alpha: {short(text)}")
time.sleep(0.5)
check(not error and "click Alpha" in events(), "pointer_click pressed Alpha (the app got the click)")
shown = cursors()
check(len(shown) == 1, f"one cursor window is shown ({len(shown)})")
if shown:
    c = shown[0]
    ex = u32.GetWindowLongW(c, -20)
    wanted = 0x80000 | 0x20 | 0x08000000 | 0x80
    check(ex & wanted == wanted, f"the cursor is layered, click-through, non-activating, a tool window ({ex:#x})")
    check(title_of(c) == "Claude \u00b7 Agent", f"the cursor is named after the agent and the instance ({title_of(c)!r})")
    check(just_above(c, target), "the cursor is just above the target window")
    r = rect(c)
    p = wt.POINT(80, 38)
    u32.ClientToScreen(target, ctypes.byref(p))
    check(abs(r.left - p.x) < 60 and abs(r.top - p.y) < 60, f"the cursor is at the button ({r.left},{r.top} vs {p.x},{p.y})")
    shot(main, "55-cursor.png")

# 2. From a scaled-down screenshot.
text, images, error = tool("screenshot", window=target, max_width=400)
size = re.search(r"(\d+)x(\d+)", text)
full = rect(target)
bx, by = picture_point(target, 220, 38)
scale = 400 / (full.right - full.left)
text, _, error = tool("pointer_click", window=target, x=round(bx * scale), y=round(by * scale), image_width=400)
h.log(f"pointer_click Beta from a 400-px screenshot ({size.group(0) if size else '?'}): {short(text)}")
time.sleep(0.5)
check(not error and "click Beta" in events(), "pointer_click with image_width pressed Beta")

# 3. The checkbox, double: toggled twice.
cx, cy = picture_point(target, 360, 38)
text, _, error = tool("pointer_click", window=target, x=cx, y=cy)
time.sleep(0.3)
check(not error and "click Check checked=1" in events(), f"pointer_click toggled the checkbox: {short(text, 120)}")

# 4. The canvas: no UI Automation action there, so window messages. Aimed through the canvas's own client area
# (it has a border, so its client origin is a pixel inside the window).
canvas = u32.FindWindowExW(target, None, "C1Canvas", None)


def canvas_point(cx, cy):
    p = wt.POINT(cx, cy)
    u32.ClientToScreen(canvas, ctypes.byref(p))
    r = rect(target)
    return p.x - r.left, p.y - r.top


before = len(events())
px, py = canvas_point(100, 80)
text, _, error = tool("pointer_click", window=target, x=px, y=py)
time.sleep(0.5)
new = events()[before:]
h.log(f"pointer_click on the canvas: {short(text)} -> {new}")
check(not error and "window messages" in text and new[:2] == ["canvas down 100,80", "canvas up 100,80"],
      "pointer_click on the canvas arrived as a click at the right spot")

# 5. A drag on the canvas.
before = len(events())
qx, qy = canvas_point(300, 180)
text, _, error = tool("pointer_drag", window=target, x=px, y=py, x2=qx, y2=qy)
time.sleep(0.5)
new = events()[before:]
h.log(f"pointer_drag on the canvas: {short(text)} -> {new}")
check(not error and new[:1] == ["canvas down 100,80"] and new[-1:] == ["canvas up 300,180"],
      "pointer_drag pressed at the start and let go at the end")

# 6. pointer_move: what is there, no click.
before = len(events())
text, _, error = tool("pointer_move", window=target, x=ax, y=ay)
h.log(f"pointer_move over Alpha: {short(text)}")
check(not error and "Alpha" in text and len(events()) == before, "pointer_move says what is there and clicks nothing")

# 7. Outside the window.
text, _, error = tool("pointer_click", window=target, x=5000, y=5000)
check(error and "outside the window" in text, f"a spot outside the window is refused: {short(text, 120)}")

# 8. ui_invoke moves the cursor too.
text, _, _ = tool("ui_tree", window=target, depth=4, filter="Beta")
beta = next((w for l in text.splitlines() for w in l.split() if re.fullmatch(r"e\d+", w) and '"Beta"' in l), None)
before = len(events())
text, _, error = tool("ui_invoke", element=beta)
time.sleep(0.5)
shown = cursors()
p = wt.POINT(220, 38)
u32.ClientToScreen(target, ctypes.byref(p))
near = shown and abs(rect(shown[0]).left - p.x) < 60
check(not error and events()[before:] == ["click Beta"] and near, f"ui_invoke pressed Beta and moved the cursor there ({text!r})")

# 9. user_activity.
text, _, error = tool("user_activity")
h.log(f"user_activity: {short(text)}")
check(not error and "ago" in text and "wait for them" in text, "user_activity says when and where the user is")

# 10. Cursors off in Settings > AI: none shown.
def by_id(auto_id):
    found = [c for c in win.wrapper_object().descendants() if c.element_info.automation_id == auto_id]
    return found[0] if found else None


h.select_nav(win, "Settings")
h.wait(lambda: by_id("McpShowCursors"), 20, "the Settings page")
switch = by_id("McpShowCursors")
check(switch.get_toggle_state() == 1 and by_id("McpWaitForUser").get_toggle_state() == 1, "both switches start on")
switch.toggle()
h.wait(lambda: json.load(open(os.path.join(h.DATA, "settings.json"))).get("mcp", {}).get("showCursors") is False, 10,
       "settings.json with showCursors off")
h.wait(lambda: not cursors(), 15, "the cursor to go once idle")
h.select_nav(win, "Agent")
time.sleep(1)
text, _, error = tool("pointer_click", window=target, x=ax, y=ay)
time.sleep(0.5)
check(not error and not cursors(), f"with cursors off, a click shows no cursor ({len(cursors())})")

h.log(f"failures: {failures or 'none'}")
h.kill_multivy()
sys.exit(1 if failures else 0)
