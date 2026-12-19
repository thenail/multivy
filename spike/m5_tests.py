"""M5 end to end: an instance's test desktop, through the MCP server and the Tests panel.

    python harness.py m5_tests.py [--unity]

An MCP client (mcp_relay.py) runs in an instance, as Claude Code would. Through it:
- test_start: Character Map on the instance's test desktop - not on the harness's, not on the user's - in the
  instance's job; list_windows marks it; screenshot, ui_tree and ui_set_value work on it there.
- a dialog in a test run: list_dialogs shows it, answer_dialog answers it.
- the Tests panel in the main window: a card per window with a picture, a dialog answered from its card, a window
  closed from its card.
- Take over: a test run of Multivy never switches the screen - the bar shows on the test desktop and Back works.
- test_stop, and Stop: every run ended, the test desktop let go.
With --unity: the probe project's player built (once) and run as a test run, driven through unity_game with run.
"""
import base64
import ctypes
import ctypes.wintypes as wt
import json
import os
import shutil
import subprocess
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import m35_e2e as m35  # noqa: E402
from m3_helpers import *  # noqa: E402,F403
from pywinauto import Desktop  # noqa: E402

UNITY = "--unity" in sys.argv
RELAY = os.path.join(os.path.dirname(h.DATA), "mcp")
TEST_DESKTOP = "Multivy.Test.i1.Test"
PLAYER = os.path.join(SCRATCH, "ProbePlayer", "Probe.exe")
EDITOR = r"C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe"

u32 = ctypes.WinDLL("user32", use_last_error=True)
u32.OpenDesktopW.restype = wt.HANDLE
u32.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
u32.EnumDesktopWindows.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPARAM]
u32.SetThreadDesktop.argtypes = [wt.HANDLE]
u32.CloseDesktop.argtypes = [wt.HANDLE]
u32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
u32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
u32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
u32.IsWindow.argtypes = [wt.HWND]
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


opened = {}


def desktop_windows(name, visible_only=True):
    """(hwnd, class, title) of the top-level windows on a desktop, by its name. The desktop stays open: a process can
    only use another desktop's window handles while it has the desktop open (else ERROR_INVALID_WINDOW_HANDLE)."""
    desk = opened.get(name) or u32.OpenDesktopW(name, 0, False, 0x0041)   # DESKTOP_READOBJECTS | DESKTOP_ENUMERATE
    if not desk:
        return []
    opened[name] = desk
    found = []

    def each(hwnd, _):
        if visible_only and not u32.IsWindowVisible(hwnd):
            return True
        c = ctypes.create_unicode_buffer(128)
        t = ctypes.create_unicode_buffer(256)
        u32.GetClassNameW(hwnd, c, 128)
        u32.GetWindowTextW(hwnd, t, 256)
        found.append((hwnd, c.value, t.value))
        return True
    u32.EnumDesktopWindows(desk, ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def on_desktop(name, action):
    """Runs action on a thread put on the desktop: window messages only reach windows of the sender's desktop."""
    def run():
        desk = u32.OpenDesktopW(name, 0, False, 0x10000000)
        u32.SetThreadDesktop(desk)
        action()
    t = threading.Thread(target=run)
    t.start()
    t.join()


def in_instance_job(pid):
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    k.OpenProcess.restype = wt.HANDLE
    k.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
    k.OpenJobObjectW.restype = wt.HANDLE
    k.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
    k.IsProcessInJob.argtypes = [wt.HANDLE, wt.HANDLE, ctypes.POINTER(wt.BOOL)]
    k.CloseHandle.argtypes = [wt.HANDLE]
    process = k.OpenProcess(0x1000, False, pid)
    job = k.OpenJobObjectW(0x0004, False, h.JOB_PREFIX + "i1")
    inside = wt.BOOL()
    ok = bool(process and job and k.IsProcessInJob(process, job, ctypes.byref(inside)))
    for handle in (process, job):
        if handle:
            k.CloseHandle(handle)
    return ok and bool(inside.value)


def trace_lines(word):
    return [l[14:220] for l in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines() if word in l]


def build_player():
    """The probe's player, built once in batch mode (no window)."""
    if os.path.exists(PLAYER):
        return True
    h.log("building the probe's player (batch mode, once)...")
    log = os.path.join(SCRATCH, "probe-build.log")
    code = subprocess.run([EDITOR, "-batchmode", "-quit", "-projectPath", PROJECT, "-executeMethod", "ProbeBuild.Build",
                           "-probeOut", PLAYER, "-logFile", log], timeout=900).returncode
    h.log(f"player build: exit code {code}, {'there' if os.path.exists(PLAYER) else 'missing'}")
    return os.path.exists(PLAYER)


if UNITY:
    build_player()

# The instance, with the relay on its taskbar.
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
win.child_window(auto_id="NewName").set_edit_text("Tester")
win.child_window(auto_id="NewFolder").set_edit_text(r"C:\Dev\Multivy")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Tester", 15, "instance page")
for attempt in range(3):
    # The + menu's item now and then times out in UI Automation just after the page opened.
    m35.add_program(win, main, lnk)
    try:
        h.wait(lambda: win.child_window(title="MCP client", control_type="Button").exists(), 10, "the client's pin")
        break
    except TimeoutError:
        h.log("the pin didn't come; again")
else:
    raise TimeoutError("the client's pin")
m35.start_pin(win, "MCP client")
time.sleep(2)

rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})
tools = [t["name"] for t in rpc("tools/list")["result"]["tools"]]
check("test_start" in tools and "test_stop" in tools, f"test_start and test_stop listed ({len(tools)} tools)")

