"""M4: Settings > AI - the permissions saved through the host, the command for Claude Code, the activity log.

Never presses Copy: the clipboard belongs to the window station, shared with the user's desktop.
"""
import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
from m3_helpers import *  # noqa: E402,F403

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
# An activity log as the MCP server writes it.
with open(os.path.join(h.DATA, "mcp-activity.jsonl"), "w", encoding="utf-8") as f:
    for i, tool in enumerate(["instance_info", "ui_tree", "ui_invoke"]):
        f.write(json.dumps({"at": f"2026-11-12T21:3{i}:00Z", "instance": "i1", "tool": tool, "args": "{}",
                            "ok": tool != "ui_invoke", "ms": 10}) + "\n")


def by_id(auto_id):
    """Through the whole tree: the page is long, and a direct search misses what is scrolled out of view."""
    found = [c for c in win.wrapper_object().descendants() if c.element_info.automation_id == auto_id]
    return found[0] if found else None


h.select_nav(win, "Settings")
h.wait(lambda: by_id("RefreshActivity"), 20, "the Settings page")
by_id("RefreshActivity").invoke()
time.sleep(0.5)
command = by_id("McpCommand").get_value()
h.log(f"the command for Claude Code: {command}")
section = by_id("ClaudeSection").get_value()
h.log(f"the CLAUDE.md section starts: {section.splitlines()[0]!r} ({len(section.splitlines())} lines)")
rows = [t.window_text() for t in win.wrapper_object().descendants(control_type="Text")
        if any(name in t.window_text() for name in ("instance_info", "ui_tree", "ui_invoke"))]
h.log(f"activity: {rows}")
act = by_id("McpAct")
h.log(f"'Act in its apps' on: {act.get_toggle_state() == 1}")
act.toggle()
time.sleep(1)
saved = json.load(open(os.path.join(h.DATA, "settings.json"), encoding="utf-8"))
h.log(f"after switching it off, settings.json: {saved}; the switch shows on: {by_id('McpAct').get_toggle_state() == 1}")
shot(main, "19-settings-ai.png")
h.kill_multivy()
h.log("done")
