"""R3: does an instance's job survive the host that made it, and can a new host reopen it by name?

    python r3_jobs.py          runs the whole check (it starts itself as the first "host")

Also checks what WMI's Win32_Process.Create (Multivy's way out of its package, R4) brings along:
whether the process it starts is already in a job, and with what limits.
"""
import ctypes
import ctypes.wintypes as wt
import subprocess
import sys
import time

k = ctypes.WinDLL("kernel32", use_last_error=True)
k.CreateJobObjectW.restype = wt.HANDLE
k.OpenJobObjectW.restype = wt.HANDLE
k.OpenJobObjectW.argtypes = [wt.DWORD, wt.BOOL, wt.LPCWSTR]
k.OpenProcess.restype = wt.HANDLE
k.AssignProcessToJobObject.argtypes = [wt.HANDLE, wt.HANDLE]
k.IsProcessInJob.argtypes = [wt.HANDLE, wt.HANDLE, ctypes.POINTER(wt.BOOL)]
k.QueryInformationJobObject.argtypes = [wt.HANDLE, ctypes.c_int, ctypes.c_void_p, wt.DWORD, ctypes.c_void_p]
k.TerminateJobObject.argtypes = [wt.HANDLE, wt.UINT]
k.DuplicateHandle.argtypes = [wt.HANDLE, wt.HANDLE, wt.HANDLE, ctypes.POINTER(wt.HANDLE), wt.DWORD, wt.BOOL, wt.DWORD]
k.GetCurrentProcess.restype = wt.HANDLE
k.TerminateProcess.argtypes = [wt.HANDLE, wt.UINT]

NAME = "Local\\Multivy.Instance.r3test"
JOB_ALL = 0x1F001F


def first_host():
    """Makes the job, starts an 'app' in it suspended-then-resumed, and exits."""
    job = k.CreateJobObjectW(None, NAME)
    p = subprocess.Popen(["ping", "-n", "40", "127.0.0.1"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, creationflags=0x4 | 0x08000000)
    ok = k.AssignProcessToJobObject(job, int(p._handle))
    if "--anchor" in sys.argv:
        # A copy of the job handle inside the app's own process keeps the job's name alive after the host exits.
        dup = wt.HANDLE()
        k.DuplicateHandle(k.GetCurrentProcess(), job, wt.HANDLE(int(p._handle)), ctypes.byref(dup), 0, False, 2)
    # resume: the main thread, via NtResumeProcess
    ctypes.WinDLL("ntdll").NtResumeProcess(wt.HANDLE(int(p._handle)))
    print(p.pid, int(ok), flush=True)


def job_pids(job):
    buf = (ctypes.c_size_t * 66)()          # JOBOBJECT_BASIC_PROCESS_ID_LIST: two DWORDs, then ULONG_PTRs
    if not k.QueryInformationJobObject(job, 3, buf, ctypes.sizeof(buf), None):
        return None
    count = ctypes.cast(buf, ctypes.POINTER(wt.DWORD))[1]
    return [buf[1 + i] for i in range(count)]


class BASIC_LIMIT(ctypes.Structure):
    _fields_ = [("a", ctypes.c_longlong), ("b", ctypes.c_longlong), ("LimitFlags", wt.DWORD),
                ("MinWs", ctypes.c_size_t), ("MaxWs", ctypes.c_size_t), ("ActiveProcessLimit", wt.DWORD),
                ("Affinity", ctypes.c_size_t), ("Priority", wt.DWORD), ("Scheduling", wt.DWORD)]


class EXT_LIMIT(ctypes.Structure):
    _fields_ = [("Basic", BASIC_LIMIT), ("Io", ctypes.c_ulonglong * 6), ("ProcessMemoryLimit", ctypes.c_size_t),
                ("JobMemoryLimit", ctypes.c_size_t), ("PeakProcess", ctypes.c_size_t), ("PeakJob", ctypes.c_size_t)]


def main():
    for anchor in ([], ["--anchor"]):
        print(f"--- {'with' if anchor else 'without'} a copy of the job handle in the app's process")
        check_job(anchor)
    check_wmi()


def check_job(anchor):
    out = subprocess.run([sys.executable, __file__, "--first", *anchor], capture_output=True, text=True).stdout.split()
    pid, assigned = int(out[0]), out[1] == "1"
    print(f"first host: made {NAME}, started pid {pid}, assigned={assigned}, and exited")
    time.sleep(1)

    job = k.OpenJobObjectW(JOB_ALL, False, NAME)
    print(f"second host: OpenJobObject by name -> {'ok' if job else 'FAILED ' + str(ctypes.get_last_error())}")
    if job:
        h = k.OpenProcess(0x1000, False, pid)
        inside = wt.BOOL()
        k.IsProcessInJob(h, job, ctypes.byref(inside))
        print(f"  pid {pid} still in it: {bool(inside.value)}; processes in the job: {job_pids(job)}")
        k.TerminateJobObject(job, 0)
        time.sleep(0.5)
        print(f"  after TerminateJobObject, processes left: {job_pids(job)}")
        k.CloseHandle(job)
    else:
        subprocess.run(["taskkill", "/F", "/PID", str(pid)], capture_output=True)


def check_wmi():
    # What WMI's processes come with.
    import json
    ps = ("$r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create "
          "-Arguments @{ CommandLine = 'cmd.exe /c ping -n 8 127.0.0.1' }; $r.ProcessId")
    wpid = int(subprocess.run(["powershell", "-NoProfile", "-Command", ps], capture_output=True, text=True).stdout.strip())
    h = k.OpenProcess(0x1000 | 0x0100 | 0x0001, False, wpid)   # query, SET_QUOTA, TERMINATE
    inside = wt.BOOL()
    k.IsProcessInJob(h, None, ctypes.byref(inside))
    print(f"WMI-started pid {wpid}: in some job already: {bool(inside.value)}")
    mine = k.CreateJobObjectW(None, None)
    joined = bool(k.AssignProcessToJobObject(mine, h))
    print(f"  can join a job of ours: {joined}" + ("" if joined else f" (error {ctypes.get_last_error()})"))
    k.TerminateProcess(h, 0)


if __name__ == "__main__":
    first_host() if "--first" in sys.argv else main()