# ---------------------------------------------------------------- a program on the test desktop
user_before = {t for _, _, t in desktop_windows("Default")}
text, _, error = tool("test_start", path=r"C:\Windows\System32\charmap.exe")
h.log(f"test_start charmap: {short(text)}")
check(not error and "Test run t1" in text, "test_start started run t1")
charmap = next((hw for hw, c, t in desktop_windows(TEST_DESKTOP) if t == "Character Map"), None)
check(charmap is not None, "Character Map is on the instance's test desktop")
check(not any(t == "Character Map" for _, _, t in desktop_windows(os.environ["MULTIVY_TEST_DESKTOP"])),
      "... and not on the harness's desktop")
check("Character Map" not in user_before and not any(t == "Character Map" for _, _, t in desktop_windows("Default")),
      "... and not on the user's desktop")
u32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
owner = wt.DWORD()
tid = u32.GetWindowThreadProcessId(charmap, ctypes.byref(owner))
pid = owner.value
check(charmap is not None and in_instance_job(pid), f"... in the instance's job (pid {pid})")

text, _, error = tool("list_windows")
h.log(f"list_windows: {short(text)}")
check("[test run t1" in text, "list_windows marks it as test run t1")
text, images, error = tool("screenshot", window=int(charmap or 0), max_width=800)
if images:
    with open(os.path.join(OUT, "m5-1-charmap.png"), "wb") as f:
        f.write(base64.b64decode(images[0]))
check(bool(images) and len(images[0]) > 2000, f"screenshot of it: {text!r}")
text, _, error = tool("ui_tree", window=int(charmap or 0), depth=6, filter="copy")
h.log(f"ui_tree filtered on 'copy': {short(text, 400)}")
box = next((w for l in text.splitlines() for w in l.split() if w.startswith("e") and w[1:].isdigit() and "set_value" in l), None)
check(box is not None, "ui_tree found the 'Characters to copy' box")
if box:
    text, _, error = tool("ui_set_value", element=box, value="Multivy")
    check(not error, f"ui_set_value on it: {text!r}")
    text, _, error = tool("ui_tree", window=int(charmap or 0), depth=6, filter="copy")
    h.log(f"ui_tree again: {short(text, 400)}")
    check('value="Multivy' in text, "... and it holds the text")

# ---------------------------------------------------------------- a dialog in a test run
pythonw_args = "-c \"import ctypes,sys;sys.exit(ctypes.WinDLL('user32').MessageBoxW(None,'Overwrite the save?','Test dialog',0x24))\""
text, _, error = tool("test_start", path=pythonw, args=pythonw_args)
h.log(f"test_start dialog: {short(text)}")
check("t2" in text and "Test dialog" in text, "test_start t2 waited for its dialog")
text, _, error = tool("list_dialogs")
h.log(f"list_dialogs: {short(text, 400)}")
check("Overwrite the save?" in text and "[No]" in text and "test desktop" in text, "list_dialogs shows it, on the test desktop")
dialog = next((hw for hw, c, t in desktop_windows(TEST_DESKTOP) if t == "Test dialog"), None)
text, _, error = tool("answer_dialog", dialog=int(dialog or 0), button="No")
check(text == "Answered.", f"answer_dialog No: {text!r}")
time.sleep(2)
text, _, error = tool("instance_info")
h.log(f"instance_info: {short(text, 600)}")
check("t2  pythonw.exe  ended, exit code 7" in text, "run t2 ended with the dialog's answer (No: 7)")

# ---------------------------------------------------------------- the Tests panel
tests_button = h.wait(lambda: win.child_window(auto_id="TestsButton").wrapper_object(), 10, "the Tests button")
check(tests_button.is_visible(), "the Tests button shows on the instance's taskbar")
tool("test_start", path=pythonw,
     args="-c \"import ctypes,sys;sys.exit(ctypes.WinDLL('user32').MessageBoxW(None,'Keep the test level?','Panel dialog',0x24))\"")
