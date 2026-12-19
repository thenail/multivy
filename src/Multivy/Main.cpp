#include "pch.h"
#include "App.xaml.h"
#include "CommandLine.h"
#include "FolderView.h"
#include "Instances/Instance.h"
#include "Paths.h"
#include "Mcp/McpProcess.h"
#include "Host.h"
#include "Link.h"
#include "Native/Packaged.h"
#include "Probes.h"
#include "Trace.h"

#include <DispatcherQueue.h>
#pragma comment(lib, "CoreMessaging.lib")

namespace
{
    /// The main window, the instance windows and the tray flyout. What XAML
    /// would generate as the entry point, written out, as in Kabelpost.
    int RunUi()
    {
        // An exception nothing caught goes in the log before the process
        // ends - what failed, not just that it did.
        std::set_terminate([]
        {
            std::wstring what = L"unknown";
            try
            {
                if (auto current = std::current_exception()) std::rethrow_exception(current);
            }
            catch (winrt::hresult_error const& e)
            {
                wchar_t code[16];
                swprintf_s(code, L"0x%08X", static_cast<unsigned>(e.code()));
                what = std::wstring(code) + L" " + std::wstring(e.message());
            }
            catch (std::exception const& e)
            {
                what = winrt::to_hstring(e.what()).c_str();
            }
            catch (...)
            {
            }
            Multivy::Trace::Log(L"ui: ended by an exception nothing caught: " + what);
            std::abort();
        });
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        winrt::Microsoft::UI::Xaml::Application::Start([](auto&&)
        {
            winrt::make<winrt::Multivy::implementation::App>();
        });
        return 0;
    }

    void PumpMessages()
    {
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    /// A second launch - Start clicked while Multivy is already in the tray -
    /// asks the running host to show the main window, then exits. The launch
    /// is what the user did, so it may hand the foreground on.
    void ForwardToRunningHost()
    {
        HWND host = FindWindowExW(HWND_MESSAGE, nullptr, Multivy::Link::HostClass, nullptr);
        if (!host) return;

        DWORD hostProcess = 0;
        GetWindowThreadProcessId(host, &hostProcess);
        AllowSetForegroundWindow(hostProcess);

        Multivy::Link::Endpoint sender(L"Multivy.Launcher", nullptr);
        // --open=<id>: an instance's Start menu shortcut or taskbar pin.
        if (auto id = Multivy::CommandLine::Value(L"--open"))
        {
            auto message = Multivy::Link::Make(Multivy::Link::Type::OpenInstance);
            message.Set(L"id", *id);
            sender.Send(host, message);
        }
        else
            sender.Send(host, Multivy::Link::Make(Multivy::Link::Type::OpenMain));
    }

    /// The tray process: a Win32 message loop and the dispatcher queue
    /// Windows itself provides - not WinUI's, which would load WinUI.
    int RunHost()
    {
        winrt::init_apartment(winrt::apartment_type::single_threaded);

        // One host per session. Before the trace is touched, so the running
        // host keeps its log. The handle stays open for the life of the
        // process.
        // A test run's host (Realm) has a lock of its own.
        auto realm = Multivy::Native::Shell::Realm();
        CreateMutexW(nullptr, FALSE, (L"Local\\Multivy.Host" + (realm.empty() ? L"" : L"." + realm)).c_str());
        if (GetLastError() == ERROR_ALREADY_EXISTS)
        {
            if (!Multivy::Native::Shell::StartedAtSignIn() || Multivy::CommandLine::Has(L"--open"))
                ForwardToRunningHost();
            return 0;
        }

        DispatcherQueueOptions options{ sizeof(options), DQTYPE_THREAD_CURRENT, DQTAT_COM_NONE };
        winrt::Windows::System::DispatcherQueueController controller{ nullptr };
        winrt::check_hresult(CreateDispatcherQueueController(
            options, reinterpret_cast<ABI::Windows::System::IDispatcherQueueController**>(winrt::put_abi(controller))));

        Multivy::Trace::Clear();
        Multivy::Trace::Log(std::wstring(L"startup: ") + GetCommandLineW());

        {
            Multivy::Host host(controller.DispatcherQueue());
            PumpMessages();
        }

        // Anything still queued runs down before the thread goes.
        DWORD thread = GetCurrentThreadId();
        controller.ShutdownQueueAsync().Completed([thread](auto&&, auto&&) { PostThreadMessageW(thread, WM_QUIT, 0, 0); });
        PumpMessages();
        return 0;
    }
}

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    // A test run (MULTIVY_DATA): its instances' Unity bridges on ports of
    // their own, away from the user's.
    if (!Multivy::Core::Paths::DataOverride().empty()) Multivy::Core::Instances::Instance::PortBase = 48810;

    // --ui: the windows, started by the host when they are asked for. See
    // Link.h for why they are a process of their own.
    if (Multivy::CommandLine::Has(L"--ui"))
        return RunUi();

    // --mcp, or the multivy-mcp alias: an MCP client's server, on its stdin
    // and stdout (Mcp/McpProcess.h). Beside a running host.
    {
        int count = 0;
        auto argv = CommandLineToArgvW(GetCommandLineW(), &count);
        std::wstring first = argv && count > 0 ? argv[0] : L"";
        LocalFree(argv);
        auto name = first.substr(first.find_last_of(L"\\/") + 1);
        if (Multivy::CommandLine::Has(L"--mcp") || _wcsnicmp(name.c_str(), L"multivy-mcp", 11) == 0)
            return Multivy::McpProcess::Run();
    }

    // --folder=<path>: an instance's folder view, started in its job by the
    // host (FolderView.h). Plain Win32: no WinUI, no host.
    if (auto folder = Multivy::CommandLine::Value(L"--folder"))
        return Multivy::FolderView::Run(*folder);

    // --adopt=<instance> [--desktop=<name>] -p <pid> -tid <thread>: Windows
    // starting a packaged app for an instance (Native/Packaged.h).
    if (auto instance = Multivy::CommandLine::Value(L"--adopt"))
        return Multivy::Native::Packaged::Adopt(*instance, Multivy::CommandLine::Value(L"--desktop").value_or(L""));

    // Checks of what Multivy depends on (DESIGN.md section 19), each a
    // report in probe.txt. Before the host's single-instance check, so they
    // run beside one.
    if (Multivy::CommandLine::Has(L"--probe-package"))
        return Multivy::Probes::RunPackageProbe();
    if (auto command = Multivy::CommandLine::Value(L"--probe-run"))
        return Multivy::Probes::RunCommandProbe(*command);
    if (auto label = Multivy::CommandLine::Value(L"--probe-identity"))
        return Multivy::Probes::RunIdentityProbe(*label);
    if (auto app = Multivy::CommandLine::Value(L"--probe-activate"))
        return Multivy::Probes::RunActivateProbe(*app);

    return RunHost();
}
