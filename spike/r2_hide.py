"""R2: hide and show an instance's windows many times; do they come back intact?

    python r2_hide.py [cycles]

Starts the Unity Editor (the probe project, with the bridge) and VS Code (its own profile) in a job, marks
their windows as tool windows as the keeper does, then hides (SW_HIDE) and shows (SW_SHOWNA) every top-level
window of theirs `cycles` times. After each show it checks that each window is visible, in the same place,
not hung, and - for the editor - that the bridge still answers and nothing is blocked. Ends with the editor
quit through the bridge and VS Code closed.
"""
import ctypes
import ctypes.wintypes as wt
import json
import os
import socket
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import r1_glue as g          # noqa: E402  (the keeper's window helpers)
import driver                # noqa: E402

user32, kernel32 = g.user32, g.kernel32
user32.IsHungAppWindow.argtypes = [wt.HWND]
HERE = os.path.dirname(os.path.abspath(__file__))
SCRATCH = r"C:\Users\krist\AppData\Local\Temp\claude\d6d5f6375fe6fe1a\e85b0a48-15a9-4280-9510-43a366346ad1\scratchpad"
UNITY = r"C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe"
CODE = os.path.expandvars(r"%LOCALAPPDATA%\Programs\Microsoft VS Code\Code.exe")


def bridge(cmd, timeout=5):
    try:
        with socket.create_connection(("127.0.0.1", 47810), timeout=timeout) as s:
            s.settimeout(timeout)
            s.sendall((json.dumps({"id": "r2", "cmd": cmd}) + "\n").encode())
            return json.loads(s.makefile("rb").readline())
    except (OSError, ValueError):
        return None


def main():
    cycles = int(sys.argv[1]) if len(sys.argv) > 1 else 50
    k = g.Keeper()
    k.launch([UNITY, "-projectPath", os.path.join(SCRATCH, "MultivyProbe"), "-multivy"])
    k.launch([CODE, "--user-data-dir", os.path.join(SCRATCH, "vscode-multivy"), "--new-window", r"C:\Dev\Multivy"])
    g.log("started the Unity Editor and VS Code in a job; waiting for the editor's bridge")
    end = time.time() + 240
    while time.time() < end and not (bridge("status") or {}).get("ok"):
        time.sleep(2)
    status = bridge("status")
    if not status:
        g.log("the editor's bridge never answered")
        return
    time.sleep(5)                                    # its windows settle, VS Code restores its session

    wins = k.instance_windows()
    for h in wins:
        k.claim(h)
    time.sleep(1)
    info = {h: (g.class_name(h), g.frame(h)) for h in k.instance_windows()}
    g.log(f"{len(info)} windows: " + ", ".join(f"{c}" for c, _ in info.values()))
    editor = next((h for h, (c, _) in info.items() if c == "UnityContainerWndClass"), None)
    if editor:
        driver.capture_window(editor, os.path.join(HERE, "out", "r2-editor-before.png"))

    problems, show_ms = [], []
    for i in range(cycles):
        current = k.instance_windows()
        order = list(reversed(current))              # bottom first, so showing keeps the stacking
        for h in current:
            user32.ShowWindow(h, 0)
        time.sleep(0.25)
        t = time.perf_counter()
        for h in order:
            user32.ShowWindow(h, 8)
        show_ms.append((time.perf_counter() - t) * 1000)
        time.sleep(0.35)
        for h in order:
            name, before = info.get(h, (g.class_name(h), None))
            now = g.frame(h)
            if not user32.IsWindowVisible(h):
                problems.append(f"cycle {i}: {name} not visible")
            if before and now != before:
                problems.append(f"cycle {i}: {name} moved {before} -> {now}")
            if user32.IsHungAppWindow(h):
                problems.append(f"cycle {i}: {name} hung")
        s = bridge("status", timeout=10)
        if not s or s.get("stalledFor", 0) > 3:
            problems.append(f"cycle {i}: editor bridge {'silent' if not s else 'stalled ' + str(s.get('stalledFor'))}")

    g.log(f"{cycles} hide/show cycles: showing took median {sorted(show_ms)[len(show_ms)//2]:.1f} ms; "
          f"{len(problems)} problem(s)")
    for p in problems[:15]:
        g.log("  " + p)
    if editor:
        time.sleep(1)
        driver.capture_window(editor, os.path.join(HERE, "out", "r2-editor-after.png"))
    s = bridge("status")
    g.log(f"editor afterwards: compiling={s.get('compiling')} playing={s.get('playing')} stalledFor={s.get('stalledFor')}" if s else "editor silent")

    # A refresh round-trip after all that: the editor still works.
    r = bridge("refresh", timeout=60)
    g.log(f"refresh after the cycles: {r and r.get('ok')}")

    bridge("quit")
    for h in k.instance_windows():
        if g.class_name(h) == "Chrome_WidgetWin_1":
            user32.PostMessageW(h, 0x0010, 0, 0)
    end = time.time() + 60
    while time.time() < end and k.instance_windows():
        time.sleep(1)
    g.log(f"windows left after quitting: {len(k.instance_windows())}")
    with open(os.path.join(HERE, "out", "r2.txt"), "w", encoding="utf-8") as f:
        f.write("\n".join(g.LOG) + "\n")


if __name__ == "__main__":
    main()
