"""Under harness.py: a process started through WMI with WinstationDesktop set to this desktop - as Multivy starts
apps - lands here? It has no window: it only writes down the desktop it is on."""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import m1_e2e_helpers as h  # noqa: E402

out = os.path.join(os.path.dirname(h.DATA), "wmi-desktop.txt")
if os.path.exists(out):
    os.remove(out)
pythonw = os.path.join(os.path.dirname(sys.executable), "pythonw.exe")
probe = ("import ctypes;u=ctypes.WinDLL('user32');b=ctypes.create_unicode_buffer(128);"
         "u.GetUserObjectInformationW(u.GetThreadDesktop(ctypes.WinDLL('kernel32').GetCurrentThreadId()),2,b,256,None);"
         f"open(r'{out}','w').write(b.value)")
desktop = os.environ["MULTIVY_TEST_DESKTOP"]
ps = (f"$s = New-CimInstance -ClassName Win32_ProcessStartup -ClientOnly -Property @{{WinstationDesktop='WinSta0\\{desktop}'}}; "
      f"Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{{CommandLine='\"{pythonw}\" -c \"{probe}\"'; "
      f"ProcessStartupInformation=$s}} | Select-Object -ExpandProperty ReturnValue")
print("WMI returned", subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True).stdout.strip())
for _ in range(20):
    if os.path.exists(out):
        break
    time.sleep(0.5)
print("the WMI-started process was on:", open(out).read() if os.path.exists(out) else "(no answer)")
