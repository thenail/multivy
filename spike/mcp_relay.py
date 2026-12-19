"""An MCP client inside an instance, for the tests: started from the instance's taskbar (so it is in the instance's
job, as Claude Code in the instance's VS Code is), it starts Multivy's MCP server and relays the test's requests to it.

    pythonw mcp_relay.py <Multivy.exe> <folder>

The test writes <folder>/req-N.json (a JSON-RPC request); the relay writes the answer to <folder>/resp-N.json.
"""
import json
import os
import subprocess
import sys
import time

exe, folder = sys.argv[1], sys.argv[2]
server = subprocess.Popen([exe, "--mcp"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, creationflags=0x08000000)
n = 1
idle_since = time.time()
while time.time() - idle_since < 600:
    request = os.path.join(folder, f"req-{n}.json")
    if not os.path.exists(request):
        time.sleep(0.1)
        continue
    time.sleep(0.05)
    with open(request, encoding="utf-8") as f:
        message = json.load(f)
    server.stdin.write((json.dumps(message) + "\n").encode("utf-8"))
    server.stdin.flush()
    answer = server.stdout.readline().decode("utf-8") if "id" in message else "{}"
    with open(os.path.join(folder, f"resp-{n}.tmp"), "w", encoding="utf-8") as f:
        f.write(answer)
    os.replace(os.path.join(folder, f"resp-{n}.tmp"), os.path.join(folder, f"resp-{n}.json"))
    n += 1
    idle_since = time.time()
server.stdin.close()
