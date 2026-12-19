"""Spike C1 probe: why a UI Automation Invoke on a Win32 button takes 2 s. Run through harness.py.

Times, for one button each: UIA Invoke (when the app saw the click vs when the call returned), LegacyIAccessible
DoDefaultAction, posted BM_CLICK, and posted mouse messages.
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import c1_cursors as c  # noqa: E402

user32 = c.user32
U = c.U


def seen_after(log_path, n, t0, limit=5):
    """ms from t0 until the log has n events."""
    end = time.time() + limit
    while time.time() < end:
        if len(c.events(log_path)) >= n:
            return (time.perf_counter() - t0) * 1000
        time.sleep(0.002)
    return None


proc, view, log_path = c.start_target("Probe view P", 60, 60, 600, 400)
try:
    import comtypes.client
    uia = comtypes.client.CreateObject(U.CUIAutomation, interface=U.IUIAutomation)

    def element(dx, dy):
        return uia.ElementFromPoint(U.tagPOINT(*c.child_point(view, dx, dy)))

    n = 0
    for name, run in (
        ("UIA Invoke", lambda: element(80, 38).GetCurrentPattern(10000).QueryInterface(U.IUIAutomationInvokePattern).Invoke()),
        ("LegacyIAccessible DoDefaultAction",
         lambda: element(220, 38).GetCurrentPattern(10018).QueryInterface(U.IUIAutomationLegacyIAccessiblePattern).DoDefaultAction()),
        ("posted BM_CLICK", lambda: user32.PostMessageW(element(80, 38).CurrentNativeWindowHandle, 0x00F5, 0, 0)),
        ("posted mouse down/up", lambda: [user32.PostMessageW(element(220, 38).CurrentNativeWindowHandle, m, w, (18 << 16) | 60)
                                          for m, w in ((0x0201, 1), (0x0202, 0))]),
    ):
        t0 = time.perf_counter()
        import threading
        th = threading.Thread(target=run)
        th.start()
        seen = seen_after(log_path, n + 1, t0)
        th.join(10)
        returned = (time.perf_counter() - t0) * 1000
        got = c.events(log_path)[n:]
        n = len(c.events(log_path))
        c.h.log(f"{name:36}  app saw it after {seen and round(seen)} ms, call returned after {returned:.0f} ms  {got}")
        time.sleep(0.3)
finally:
    proc.kill()
