#include "pch.h"
#include "Native/Launcher.h"
#include "Native/Job.h"
#include "Native/Shell.h"
#include "Trace.h"

#include <WbemIdl.h>
#pragma comment(lib, "wbemuuid.lib")

namespace Multivy::Native
{
    namespace
    {
        constexpr int CreateSuspended = 4;

        struct ComScope
        {
            HRESULT Result;
            ComScope() : Result(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {}
            ~ComScope()
            {
                if (SUCCEEDED(Result)) CoUninitialize();
            }
        };

        std::wstring Hex(HRESULT hr)
        {
            wchar_t text[16];
            swprintf_s(text, L"0x%08X", static_cast<unsigned>(hr));
            return text;
        }

        /// NtResumeProcess: resumes every thread of a process started
        /// suspended by someone else, whose thread handle Multivy never got.
        bool Resume(HANDLE process)
        {
            using NtResumeProcess = LONG(NTAPI*)(HANDLE);
            static auto resume = reinterpret_cast<NtResumeProcess>(
                GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtResumeProcess"));
            return resume && resume(process) >= 0;
        }

        /// A BSTR for the length of a call.
        class Bstr
        {
        public:
            explicit Bstr(wchar_t const* text) : m_value(SysAllocString(text)) {}
            ~Bstr() { SysFreeString(m_value); }
            Bstr(Bstr const&) = delete;
            Bstr& operator=(Bstr const&) = delete;
            operator BSTR() const { return m_value; }

        private:
            BSTR m_value;
        };

        Launched Fail(std::wstring error)
        {
            Launched result;
            result.Error = std::move(error);
            return result;
        }
    }

    namespace
    {
        /// The environment Multivy's own, without what leaks in when it was
        /// started from VS Code (ELECTRON_*, VSCODE_*): a block for
        /// CreateProcess.
        std::vector<wchar_t> CleanEnvironment()
        {
            std::vector<wchar_t> block;
            auto strings = GetEnvironmentStringsW();
            for (auto p = strings; *p; p += wcslen(p) + 1)
            {
                if (_wcsnicmp(p, L"ELECTRON_", 9) == 0 || _wcsnicmp(p, L"VSCODE_", 7) == 0) continue;
                block.insert(block.end(), p, p + wcslen(p) + 1);
            }
            FreeEnvironmentStringsW(strings);
            block.push_back(0);
            return block;
        }

        /// On a desktop other than the user's - the test harness's hidden one
        /// - WMI is no use: it starts every process on the user's desktop,
        /// whatever Win32_ProcessStartup.WinstationDesktop says. There Multivy
        /// isn't a Store package either, so CreateProcess does: on Multivy's
        /// own desktop, suspended, into the job, resumed - the same steps.
        Launched LaunchHere(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const* job,
                            std::wstring const& desktop)
        {
            std::wstring where = L"WinSta0\\" + desktop;
            STARTUPINFOW startup{ sizeof(startup) };
            startup.lpDesktop = where.data();
            PROCESS_INFORMATION process{};
            std::wstring command = commandLine;
            auto environment = CleanEnvironment();
            // Not in a job Multivy itself may be in (started from a terminal
            // or a tool that keeps its children in one): a process in a job
            // can't join the instance's, which already has processes. Where
            // that job doesn't allow breaking away, started in it all the same.
            DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT;
            BOOL inJob = FALSE;
            IsProcessInJob(GetCurrentProcess(), nullptr, &inJob);
            bool started = inJob && CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE,
                                                   flags | CREATE_BREAKAWAY_FROM_JOB, environment.data(),
                                                   workingDirectory.empty() ? nullptr : workingDirectory.c_str(),
                                                   &startup, &process);
            if (!started && !CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, flags, environment.data(),
                                            workingDirectory.empty() ? nullptr : workingDirectory.c_str(), &startup,
                                            &process))
                return Fail(L"Windows could not start it (" + std::to_wstring(GetLastError()) + L")");

            if (job && !job->Assign(process.hProcess))
            {
                auto error = GetLastError();
                TerminateProcess(process.hProcess, 1);
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
                if (error == ERROR_ACCESS_DENIED && inJob)
                    return Fail(L"Multivy runs inside another program's job, which keeps what it starts out of the "
                                L"instance. Start Multivy from the Start menu");
                return Fail(L"could not put it in the instance (" + std::to_wstring(error) + L")");
            }
            ResumeThread(process.hThread);
            CloseHandle(process.hThread);
            Launched result;
            result.Ok = true;
            result.ProcessId = process.dwProcessId;
            result.Process = process.hProcess;
            return result;
        }
    }

    Launched LaunchOnDesktop(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const& job,
                             std::wstring const& desktop)
    {
        return LaunchHere(commandLine, workingDirectory, &job, desktop);
    }

