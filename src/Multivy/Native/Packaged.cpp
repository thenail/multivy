#include "pch.h"
#include "Native/Packaged.h"
#include "Native/Job.h"

#include <appmodel.h>
#include <ShObjIdl.h>

namespace Multivy::Native::Packaged
{
    namespace
    {
        Launched Fail(std::wstring error)
        {
            Launched result;
            result.Error = std::move(error);
            return result;
        }

        std::wstring Hex(HRESULT hr)
        {
            wchar_t text[16];
            swprintf_s(text, L"0x%08X", static_cast<unsigned>(hr));
            return text;
        }

        /// -p <pid> -tid <thread>, as Windows appends them to the command.
        bool ReadTarget(DWORD& process, DWORD& thread)
        {
            int argc = 0;
            auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
            for (int i = 1; i + 1 < argc; ++i)
            {
                if (_wcsicmp(argv[i], L"-p") == 0) process = wcstoul(argv[i + 1], nullptr, 10);
                if (_wcsicmp(argv[i], L"-tid") == 0) thread = wcstoul(argv[i + 1], nullptr, 10);
            }
            LocalFree(argv);
            return process != 0;
        }

        /// Points a process that hasn't run yet at a desktop: the desktop a
        /// process's first window thread joins is read from its
        /// RTL_USER_PROCESS_PARAMETERS.DesktopInfo (what STARTUPINFO.lpDesktop
        /// sets), which is still only data before its first thread runs.
        bool PointAtDesktop(HANDLE process, std::wstring const& desktop)
        {
            struct BasicInformation
            {
                LONG ExitStatus;
                void* PebBaseAddress;
                ULONG_PTR AffinityMask;
                LONG BasePriority;
                ULONG_PTR UniqueProcessId;
                ULONG_PTR InheritedFromUniqueProcessId;
            } basic{};
            struct UnicodeString
            {
                USHORT Length;
                USHORT MaximumLength;
                ULONG Padding;
                ULONG64 Buffer;
            };
            static_assert(sizeof(void*) == 8, "the offsets below are x64's");
            constexpr size_t ParametersInPeb = 0x20;
            constexpr size_t DesktopInParameters = 0xC0;

            using Query = LONG(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);
            static auto query = reinterpret_cast<Query>(
                GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
            if (!query || query(process, 0, &basic, sizeof(basic), nullptr) < 0 || !basic.PebBaseAddress) return false;

            ULONG64 parameters = 0;
            SIZE_T done = 0;
            if (!ReadProcessMemory(process, static_cast<BYTE*>(basic.PebBaseAddress) + ParametersInPeb, &parameters,
                                   sizeof(parameters), &done) || !parameters)
                return false;

            std::wstring full = L"WinSta0\\" + desktop;
            SIZE_T bytes = (full.size() + 1) * sizeof(wchar_t);
            void* remote = VirtualAllocEx(process, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            if (!remote || !WriteProcessMemory(process, remote, full.c_str(), bytes, &done)) return false;
            UnicodeString text{ static_cast<USHORT>(full.size() * sizeof(wchar_t)), static_cast<USHORT>(bytes), 0,
                                reinterpret_cast<ULONG64>(remote) };
            if (!WriteProcessMemory(process, reinterpret_cast<void*>(parameters + DesktopInParameters), &text,
                                    sizeof(text), &done))
                return false;

            // Read back: it must say so before the process may run.
            UnicodeString check{};
            return ReadProcessMemory(process, reinterpret_cast<void*>(parameters + DesktopInParameters), &check,
                                     sizeof(check), &done) && check.Buffer == text.Buffer && check.Length == text.Length;
        }
    }

    std::wstring FullNameOf(std::wstring const& appUserModelId)
    {
        auto family = appUserModelId.substr(0, appUserModelId.find(L'!'));
        UINT32 count = 0, length = 0;
        if (GetPackagesByPackageFamily(family.c_str(), &count, nullptr, &length, nullptr) != ERROR_INSUFFICIENT_BUFFER ||
            count == 0)
            return {};
        std::vector<PWSTR> names(count);
        std::vector<wchar_t> buffer(length);
        if (GetPackagesByPackageFamily(family.c_str(), &count, names.data(), &length, buffer.data()) != ERROR_SUCCESS ||
            count == 0)
            return {};
        return names[0];
    }

    Launched Activate(std::wstring const& appUserModelId, std::wstring const& instanceId, std::wstring const& multivy,
                      std::wstring const& desktop)
    {
        struct ComScope
        {
            HRESULT Result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            ~ComScope()
            {
                if (SUCCEEDED(Result)) CoUninitialize();
            }
        } com;

        auto fullName = FullNameOf(appUserModelId);
        if (fullName.empty()) return Fail(L"it isn't installed for you");

        winrt::com_ptr<IPackageDebugSettings> debug;
        HRESULT hr = CoCreateInstance(CLSID_PackageDebugSettings, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(debug.put()));
        if (FAILED(hr)) return Fail(L"package settings: " + Hex(hr));
        winrt::com_ptr<IApplicationActivationManager> activation;
        hr = CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(activation.put()));
        if (FAILED(hr)) return Fail(L"activation: " + Hex(hr));

        // On only for this start: any start of the package meanwhile would
        // come to the instance too. --adopt switches it off itself as well,
        // in case this process doesn't get to.
        std::wstring command = L"\"" + multivy + L"\" --adopt=" + instanceId;
        if (!desktop.empty()) command += L" --desktop=" + desktop;
        hr = debug->EnableDebugging(fullName.c_str(), command.c_str(), nullptr);
        if (FAILED(hr)) return Fail(L"package settings: " + Hex(hr));

        DWORD pid = 0;
        hr = activation->ActivateApplication(appUserModelId.c_str(), nullptr, AO_NOERRORUI, &pid);
        debug->DisableDebugging(fullName.c_str());
        bool outside = false;
        if (hr == HRESULT_FROM_WIN32(ERROR_SYSTEM_NEEDS_REMEDIATION) && !desktop.empty())
            return Fail(L"it's a classic UWP app: Windows runs those only on your own desktop");
        if (hr == HRESULT_FROM_WIN32(ERROR_SYSTEM_NEEDS_REMEDIATION))
        {
            // A classic UWP app (Calculator) refuses a debugger set this way;
            // its window would be ApplicationFrameHost's - a shared process
            // outside the instance - anyway. It starts as usual, outside.
            outside = true;
            hr = activation->ActivateApplication(appUserModelId.c_str(), nullptr, AO_NOERRORUI, &pid);
        }
        if (FAILED(hr)) return Fail(L"Windows could not start it (" + Hex(hr) + L")");

        // ActivateApplication returns with the app still suspended, before
        // Windows has run --adopt: the start is done once the app is in the
        // instance's job (or given up on).
        if (!outside && Job::Exists(instanceId))
        {
            Job job(instanceId);
            for (int i = 0; i < 100 && !job.Contains(pid); ++i) Sleep(100);
        }

        Launched result;
        result.Ok = true;
        result.Outside = outside;
        result.ProcessId = pid;
        result.Process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        return result;
    }

