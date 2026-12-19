"""Spike C2: an agent's cursor clicking inside the Unity Editor's panes, through the editor bridge's new `pointer`
command (mouse events sent into the EditorWindow under a point, never the real mouse). Run only on a hidden desktop:

    python harness.py c2_editor.py [--timeout=1500]

A throwaway project (created once, in the scratchpad) uses com.multivy.bridge from this repo and has a known scene:
three cubes, Probe A, B and C, in a row, the Scene view looking straight at them. Checks:
  1. `windows` lists the editor's shown panes with screen rects.
  2. Hierarchy: a click on a row selects that object (rows scanned top to bottom).
  3. Scene view: a click on each cube picks it.
  4. Hierarchy: dragging Probe C onto Probe A parents it (done as a drop: a system drag would hang the editor).
  5. Scene view: a rectangle drag selects the cubes inside it (an in-pane drag).
The editor doesn't draw while its desktop is hidden (spike 2); this tests whether its panes still take events.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import m1_e2e_helpers as h  # noqa: E402  (refuses to run off the harness's desktop)

EDITOR = r"C:\Program Files\Unity\Hub\Editor\6000.3.10f1\Editor\Unity.exe"
PROJECT = os.path.join(os.environ.get("C2_SCRATCH", r"C:\Users\krist\AppData\Local\Temp\claude\s\821603893517\scratchpad"),
                       "MultivyPointerProbe")
BRIDGE = r"C:/Dev/Multivy/unity/com.multivy.bridge"
PORT = 47830
OUT = os.path.join(HERE, "out", "c2")
os.makedirs(OUT, exist_ok=True)
RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, bool(ok)))
    h.log(f"{'PASS' if ok else 'FAIL'}  {name}  {detail}")


def make_project():
    if not os.path.exists(os.path.join(PROJECT, "Assets")):
        h.log("creating the probe project (batch mode, once)...")
        code = subprocess.run([EDITOR, "-batchmode", "-quit", "-createProject", PROJECT, "-logFile",
                               os.path.join(OUT, "create.log")], timeout=900).returncode
        h.log(f"createProject: exit code {code}")
    manifest_path = os.path.join(PROJECT, "Packages", "manifest.json")
    manifest = json.load(open(manifest_path, encoding="utf-8"))
    manifest["dependencies"]["com.multivy.bridge"] = "file:" + BRIDGE
    json.dump(manifest, open(manifest_path, "w", encoding="utf-8"), indent=2)
    os.makedirs(os.path.join(PROJECT, "Assets", "Editor"), exist_ok=True)
    shutil.copy(os.path.join(HERE, "c2_PointerProbe.cs"), os.path.join(PROJECT, "Assets", "Editor", "PointerProbe.cs"))


class Bridge:
    def __init__(self):
        self.sock, self.buf, self.n = None, b"", 0

    def connect(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            try:
                self.sock = socket.create_connection(("127.0.0.1", PORT), timeout=5)
                self.buf = b""
                return True
            except OSError:
                time.sleep(2)
        return False

    def call(self, cmd, timeout=60, **params):
        self.n += 1
        params.update(id=str(self.n), cmd=cmd)
        for attempt in range(3):
            try:
                self.sock.settimeout(timeout)
                self.sock.sendall((json.dumps(params) + "\n").encode())
                while b"\n" not in self.buf:
                    chunk = self.sock.recv(65536)
                    if not chunk:
                        raise OSError("closed")
                    self.buf += chunk
                line, self.buf = self.buf.split(b"\n", 1)
                return json.loads(line)
            except OSError:
                self.connect(120)   # a domain reload closes the connection
        raise RuntimeError(f"{cmd}: no answer")

    def idle(self, seconds=600):
        end = time.time() + seconds
        while time.time() < end:
            s = self.call("status")
            if not (s.get("compiling") or s.get("updating")):
                return s
            time.sleep(1)
        raise TimeoutError("editor still busy")


def main():
    make_project()
    log = os.path.join(OUT, "editor.log")
    editor = subprocess.Popen([EDITOR, "-projectPath", PROJECT, "-multivy-editor-port", str(PORT), "-logFile", log])
    b = Bridge()
    try:
        h.log("waiting for the editor bridge (a first open imports the project)...")
        if not b.connect(1200):
            check("the editor bridge answers", False, f"see {log}")
            return
        status = b.idle()
        h.log(f"editor: {status.get('unity')} {status.get('project')}")
        r = b.call("execute", target="PointerProbe.Setup", timeout=120)
        check("the probe scene is set up", r.get("ok") and r.get("result") == "ok", str(r))
        time.sleep(2)

        # 1. The panes.
        r = b.call("windows")
        wins = r.get("windows", [])
        for w in wins:
            h.log(f"   pane {w['type']:28} {w['title']!r:16} x={w['x']:.0f} y={w['y']:.0f} {w['width']:.0f}x{w['height']:.0f}")
        h.log(f"   pixelsPerPoint {r.get('pixelsPerPoint')}")
        json.dump(r, open(os.path.join(OUT, "windows.json"), "w"), indent=2)
        hier = next((w for w in wins if w["type"] == "SceneHierarchyWindow"), None)
        scene = next((w for w in wins if w["type"] == "SceneView"), None)
        check("windows lists the Hierarchy and the Scene view", hier and scene)
        if not (hier and scene):
            return

        # 2. Hierarchy rows, top to bottom.
        ppp = r.get("pixelsPerPoint", 1)
        seen = []
        x = hier["x"] + 60 * ppp
        y = hier["y"] + 4 * ppp
        while y < hier["y"] + 160 * ppp:
            res = b.call("pointer", x=x, y=y)
            sel = res.get("selection")
            seen.append((round((y - hier["y"]) / ppp), sel, res.get("window"), res.get("events")))
            y += 6 * ppp
        for row in seen:
            h.log(f"   hierarchy +{row[0]:3}pt -> selection {row[1]}  ({row[2]}, {row[3]})")
        names = [s[1] for s in seen if s[1]]
        check("Hierarchy: clicks select rows", any(n == ["Probe A"] for n in names) and any(n == ["Probe B"] for n in names)
              and any(n == ["Probe C"] for n in names), str(sorted({tuple(n) for n in names})))

        # 3. Scene view picking.
        picked = {}
        for name in ("Probe A", "Probe B", "Probe C"):
            b.call("pointer", x=scene["x"] + 5, y=scene["y"] + scene["height"] - 5)   # empty space first: deselect
            at = b.call("execute", target="PointerProbe.ScreenPointOf", args=name).get("result", "")
            if not at:
                picked[name] = "no point"
                continue
            px, py = (float(v) for v in at.split(","))
            res = b.call("pointer", x=px, y=py)
            time.sleep(0.3)
            picked[name] = (b.call("selection").get("selection"), res.get("events"), at)
            h.log(f"   scene click on {name} at {at}: {picked[name]}")
        check("Scene view: a click picks the cube under it",
              all(isinstance(v, tuple) and v[0] == [k] for k, v in picked.items()), str({k: v[0] if isinstance(v, tuple) else v for k, v in picked.items()}))

        # 4. Drag Probe C onto Probe A in the Hierarchy.
        # The middle of each row: near a row's top or bottom edge a drop inserts above or below it instead.
        spans = {}
        for off, sel, *_ in seen:
            if sel and len(sel) == 1:
                spans.setdefault(sel[0], []).append(off)
        rows = {name: sum(v) / len(v) for name, v in spans.items()}
        if "Probe A" in rows and "Probe C" in rows:
            ya, yc = hier["y"] + rows["Probe A"] * ppp, hier["y"] + rows["Probe C"] * ppp
            res = b.call("pointer", mode="drag", x=x, y=yc, x2=x, y2=ya, timeout=20)
            h.log(f"   drag in the Hierarchy ran as {res.get('mode')!r}: {res.get('error') or ''}")
            time.sleep(0.5)
            parent = b.call("execute", target="PointerProbe.ParentOf", args="Probe C").get("result")
            h.log(f"   drag: {res.get('events')}")
            check("Hierarchy: dragging Probe C onto Probe A parents it", parent == "Probe A", f"parent {parent!r}")
        else:
            check("Hierarchy: dragging Probe C onto Probe A parents it", False, "rows not found")

        # 5. An in-pane drag: a selection rectangle in the Scene view around Probe A and Probe B.
        pa = [float(v) for v in b.call("execute", target="PointerProbe.ScreenPointOf", args="Probe A")["result"].split(",")]
        pb = [float(v) for v in b.call("execute", target="PointerProbe.ScreenPointOf", args="Probe B")["result"].split(",")]
        half = (pb[0] - pa[0]) * 0.45
        b.call("pointer", x=scene["x"] + 5, y=scene["y"] + scene["height"] - 5)   # deselect
        res = b.call("pointer", mode="drag", x=pa[0] - half, y=pa[1] - half, x2=pb[0] + half, y2=pb[1] + half, timeout=20)
        sel = sorted(b.call("selection").get("selection") or [])
        h.log(f"   rectangle drag: {res.get('mode')!r} {res.get('events')} -> {sel}")
        check("Scene view: a rectangle drag selects the cubes in it", sel == ["Probe A", "Probe B"], str(sel))
    finally:
        try:
            b.call("quit", timeout=10)
            editor.wait(60)
        except Exception:
            editor.kill()
        failed = [r for r in RESULTS if not r[1]]
        h.log(f"{len(RESULTS) - len(failed)}/{len(RESULTS)} checks passed")


if __name__ == "__main__":
    main()
    sys.exit(1 if any(not r[1] for r in RESULTS) else 0)
