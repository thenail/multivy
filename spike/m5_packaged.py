"""R7: a packaged app (Paint) as a test run - does it open on the instance's test desktop?

    python harness.py m5_packaged.py

Not in the suite: should Windows ignore the desktop Multivy writes into the suspended app, Paint would open on the
user's desktop. Ask the user first. Paint must not be running (test_start refuses a package already running).
"""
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

PAINT = "Microsoft.Paint_8wekyb3d8bbwe!App"
RELAY = os.path.join(os.path.dirname(h.DATA), "mcp")
TEST_DESKTOP = "Multivy.Test.i1.Test"
u32 = ctypes.WinDLL("user32", use_last_error=True)
u32.OpenDesktopW.restype = wt.HANDLE
u32.OpenDesktopW.argtypes = [wt.LPCWSTR, wt.DWORD, wt.BOOL, wt.DWORD]
u32.EnumDesktopWindows.argtypes = [wt.HANDLE, ctypes.c_void_p, wt.LPARAM]
u32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
u32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
opened = {}
counter = [0]


def desktop_windows(name):
    desk = opened.get(name) or u32.OpenDesktopW(name, 0, False, 0x0041)
    if not desk:
        return []
    opened[name] = desk
    found = []

    def each(hwnd, _):
        if u32.IsWindowVisible(hwnd):
            t = ctypes.create_unicode_buffer(256)
            u32.GetWindowTextW(hwnd, t, 256)
            found.append((hwnd, t.value))
        return True
    u32.EnumDesktopWindows(desk, ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)(each), 0)
    return found


def rpc(method, params=None, timeout=120):
    counter[0] += 1
    n = counter[0]
    with open(os.path.join(RELAY, f"req-{n}.tmp"), "w", encoding="utf-8") as f:
        json.dump({"jsonrpc": "2.0", "id": n, "method": method, "params": params or {}}, f)
    os.replace(os.path.join(RELAY, f"req-{n}.tmp"), os.path.join(RELAY, f"req-{n}.json"))
    answer = os.path.join(RELAY, f"resp-{n}.json")
    h.wait(lambda: os.path.exists(answer), timeout, f"the answer to {method}")
    with open(answer, encoding="utf-8") as f:
        return json.load(f)


def tool(name, **arguments):
    result = rpc("tools/call", {"name": name, "arguments": arguments})["result"]
    return "\n".join(c["text"] for c in result["content"] if c["type"] == "text"), result.get("isError", False)


def paint_on(name):
    return [t for _, t in desktop_windows(name) if t.endswith("Paint")]


if paint_on("Default"):
    sys.exit("Paint is open on the user's desktop: close it first (a packaged app runs once per user).")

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
win.child_window(auto_id="NewName").set_edit_text("Store tester")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Store tester", 15, "instance page")
for attempt in range(3):
    m35.add_program(win, main, lnk)
    try:
        h.wait(lambda: win.child_window(title="MCP client", control_type="Button").exists(), 10, "the client's pin")
        break
    except TimeoutError:
        pass
m35.start_pin(win, "MCP client")
time.sleep(2)
rpc("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": "test", "version": "1"}})

text, error = tool("test_start", path=PAINT, wait=30)
h.log(f"test_start Paint: {text!r} (error {error})")
time.sleep(3)
on_test, on_user = paint_on(TEST_DESKTOP), paint_on("Default")
h.log(f"Paint on the test desktop: {on_test}; on the user's: {on_user}")
text, error = tool("instance_info")
h.log(f"instance_info: {text}")
tool("test_stop")
for line in open(os.path.join(h.DATA, "trace.txt"), encoding="utf-8").read().splitlines():
    if "test run" in line:
        print("   ", line[14:220])
h.kill_multivy()
ok = bool(on_test) and not on_user
h.log("R7 " + ("passed: Paint opened on the test desktop" if ok else "FAILED"))
sys.exit(0 if ok else 1)
