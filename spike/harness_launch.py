"""Under harness.py: an app Multivy starts in an instance (through WMI) lands on Multivy's desktop - the hidden one -
not the user's. The app has no window; it writes down its desktop and job."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402
import m35_e2e as m35  # noqa: E402

out = os.path.join(os.path.dirname(h.DATA), "launch-desktop.txt")
script = os.path.join(os.path.dirname(h.DATA), "desktop_probe.py")
with open(script, "w") as f:
    f.write("import ctypes\n"
            "u = ctypes.WinDLL('user32'); b = ctypes.create_unicode_buffer(128)\n"
            "u.GetUserObjectInformationW(u.GetThreadDesktop(ctypes.WinDLL('kernel32').GetCurrentThreadId()), 2, b, 256, None)\n"
            f"open(r'{out}', 'w').write(b.value)\n")
if os.path.exists(out):
    os.remove(out)
pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
lnk = os.path.join(os.path.dirname(h.DATA), "Desktop probe.lnk")
subprocess.run(["powershell", "-NoProfile", "-Command",
                f"$s=(New-Object -ComObject WScript.Shell).CreateShortcut('{lnk}'); $s.TargetPath='{pythonw}'; "
                f"$s.Arguments='\"{script}\"'; $s.Save()"], check=True)

h.fresh_start()
win = h.main_window()
main = win.wrapper_object().handle
win.child_window(auto_id="EmptyNewButton").invoke()
h.wait(lambda: win.child_window(auto_id="NewName").is_visible(), 5, "new page")
win.child_window(auto_id="NewName").set_edit_text("Where")
win.child_window(auto_id="CreateButton").invoke()
h.wait(lambda: h.text_of(win, "InstanceName") == "Where", 15, "instance page")
m35.add_program(win, main, lnk)
h.wait(lambda: win.child_window(title="Desktop probe", control_type="Button").exists(), 10, "the pin")
m35.start_pin(win, "Desktop probe")
h.wait(lambda: os.path.exists(out), 15, "the probe's answer")
time.sleep(0.5)
h.log(f"the app Multivy started is on the desktop: {open(out).read()!r} (Multivy's: {os.environ['MULTIVY_TEST_DESKTOP']!r})")
h.kill_multivy()
