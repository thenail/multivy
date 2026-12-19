"""Runs ON the hidden desktop (via `multivy.py dialogs` / `multivy.py answer`): lists the modal dialogs
there (Win32 #32770 windows, as Unity's and most apps' message boxes are) with their text and buttons,
or presses a button in one through UI Automation.

    python dialogs.py                      list
    python dialogs.py <title-part> <button>  press
"""
import ctypes
import ctypes.wintypes as wt
import sys

user32 = ctypes.WinDLL("user32", use_last_error=True)
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
from pywinauto import Desktop  # noqa: E402

sys.stdout.reconfigure(encoding="utf-8")

# Win32 enumeration, not UIA's top-level list, which can miss a dialog whose owner's main thread is busy
handles = []


@ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
def each(h, _):
    cls = ctypes.create_unicode_buffer(64)
    user32.GetClassNameW(h, cls, 64)
    if cls.value == "#32770" and user32.IsWindowVisible(h):
        handles.append(h)
    return True


user32.EnumWindows(each, 0)
dialogs = [Desktop(backend="uia").window(handle=h).wrapper_object() for h in handles]

if len(sys.argv) < 3:
    if not dialogs:
        print("no dialogs")
    for d in dialogs:
        texts = [c.window_text() for c in d.descendants() if c.element_info.control_type in ("Text", "Edit") and c.window_text()]
        buttons = [c.window_text() for c in d.descendants(control_type="Button") if c.window_text() and c.window_text() != "Close"]
        print(f"[{d.window_text()}] pid {d.process_id()}")
        for t in texts:
            print(f"    {t}")
        print(f"    buttons: {', '.join(buttons)}")
    sys.exit(0)

title, button = sys.argv[1], sys.argv[2]
d = next((d for d in dialogs if title.lower() in d.window_text().lower()), None)
if d is None:
    sys.exit(f"no dialog titled like '{title}'")
b = next((c for c in d.descendants(control_type="Button") if c.window_text().lower() == button.lower()), None)
if b is None:
    sys.exit(f"no button '{button}' in [{d.window_text()}]")
pressed, where = b.window_text(), d.window_text()      # gone once the dialog closes
b.iface_invoke.Invoke()
print(f"pressed '{pressed}' in [{where}]")
