"""Client for the Multivy editor bridge in a Unity Editor started with -multivy.

    python multivy_editor.py [--port N] [--json] <command> [key=value ...]

Commands that wait until the editor has finished:
    refresh                       import changes, compile; prints compile errors (exit 1 if any)
    play / stop                   enter / leave Play mode (the game is then on port 47811: multivy_unity.py)
    tests [mode=PlayMode] [filter=MyTests]    run tests; prints failures (exit 1 if any)

Passed straight through:
    status | errors | log [since=N] [count=N] | pause value=true | menu target="File/Save Project"
    execute target=Namespace.Class.Method [args="..."]   (static method, e.g. a build)
    open path=Assets/Scenes/Main.unity | save | quit | help

Compiling and entering Play mode reload the editor's scripts, which drops the connection; this client
reconnects and polls `status`. When the editor's main thread is blocked (usually a modal dialog), status says
`stalledFor`; see `python multivy.py dialogs`.
"""
import json
import socket
import sys
import time

DEFAULT_PORT = 47810
RUNTIME_PORT = 47811


class EditorBridge:
    def __init__(self, port=DEFAULT_PORT):
        self.port = port
        self.sock = None
        self.next_id = 0

    def _connect(self, timeout):
        self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=timeout)
        self.file = self.sock.makefile("rwb")

    def send(self, cmd, timeout=None, **fields):
        """One request. timeout=None waits as long as it takes (builds)."""
        if self.sock is None:
            self._connect(timeout or 10)
        self.sock.settimeout(timeout)
        self.next_id += 1
        self.file.write((json.dumps({"id": str(self.next_id), "cmd": cmd, **fields}) + "\n").encode("utf-8"))
        self.file.flush()
        line = self.file.readline()
        if not line:
            self.close()
            raise ConnectionError("the editor closed the connection")
        return json.loads(line)

    def try_send(self, cmd, timeout=5, **fields):
        """Like send, but None while the editor is reloading or unreachable."""
        try:
            return self.send(cmd, timeout=timeout, **fields)
        except (OSError, ConnectionError, ValueError):
            self.close()
            return None

    def close(self):
        if self.sock:
            try:
                self.sock.close()
            except OSError:
                pass
        self.sock = None

    def wait(self, done, limit=600, quiet=False):
        """Polls status until done(status) is true. Reports a blocked main thread once."""
        start, warned = time.time(), False
        while time.time() - start < limit:
            s = self.try_send("status")
            if s is not None:
                if s.get("stalledFor", 0) > 10 and not warned and not quiet:
                    print(f"! editor blocked for {s['stalledFor']:.0f}s: {s.get('hint', '')}", file=sys.stderr)
                    warned = True
                if done(s):
                    return s
            time.sleep(0.5)
        raise TimeoutError(f"gave up after {limit}s")


def dialogs():
    """The modal dialogs on Multivy's desktop, as text; empty if none (or no Multivy desktop)."""
    import os
    import subprocess
    tool = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "spike", "multivy.py")
    out = subprocess.run([sys.executable, tool, "dialogs"], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout
    lines = [l for l in out.splitlines() if l.strip() and not l.startswith("---") and l != "no dialogs" and "no Multivy desktop" not in l]
    return "\n".join(lines)


def runtime_ready(seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        try:
            with socket.create_connection(("127.0.0.1", RUNTIME_PORT), timeout=2) as s:
                s.sendall(b'{"id":"1","cmd":"ping"}\n')
                return json.loads(s.makefile("rb").readline())
        except (OSError, ValueError):
            time.sleep(0.5)
    return None


def idle(s):
    return not s["compiling"] and not s["updating"] and not s["changingPlayMode"]


def cmd_refresh(b):
    before = b.wait(idle)["compileGeneration"]
    reply = b.send("refresh", timeout=600)
    if not reply.get("ok"):
        return reply
    start = time.time()
    # a compile, if one was needed, bumps the generation (and usually reloads the domain); none within 3 s means none was needed
    s = b.wait(lambda s: idle(s) and (s["compileGeneration"] > before or time.time() - start > 3))
    return {"ok": not s["compileFailed"], "compiled": s["compileGeneration"] > before, "errors": s["errors"]}


def cmd_play(b):
    reply = b.send("play", timeout=30)
    if not reply.get("ok"):
        return reply
    s = b.wait(lambda s: s["playing"] and idle(s))
    return {"ok": True, "playing": True, "scene": s["scene"], "runtime": runtime_ready()}


def cmd_stop(b):
    b.send("stop", timeout=30)
    s = b.wait(lambda s: not s["playing"] and idle(s))
    return {"ok": True, "playing": False, "scene": s["scene"]}


def cmd_tests(b, fields):
    reply = b.send("tests", timeout=60, **fields)
    if not reply.get("ok"):
        return reply
    start = time.time()
    while time.time() - start < 3600:
        b.wait(lambda s: not s["testsRunning"] and idle(s), limit=3600)
        reply = b.try_send("testresult", timeout=30)
        if reply and not reply["running"] and reply["result"]:
            result = reply["result"]
            return {"ok": result["failed"] == 0, **result}
        time.sleep(1)
    raise TimeoutError("tests didn't finish within an hour")


def parse_value(text):
    if text in ("true", "false"):
        return text == "true"
    for kind in (int, float):
        try:
            return kind(text)
        except ValueError:
            pass
    return text


def main(argv):
    port, raw = DEFAULT_PORT, False
    while argv and argv[0].startswith("--"):
        flag = argv.pop(0)
        if flag == "--port":
            port = int(argv.pop(0))
        elif flag == "--json":
            raw = True
    if not argv:
        print(__doc__)
        return 2
    cmd, fields = argv[0], {}
    for arg in argv[1:]:
        key, _, value = arg.partition("=")
        fields[key] = parse_value(value)

    b = EditorBridge(port)
    # The editor may be starting (a cold start takes minutes) or reloading scripts. A dialog shown before scripts
    # load (scene backup recovery, Safe Mode) blocks it before the bridge exists: look for those while waiting.
    start = next_check = time.time()
    while b.try_send("status") is None:
        if time.time() - start > 180:
            print(f"no Multivy editor bridge on 127.0.0.1:{port}. Start the editor with -multivy "
                  f"(and the package com.multivy.bridge in the project).", file=sys.stderr)
            return 1
        if time.time() >= next_check:
            next_check = time.time() + 15
            waiting = dialogs()
            if waiting:
                print("the editor is waiting for an answer before it can start:\n" + waiting +
                      "\nanswer with: python multivy.py answer \"<title>\" <button>", file=sys.stderr)
                return 1
        time.sleep(1)

    if cmd == "refresh":
        reply = cmd_refresh(b)
    elif cmd == "play":
        reply = cmd_play(b)
    elif cmd == "stop":
        reply = cmd_stop(b)
    elif cmd == "tests":
        reply = cmd_tests(b, fields)
    else:
        reply = b.send(cmd, timeout=None, **fields)
    b.close()

    sys.stdout.reconfigure(encoding="utf-8")
    if not raw and cmd == "refresh" and reply.get("ok") is not None and "errors" in reply:
        print(("compiled" if reply.get("compiled") else "nothing to compile") if reply["ok"] else "COMPILE ERRORS:")
        for e in reply["errors"]:
            print("  " + e)
    else:
        print(json.dumps(reply, indent=2, ensure_ascii=False))
    return 0 if reply.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
