"""Client for the Multivy Bridge in a Unity player started with -multivy.

    python multivy_unity.py [--port N] [--json] <command> [key=value ...]

    python multivy_unity.py ping
    python multivy_unity.py ui                        # clickable elements, with screen rects
    python multivy_unity.py click target=Play         # by label, name, path or #id
    python multivy_unity.py click x=640 y=400         # screenshot pixels, top-left origin
    python multivy_unity.py type target=Name text="Kristian" submit=true
    python multivy_unity.py screenshot path=C:\\tmp\\shot.png
    python multivy_unity.py wait target="Who's riding?" seconds=20
    python multivy_unity.py log since=0 count=20
    python multivy_unity.py call target=teleport args="km 12"
    python multivy_unity.py help

From Python: Bridge().send("click", target="Play").
"""
import json
import socket
import sys

DEFAULT_PORT = 47811


class Bridge:
    def __init__(self, port=DEFAULT_PORT, host="127.0.0.1", timeout=60):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.file = self.sock.makefile("rwb")
        self.next_id = 0

    def send(self, cmd, **fields):
        self.next_id += 1
        request = {"id": str(self.next_id), "cmd": cmd, **fields}
        self.file.write((json.dumps(request) + "\n").encode("utf-8"))
        self.file.flush()
        line = self.file.readline()
        if not line:
            raise ConnectionError("the player closed the connection")
        return json.loads(line)

    def close(self):
        self.sock.close()


def parse_value(text):
    if text in ("true", "false"):
        return text == "true"
    for kind in (int, float):
        try:
            return kind(text)
        except ValueError:
            pass
    return text


def print_ui(reply):
    print(f"{reply['width']}x{reply['height']}  (r = reachable, i = interactable)")
    for e in reply["elements"]:
        flags = ("r" if e["reachable"] else "-") + ("i" if e["interactable"] else "-")
        rect = f"{e['x']},{e['y']} {e['w']}x{e['h']}"
        print(f"  #{e['id']:<8} {flags} {rect:<20} {e['kind']:<14} {e['label'] or '(' + e['name'] + ')'}")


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

    try:
        bridge = Bridge(port)
    except OSError as e:
        print(f"no Multivy Bridge on 127.0.0.1:{port} ({e}). Start the player with -multivy.", file=sys.stderr)
        return 1
    reply = bridge.send(cmd, **fields)
    bridge.close()

    sys.stdout.reconfigure(encoding="utf-8")
    if not raw and reply.get("ok") and cmd == "ui":
        print_ui(reply)
    else:
        print(json.dumps(reply, indent=2, ensure_ascii=False))
    return 0 if reply.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
