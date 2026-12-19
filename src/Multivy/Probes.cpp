#include "pch.h"
#include "Probes.h"
#include "CommandLine.h"
#include "Native/Job.h"
#include "Native/Packaged.h"
#include "Native/Shell.h"
#include "Native/Windows.h"
#include "Trace.h"

#include <ShlObj.h>
#include <appmodel.h>

namespace Multivy::Probes
{
    namespace
    {
        std::wstring LocalAppData()
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path))) result = path;
            CoTaskMemFree(path);
            return result;
        }

        std::wstring ProbeFolder()
        {
            return LocalAppData() + L"\\Multivy.Probe";
        }

        /// The package this process runs in, or "none".
        std::wstring PackageFamily()
        {
            UINT32 length = 0;
            if (GetCurrentPackageFamilyName(&length, nullptr) != ERROR_INSUFFICIENT_BUFFER) return L"none";
            std::wstring family(length, L'\0');
            if (GetCurrentPackageFamilyName(&length, family.data()) != ERROR_SUCCESS) return L"none";
            family.resize(length ? length - 1 : 0);
            return family;
        }

        void WriteUtf8(std::wstring const& path, std::wstring const& text)
        {
            int bytes = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), nullptr, 0,
                                            nullptr, nullptr);
            std::string utf8(bytes, '\0');
            WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), utf8.data(), bytes, nullptr,
                                nullptr);
            HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                      nullptr);
            if (file == INVALID_HANDLE_VALUE) return;
            DWORD written = 0;
            WriteFile(file, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
            CloseHandle(file);
        }

        struct Launched
        {
            bool Started{ false };
            DWORD Error{ 0 };
            bool InJob{ false };
            DWORD ExitCode{ 0 };
        };

        /// Starts command suspended - with the desktop app policy when policy
        /// is not 0 - puts it in the job, lets it run, and waits for it.
        Launched Launch(std::wstring command, DWORD policy, HANDLE job)
        {
            Launched result;

            STARTUPINFOEXW startup{};
            startup.StartupInfo.cb = sizeof(startup);
            std::vector<BYTE> attributes;
            DWORD flags = CREATE_SUSPENDED | CREATE_NO_WINDOW;
            if (policy)
            {
                SIZE_T size = 0;
                InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
                attributes.resize(size);
                startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
                InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size);
                UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_DESKTOP_APP_POLICY,
                                          &policy, sizeof(policy), nullptr, nullptr);
                flags |= EXTENDED_STARTUPINFO_PRESENT;
            }

            PROCESS_INFORMATION process{};
            result.Started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr,
                                            &startup.StartupInfo, &process) != 0;
            if (!result.Started)
            {
                result.Error = GetLastError();
            }
            else
            {
                if (job && AssignProcessToJobObject(job, process.hProcess))
                {
                    BOOL in = FALSE;
                    IsProcessInJob(process.hProcess, job, &in);
                    result.InJob = in != FALSE;
                }
                ResumeThread(process.hThread);
                WaitForSingleObject(process.hProcess, 20000);
                GetExitCodeProcess(process.hProcess, &result.ExitCode);
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
            }
            if (policy) DeleteProcThreadAttributeList(startup.lpAttributeList);
            return result;
        }

        /// Installs a low-level mouse hook on a thread of its own, as the
        /// focus guard will, and reports whether Windows took it.
        std::wstring MouseHookResult()
        {
            std::wstring result;
            std::thread worker([&result]
            {
                HHOOK hook = SetWindowsHookExW(WH_MOUSE_LL, [](int code, WPARAM wParam, LPARAM lParam) -> LRESULT
                {
                    return CallNextHookEx(nullptr, code, wParam, lParam);
                }, GetModuleHandleW(nullptr), 0);
                result = hook ? L"installed" : L"refused (" + std::to_wstring(GetLastError()) + L")";
                if (hook)
                {
                    // Pumped a moment, as a hook thread must be.
                    auto end = GetTickCount64() + 500;
                    MSG msg;
                    while (GetTickCount64() < end)
                    {
                        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
                        Sleep(10);
                    }
                    UnhookWindowsHookEx(hook);
                }
            });
            worker.join();
            return result;
        }

        /// Registers F24 as a hotkey, presses it with SendInput, and reports
        /// whether the hotkey arrived - the focus guard's way of earning the
        /// right to set the foreground (DESIGN.md section 10).
        std::wstring HotkeyResult()
        {
            constexpr int Id = 0xB0B;
            if (!RegisterHotKey(nullptr, Id, MOD_NOREPEAT, VK_F24))
                return L"not registered (" + std::to_wstring(GetLastError()) + L")";

            INPUT keys[2]{};
            keys[0].type = keys[1].type = INPUT_KEYBOARD;
            keys[0].ki.wVk = keys[1].ki.wVk = VK_F24;
            keys[1].ki.dwFlags = KEYEVENTF_KEYUP;
            UINT sent = SendInput(2, keys, sizeof(INPUT));

            bool arrived = false;
            auto end = GetTickCount64() + 500;
            MSG msg;
            while (!arrived && GetTickCount64() < end)
            {
                arrived = PeekMessageW(&msg, nullptr, WM_HOTKEY, WM_HOTKEY, PM_REMOVE) != 0;
                if (!arrived) Sleep(5);
            }
            UnregisterHotKey(nullptr, Id);
            return L"SendInput " + std::to_wstring(sent) + L"/2, hotkey " + (arrived ? L"arrived" : L"did NOT arrive");
        }
    }

    int RunIdentityProbe(std::wstring const& label)
    {
        if (auto next = CommandLine::Value(L"--then"))
        {
            auto command = L"\"" + Native::Shell::ExecutablePath() + L"\" --probe-identity=" + *next;
            Launch(command, 0, nullptr);
        }

        CreateDirectoryW(ProbeFolder().c_str(), nullptr);
        WriteUtf8(ProbeFolder() + L"\\" + label + L".txt",
                  L"label=" + label + L"\r\npackage=" + PackageFamily() + L"\r\npid=" +
                      std::to_wstring(GetCurrentProcessId()) + L"\r\n");
        return 0;
    }

    int RunCommandProbe(std::wstring const& command)
    {
        auto launched = Launch(command, 0, nullptr);
        return launched.Started ? static_cast<int>(launched.ExitCode) : -1;
    }

    int RunPackageProbe()
    {
        std::wstring report = L"Multivy package probe (R4)\r\n";
        report += L"this process: package=" + PackageFamily() + L"\r\n";

        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        auto self = L"\"" + Native::Shell::ExecutablePath() + L"\"";
        auto cmdWrite = [](std::wstring const& label)
        {
            return L"cmd.exe /c mkdir \"%LOCALAPPDATA%\\Multivy.Probe\" 2>nul & echo written > "
                   L"\"%LOCALAPPDATA%\\Multivy.Probe\\" + label + L".txt\"";
        };

        struct Case
        {
            wchar_t const* Name;
            std::wstring Command;
            DWORD Policy;
        };
        std::vector<Case> cases{
            { L"Multivy.exe, plain", self + L" --probe-identity=plain --then=plain-grandchild", 0 },
            { L"Multivy.exe, breakaway policy (ENABLE_PROCESS_TREE)",
              self + L" --probe-identity=tree --then=tree-grandchild",
              PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE },
            { L"cmd.exe, plain", cmdWrite(L"cmd-plain"), 0 },
            { L"cmd.exe, breakaway policy", cmdWrite(L"cmd-tree"),
              PROCESS_CREATION_DESKTOP_APP_BREAKAWAY_ENABLE_PROCESS_TREE },
        };

        for (auto const& c : cases)
        {
            auto launched = Launch(c.Command, c.Policy, job);
            report += std::wstring(c.Name) + L": " +
                      (launched.Started ? L"started, in our job: " + std::wstring(launched.InJob ? L"yes" : L"NO") +
                                              L", exit " + std::to_wstring(launched.ExitCode)
                                        : L"NOT started (" + std::to_wstring(launched.Error) + L")") +
                      L"\r\n";
        }

        report += L"low-level mouse hook: " + MouseHookResult() + L"\r\n";
        report += L"F24 hotkey: " + HotkeyResult() + L"\r\n";
        report += L"the children's reports are in %LOCALAPPDATA%\\Multivy.Probe, or - where a write was "
                  L"redirected - the package's LocalCache\\Local\\Multivy.Probe\r\n";

        CloseHandle(job);
        WriteUtf8(Native::Shell::LogDirectory() + L"probe.txt", report);
        Trace::Log(L"probe: package probe written");
        return 0;
    }

    int RunActivateProbe(std::wstring const& appUserModelId)
    {
        // A packaged app started into a job of its own (instance "probe"):
        // where its process lands, and its windows (DESIGN.md section 11).
        Native::Job job(L"probe");
        auto started = Native::Packaged::Activate(appUserModelId, L"probe", Native::Shell::ExecutablePath());
        std::wstring report = L"Multivy activation probe: " + appUserModelId + L"\r\n";
        report += L"full name: " + Native::Packaged::FullNameOf(appUserModelId) + L"\r\n";
        report += started.Ok ? L"started, pid " + std::to_wstring(started.ProcessId) + L"\r\n"
                             : L"NOT started: " + started.Error + L"\r\n";
        Sleep(3000);
        report += L"in the job: " + std::wstring(started.Ok && job.Contains(started.ProcessId) ? L"yes" : L"NO") + L"\r\n";
        for (auto pid : job.ProcessIds())
            report += L"  job process " + std::to_wstring(pid) + L" " + Native::Windows::ExecutableOf(pid) + L"\r\n";
        if (started.Process) CloseHandle(started.Process);
        WriteUtf8(Native::Shell::LogDirectory() + L"probe.txt", report);
        // Left running for a look; the caller closes it.
        Sleep(INFINITE);
        return 0;
    }
}