    Launched Launch(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const* job)
    {
        if (auto desktop = Shell::DesktopName(); !desktop.empty() && _wcsicmp(desktop.c_str(), L"Default") != 0)
            return LaunchHere(commandLine, workingDirectory, job, desktop);

        ComScope com;
        if (FAILED(com.Result) && com.Result != RPC_E_CHANGED_MODE) return Fail(L"COM: " + Hex(com.Result));

        winrt::com_ptr<IWbemLocator> locator;
        HRESULT hr = CoCreateInstance(CLSID_WbemLocator, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(locator.put()));
        if (FAILED(hr)) return Fail(L"WMI locator: " + Hex(hr));

        winrt::com_ptr<IWbemServices> services;
        hr = locator->ConnectServer(Bstr(L"ROOT\\CIMV2"), nullptr, nullptr, nullptr, 0, nullptr, nullptr,
                                    services.put());
        if (FAILED(hr)) return Fail(L"WMI connect: " + Hex(hr));
        CoSetProxyBlanket(services.get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr, RPC_C_AUTHN_LEVEL_CALL,
                          RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);

        // Win32_ProcessStartup, for CREATE_SUSPENDED.
        winrt::com_ptr<IWbemClassObject> startupClass, startup;
        hr = services->GetObject(Bstr(L"Win32_ProcessStartup"), 0, nullptr, startupClass.put(), nullptr);
        if (SUCCEEDED(hr)) hr = startupClass->SpawnInstance(0, startup.put());
        if (FAILED(hr)) return Fail(L"WMI startup: " + Hex(hr));
        VARIANT flags{};
        flags.vt = VT_I4;
        flags.lVal = CreateSuspended;
        startup->Put(L"CreateFlags", 0, &flags, 0);


        winrt::com_ptr<IWbemClassObject> processClass, signature, input;
        hr = services->GetObject(Bstr(L"Win32_Process"), 0, nullptr, processClass.put(), nullptr);
        if (SUCCEEDED(hr)) hr = processClass->GetMethod(L"Create", 0, signature.put(), nullptr);
        if (SUCCEEDED(hr)) hr = signature->SpawnInstance(0, input.put());
        if (FAILED(hr)) return Fail(L"WMI Win32_Process: " + Hex(hr));

        VARIANT command{};
        command.vt = VT_BSTR;
        command.bstrVal = SysAllocString(commandLine.c_str());
        input->Put(L"CommandLine", 0, &command, 0);
        VariantClear(&command);
        if (!workingDirectory.empty())
        {
            VARIANT folder{};
            folder.vt = VT_BSTR;
            folder.bstrVal = SysAllocString(workingDirectory.c_str());
            input->Put(L"CurrentDirectory", 0, &folder, 0);
            VariantClear(&folder);
        }
        VARIANT startupValue{};
        startupValue.vt = VT_UNKNOWN;
        startupValue.punkVal = startup.get();
        input->Put(L"ProcessStartupInformation", 0, &startupValue, 0);

        winrt::com_ptr<IWbemClassObject> output;
        hr = services->ExecMethod(Bstr(L"Win32_Process"), Bstr(L"Create"), 0, nullptr,
                                  input.get(), output.put(), nullptr);
        if (FAILED(hr)) return Fail(L"WMI Create: " + Hex(hr));

        VARIANT returned{}, pid{};
        output->Get(L"ReturnValue", 0, &returned, nullptr, nullptr);
        output->Get(L"ProcessId", 0, &pid, nullptr, nullptr);
        if (returned.vt != VT_I4 || returned.lVal != 0)
        {
            // 2 access denied, 3 insufficient privilege, 9 path not found,
            // 21 invalid parameter.
            return Fail(L"Windows could not start it (WMI " +
                        std::to_wstring(returned.vt == VT_I4 ? returned.lVal : -1) + L")");
        }

        Launched result;
        result.ProcessId = static_cast<DWORD>(pid.lVal);

        HANDLE process = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_DUP_HANDLE |
                                         PROCESS_SUSPEND_RESUME | PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE,
                                     FALSE, result.ProcessId);
        if (!process) return Fail(L"could not open the new process (" + std::to_wstring(GetLastError()) + L")");

        bool inJob = !job || job->Assign(process);
        if (!inJob)
        {
            // Not in the instance, it would be out of Multivy's reach: it
            // never gets to run.
            auto error = GetLastError();
            TerminateProcess(process, 1);
            CloseHandle(process);
            return Fail(L"could not put it in the instance (" + std::to_wstring(error) + L")");
        }

        result.Ok = Resume(process);
        if (!result.Ok)
        {
            result.Error = L"could not resume it";
            CloseHandle(process);
        }
        else
        {
            result.Process = process;
        }
        return result;
    }
}