tests_button.iface_toggle.Toggle()
top = Desktop(backend="uia").window(handle=main)


def card_button(name):
    found = [b for b in top.descendants(control_type="Button") if b.element_info.name == name]
    return found[0] if found else None


h.wait(lambda: card_button("Close Character Map"), 15, "the Character Map card")
h.wait(lambda: card_button("Yes"), 15, "the dialog's card with its buttons")
time.sleep(1.5)
shot(main, "m5-2-tests-panel.png")
check(True, "the Tests panel shows a card per window")
card_button("Yes").invoke()
h.wait(lambda: not any(t == "Panel dialog" for _, _, t in desktop_windows(TEST_DESKTOP)), 10, "the dialog answered")
check(True, "the dialog answered from its card (Yes)")
card_button("Close Character Map").invoke()
h.wait(lambda: not any(t == "Character Map" for _, _, t in desktop_windows(TEST_DESKTOP)), 10, "Character Map closed")
check(True, "Character Map closed from its card")
time.sleep(2)
text, _, error = tool("instance_info")
check("t1  charmap.exe  ended" in text and "t3  pythonw.exe  ended, exit code 6" in text,
      "runs t1 and t3 ended (t3 with Yes: 6)")

# ---------------------------------------------------------------- Take over (a test run: nothing switched)
tool("test_start", path=r"C:\Windows\System32\charmap.exe")
h.wait(lambda: card_button("Close Character Map"), 15, "the new card")
card_button("Take over").invoke()
bar = h.wait(lambda: next((hw for hw, c, t in desktop_windows(TEST_DESKTOP) if c == "Multivy.TakeOverBar"), None), 10, "the bar")
check(bar is not None, "Take over put its bar on the test desktop")
check(any("would switch to the test desktop" in l for l in trace_lines("take over:")), "... and switched nothing (a test run)")
on_desktop(TEST_DESKTOP, lambda: u32.PostMessageW(bar, 0x0111, 1, 0))   # WM_COMMAND: Back
h.wait(lambda: not u32.IsWindow(bar), 5, "the bar gone")
time.sleep(1.5)
check(any("back on the user's desktop (Back)" in l for l in trace_lines("take over:")), "Back ended it")
card_button("Take over").invoke()
bar = h.wait(lambda: next((hw for hw, c, t in desktop_windows(TEST_DESKTOP) if c == "Multivy.TakeOverBar"), None), 10, "the bar again")

# ---------------------------------------------------------------- a Unity player
if UNITY and os.path.exists(PLAYER):
    text, _, error = tool("test_start", path=PLAYER, timeout=180, wait=90)
    h.log(f"test_start player: {short(text, 400)}")
    run = next((w for w in text.split() if w.startswith("t") and w[1:-1].isdigit()), "t5").rstrip(":")
    check("Unity player" in text and "48900" in text, "the player got its bridge port (48900)")
    text, _, error = tool("unity_game", timeout=120, command="ui", run=run)
    h.log(f"unity_game ui ({run}): {short(text, 400)}")
    check(not error, "unity_game reached the player's bridge")
    text, images, error = tool("unity_game", timeout=120, command="screenshot", run=run)
    if images:
        with open(os.path.join(OUT, "m5-3-player.png"), "wb") as f:
            f.write(base64.b64decode(images[0]))
    check(bool(images), "a picture from the player's camera")
    player = next((hw for hw, c, t in desktop_windows(TEST_DESKTOP) if c == "UnityWndClass"), None)
    check(player is not None, "the player's window is on the test desktop")
    text, images, error = tool("screenshot", window=int(player or 0), max_width=800)
    if images:
        with open(os.path.join(OUT, "m5-4-player-window.png"), "wb") as f:
            f.write(base64.b64decode(images[0]))

# ---------------------------------------------------------------- test_stop, then Stop
text, _, error = tool("test_stop")
check(text == "Every test run has ended.", f"test_stop: {text!r}")
time.sleep(2)
check(not any(t == "Character Map" for _, _, t in desktop_windows(TEST_DESKTOP)), "nothing of the runs is left on the test desktop")
win.child_window(auto_id="StopButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceStatus").startswith("Not running"), 120, "stopped")
time.sleep(3)
check(any("would switch to the user's desktop" in l for l in trace_lines("take over:")) and
      any("the instance stopped" in l for l in trace_lines("take over:")), "the watchdog ended Take over when the instance stopped")
check(any("test desktop let go" in l for l in trace_lines("instances:")), "the instance's test desktop let go")
check(not os.path.exists(os.path.join(h.DATA, "instances", "i1", "tests.json")), "tests.json gone")

for line in trace_lines("test run") + trace_lines("take over:"):
    print("   ", line)
h.kill_multivy()
h.log("failures: " + (", ".join(failures) if failures else "none"))
sys.exit(1 if failures else 0)