    int Adopt(std::wstring const& instanceId, std::wstring const& desktop)
    {
        DWORD pid = 0, tid = 0;
        if (!ReadTarget(pid, tid)) return 2;

        int code = 1;
        if (HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_DUP_HANDLE |
                                             PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_QUERY_INFORMATION |
                                             PROCESS_SUSPEND_RESUME | PROCESS_VM_OPERATION | PROCESS_VM_READ |
                                             PROCESS_VM_WRITE,
                                         FALSE, pid))
        {
            // Meant for a test desktop: there, or not at all - never on the
            // user's.
            if (!desktop.empty() && !PointAtDesktop(process, desktop))
            {
                TerminateProcess(process, 1);
                CloseHandle(process);
                return 3;
            }
            // Only an instance that exists: no job is made for one that's gone.
            if (Job::Exists(instanceId))
            {
                Job job(instanceId);
                if (job.Valid() && job.Assign(process)) code = 0;
            }

            // Off for this package, whatever happened to the start.
            wchar_t fullName[PACKAGE_FULL_NAME_MAX_LENGTH + 1]{};
            UINT32 length = PACKAGE_FULL_NAME_MAX_LENGTH + 1;
            if (GetPackageFullName(process, &length, fullName) == ERROR_SUCCESS)
            {
                CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
                winrt::com_ptr<IPackageDebugSettings> debug;
                if (SUCCEEDED(CoCreateInstance(CLSID_PackageDebugSettings, nullptr, CLSCTX_INPROC_SERVER,
                                               IID_PPV_ARGS(debug.put()))))
                    debug->DisableDebugging(fullName);
            }
            CloseHandle(process);
        }

        // Started suspended for the debugger: its first thread goes on now.
        if (HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, tid))
        {
            ResumeThread(thread);
            CloseHandle(thread);
        }
        return code;
    }
}
