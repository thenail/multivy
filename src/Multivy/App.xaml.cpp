#include "pch.h"
#include "App.xaml.h"
#include "CommandLine.h"
#include "Trace.h"

using namespace winrt;
using namespace Microsoft::UI::Xaml;
namespace Link = ::Multivy::Link;
using ::Multivy::Core::Json::Value;

namespace
{
    HWND HwndIn(Link::Message const& message)
    {
        auto value = message.Find(L"hwnd");
        return value ? reinterpret_cast<HWND>(static_cast<uintptr_t>(value->AsNumber().value_or(0))) : nullptr;
    }
}

namespace winrt::Multivy::implementation
{
    App::App()
    {
        // --theme=light|dark: look at a theme without switching the desktop.
        // Must be set before any resources load.
        if (auto theme = ::Multivy::CommandLine::Value(L"--theme"))
        {
            if (_wcsicmp(theme->c_str(), L"dark") == 0) RequestedTheme(ApplicationTheme::Dark);
            if (_wcsicmp(theme->c_str(), L"light") == 0) RequestedTheme(ApplicationTheme::Light);
        }

        // What brought the window down goes in the log, debugger or not.
        UnhandledException([](IInspectable const&, UnhandledExceptionEventArgs const& e)
        {
            wchar_t code[16];
            swprintf_s(code, L"0x%08X", static_cast<unsigned>(e.Exception()));
            ::Multivy::Trace::Log(std::wstring(L"ui: unhandled ") + code + L" " + std::wstring(e.Message()));
#if defined _DEBUG
            if (IsDebuggerPresent()) __debugbreak();
#endif
        });
    }

    void App::OnLaunched([[maybe_unused]] LaunchActivatedEventArgs const& e)
    {
        using ::Multivy::CommandLine::Has;

        // The windows close and open over this process's short life; only
        // ExitIfIdle and Close end it.
        DispatcherShutdownMode(DispatcherShutdownMode::OnExplicitShutdown);

        ::Multivy::Trace::Log(std::wstring(L"ui: startup: ") + GetCommandLineW());

        ::Multivy::Services::Set(&m_services);
        SetupServices();

        m_action = Has(L"--settings") ? Action::Settings : Has(L"--main") ? Action::Main : Action::Flyout;
        if (auto open = ::Multivy::CommandLine::Value(L"--open"))
        {
            m_action = Action::Open;
            m_openId = *open;
        }
        m_link = std::make_unique<Link::Endpoint>(Link::UiClass, [this](Link::Message const& m) { OnMessage(m); });

        // The host passes its window; one started by hand looks for it.
        if (auto host = ::Multivy::CommandLine::Value(L"--host"))
            m_host = reinterpret_cast<HWND>(static_cast<UINT_PTR>(_wcstoui64(host->c_str(), nullptr, 10)));
        if (!m_host)
            m_host = FindWindowExW(HWND_MESSAGE, nullptr, Link::HostClass, nullptr);

        auto hello = Link::Make(Link::Type::Hello);
        hello.Set(L"hwnd", static_cast<double>(reinterpret_cast<UINT_PTR>(m_link->Hwnd())));
        if (!m_link->Send(m_host, hello))
        {
            ::Multivy::Trace::Log(L"ui: no host to talk to - exiting");
            Exit();
            return;
        }

        m_helloTimeout = Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().CreateTimer();
        m_helloTimeout.Interval(std::chrono::seconds(5));
        m_helloTimeout.IsRepeating(false);
        m_helloTimeout.Tick([this](auto&&, auto&&)
        {
            if (m_started) return;
            ::Multivy::Trace::Log(L"ui: the host never answered - exiting");
            Exit();
        });
        m_helloTimeout.Start();
    }

    void App::SetupServices()
    {
        auto& s = m_services;
        s.OpenMain = [this] { OpenMain(false); };
        s.OpenSettings = [this] { OpenMain(true); };
        s.OpenNewInstance = [this]
        {
            OpenMain(false);
            m_main->ShowNewInstance();
        };
        // From the flyout, an instance opens in a window of its own
        // (DESIGN.md section 8).
        s.OpenInstance = [this](std::wstring const& id)
        {
            // Starting it first if it was stopped (DESIGN.md section 8).
            if (auto view = m_services.Find(id); view && !view->Running && !view->Launching && !view->Instance.Reopen.empty())
                m_services.Start(id);
            OpenOwnWindow(id);
        };
        s.OpenOwnWindow = [this](std::wstring const& id) { OpenOwnWindow(id); };
        s.BringBack = [this](std::wstring const& id) { BringBack(id); };
        s.InOwnWindow = [this](std::wstring const& id) { return m_own.contains(id); };
        s.Quit = [this] { Send(Link::Make(Link::Type::Quit)); };

        s.Create = [this](std::wstring const& name, std::wstring const& folder, ::Multivy::Services::Answered answered)
        {
            auto m = Link::Make(Link::Type::CreateInstance);
            m.Set(L"name", name);
            m.Set(L"folder", folder);
            Ask(std::move(m), std::move(answered));
        };
        s.Rename = [this](std::wstring const& id, std::wstring const& name, ::Multivy::Services::Answered answered)
        {
            auto m = Link::Make(Link::Type::RenameInstance);
            m.Set(L"id", id);
            m.Set(L"name", name);
            Ask(std::move(m), std::move(answered));
        };
        s.Delete = [this](std::wstring const& id, ::Multivy::Services::Answered answered)
        {
            auto m = Link::Make(Link::Type::DeleteInstance);
            m.Set(L"id", id);
            Ask(std::move(m), std::move(answered));
        };
        s.Stop = [this](std::wstring const& id, bool saveScenes)
        {
            auto m = Link::Make(Link::Type::StopInstance);
            m.Set(L"id", id);
            if (saveScenes) m.Set(L"saveScenes", true);
            Send(m);
        };
        s.Pause = [this](std::wstring const& id)
        {
            auto m = Link::Make(Link::Type::PauseInstance);
            m.Set(L"id", id);
            Send(m);
        };
        s.TakeOver = [this](std::wstring const& id)
        {
            auto m = Link::Make(Link::Type::TakeOver);
            m.Set(L"id", id);
            Send(m);
        };
        s.StopTests = [this](std::wstring const& id, std::wstring const& run)
        {
            auto m = Link::Make(Link::Type::StopTests);
            m.Set(L"id", id);
            if (!run.empty()) m.Set(L"run", run);
            Send(m);
        };
        s.SetMcpPermissions = [this](Value const& permissions)
        {
            auto m = Link::Make(Link::Type::SetMcp);
            m.Set(L"mcp", permissions);
            Send(m);
        };
        s.SetRestartAfterReboot = [this](std::wstring const& id, bool on)
        {
            auto m = Link::Make(Link::Type::RestartAfterReboot);
            m.Set(L"id", id);
            m.Set(L"on", on);
            Send(m);
        };
        s.Resume = [this](std::wstring const& id)
        {
            auto m = Link::Make(Link::Type::ResumeInstance);
            m.Set(L"id", id);
            Send(m);
        };
        s.ReportView = [this](std::wstring const& id, HWND window, int left, int top, int right, int bottom, bool visible)
        {
            auto m = Link::Make(Link::Type::View);
            m.Set(L"id", id);
            m.Set(L"hwnd", static_cast<double>(reinterpret_cast<uintptr_t>(window)));
            m.Set(L"left", left);
            m.Set(L"top", top);
            m.Set(L"right", right);
            m.Set(L"bottom", bottom);
            m.Set(L"visible", visible);
            Send(m);
        };
        auto windowMessage = [](wchar_t const* type, HWND hwnd)
        {
            auto m = Link::Make(type);
            m.Set(L"hwnd", static_cast<double>(reinterpret_cast<uintptr_t>(hwnd)));
            return m;
        };
        s.ActivateWindow = [this, windowMessage](std::wstring const& id, HWND hwnd)
        {
            auto m = windowMessage(Link::Type::ActivateWindow, hwnd);
            m.Set(L"id", id);
            // The click is the user's: the host may bring the window forward.
            DWORD host = 0;
            GetWindowThreadProcessId(m_host, &host);
            AllowSetForegroundWindow(host);
            Send(m);
        };
        s.CloseWindow = [this, windowMessage](HWND hwnd) { Send(windowMessage(Link::Type::CloseWindow, hwnd)); };
        s.FillWindow = [this, windowMessage](HWND hwnd) { Send(windowMessage(Link::Type::FillWindow, hwnd)); };
        s.BorrowWindow = [this, windowMessage](std::wstring const& id, HWND hwnd)
        {
            auto m = windowMessage(Link::Type::BorrowWindow, hwnd);
            m.Set(L"id", id);
            Send(m);
        };
        s.ReturnWindow = [this, windowMessage](HWND hwnd) { Send(windowMessage(Link::Type::ReturnWindow, hwnd)); };
        s.Start = [this](std::wstring const& id)
        {
            auto m = Link::Make(Link::Type::StartInstance);
            m.Set(L"id", id);
            DWORD host = 0;
            GetWindowThreadProcessId(m_host, &host);
            AllowSetForegroundWindow(host);
            Send(m);
        };
        s.AddPin = [this](std::wstring const& id, std::wstring const& path, std::wstring const& app,
                          ::Multivy::Services::Answered answered)
        {
            auto m = Link::Make(Link::Type::AddPin);
            m.Set(L"id", id);
            if (!path.empty()) m.Set(L"path", path);
            if (!app.empty()) m.Set(L"app", app);
            Ask(std::move(m), std::move(answered));
        };
        s.RemovePin = [this](std::wstring const& id, size_t pin, ::Multivy::Services::Answered answered)
        {
            auto m = Link::Make(Link::Type::RemovePin);
            m.Set(L"id", id);
            m.Set(L"pin", static_cast<double>(pin));
            Ask(std::move(m), std::move(answered));
        };
        s.Launch = [this](std::wstring const& id, size_t pin, std::wstring const& target)
        {
            auto m = Link::Make(Link::Type::Launch);
            m.Set(L"id", id);
            m.Set(L"pin", static_cast<double>(pin));
            if (!target.empty()) m.Set(L"target", target);
            // The click is the user's: the app may take the foreground. The
            // host starts it, so the host gets to pass that on.
            DWORD host = 0;
            GetWindowThreadProcessId(m_host, &host);
            AllowSetForegroundWindow(host);
            Send(m);
        };
    }

    void App::Ask(Link::Message message, ::Multivy::Services::Answered answered)
    {
        auto request = std::to_wstring(m_nextRequest++);
        message.Set(L"request", request);
        m_waiting.emplace(request, std::move(answered));
        Send(message);
    }

    void App::Send(Link::Message const& message)
    {
        // Not waited for: the host may be busy a moment, the window not.
        m_link->Post(m_host, message);
    }

    void App::ReadInstances(Value const& list)
    {
        m_services.Instances.clear();
        for (auto const& item : list.Items())
        {
            ::Multivy::InstanceView view;
            view.Instance = ::Multivy::Core::Instances::Instance::FromJson(item);
            auto flag = [&](wchar_t const* name)
            {
                auto v = item.Find(name);
                return v && v->AsBool().value_or(false);
            };
            view.Running = flag(L"running");
            view.Stopping = flag(L"stopping");
            view.Launching = flag(L"launching");
            if (auto p = item.Find(L"processes")) view.Processes = p->AsInt().value_or(0);
            view.Attention = flag(L"attention");
            if (auto t = item.Find(L"testWindows")) view.TestWindows = t->AsInt().value_or(0);
            if (auto t = item.Find(L"testRuns")) view.TestRuns = t->AsInt().value_or(0);
            if (auto windows = item.Find(L"windows"))
                for (auto const& w : windows->Items())
                {
                    ::Multivy::InstanceWindow window;
                    if (auto h = w.Find(L"hwnd")) window.Hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(h->AsNumber().value_or(0)));
                    if (auto t = w.Find(L"title")) window.Title = t->AsString().value_or(L"");
                    if (auto e = w.Find(L"executable")) window.Executable = e->AsString().value_or(L"");
                    if (auto d = w.Find(L"dialog")) window.Dialog = d->AsBool().value_or(false);
                    if (auto m = w.Find(L"minimized")) window.Minimized = m->AsBool().value_or(false);
                    if (auto b = w.Find(L"borrowed")) window.Borrowed = b->AsBool().value_or(false);
                    view.Windows.push_back(std::move(window));
                }
            m_services.Instances.push_back(std::move(view));
        }
        m_services.InstancesChanged();
    }

    void App::OnMessage(Link::Message const& message)
    {
        auto type = Link::TypeOf(message);
        auto text = [&](wchar_t const* name)
        {
            auto v = message.Find(name);
            return v ? v->AsString().value_or(L"") : std::wstring();
        };

        if (type == Link::Type::State)
        {
            m_helloTimeout.Stop();
            m_services.Version = text(L"version");
            if (auto packaged = message.Find(L"packaged")) m_services.Packaged = packaged->AsBool().value_or(false);
            if (auto list = message.Find(L"instances")) ReadInstances(*list);
            if (m_started) return;
            m_started = true;

            m_flyout = make_self<FlyoutWindow>();
            // --pin keeps the flyout up when it loses focus, for inspection.
            m_flyout->Pin(::Multivy::CommandLine::Has(L"--pin"));
            m_flyout->Hidden = [this] { ExitIfIdle(); };
            switch (m_action)
            {
            case Action::Flyout: m_flyout->ShowFlyout(); break;
            case Action::Main: OpenMain(false); break;
            case Action::Settings: OpenMain(true); break;
            case Action::Open: OpenFromShortcut(m_openId); break;
            }
        }
        else if (type == Link::Type::Instances)
        {
            if (auto list = message.Find(L"instances")) ReadInstances(*list);
        }
        else if (type == Link::Type::Answer)
        {
            auto found = m_waiting.find(text(L"request"));
            if (found == m_waiting.end()) return;
            auto answered = std::move(found->second);
            m_waiting.erase(found);
            if (answered) answered(text(L"problem"), text(L"id"));
        }
        else if (type == Link::Type::LaunchFailed)
        {
            m_services.LaunchFailed(text(L"id"), text(L"app"), text(L"error"), HwndIn(message));
        }
        else if (type == Link::Type::TogglePanel)
        {
            if (m_flyout) m_flyout->Toggle();
        }
        else if (type == Link::Type::OpenMain)
        {
            if (m_started) OpenMain(false);
        }
        else if (type == Link::Type::OpenSettings)
        {
            if (m_started) OpenMain(true);
        }
        else if (type == Link::Type::OpenInstance)
        {
            if (m_started) OpenFromShortcut(text(L"id"));
        }
        else if (type == Link::Type::Quit)
        {
            ::Multivy::Trace::Log(L"ui: the host is quitting");
            Close();
        }
    }

    void App::OpenMain(bool settings)
    {
        if (m_flyout) m_flyout->HideFlyout();

        // Reuse the open window rather than stacking copies.
        if (!m_main)
        {
            m_main = make_self<MainWindow>();
            m_main->Closed([this](auto&&, auto&&)
            {
                m_main = nullptr;
                ExitIfIdle();
            });
        }

        if (settings) m_main->ShowSettings();
        m_main->RestoreAndActivate();
    }

    void App::OpenOwnWindow(std::wstring const& id)
    {
        if (!m_services.Find(id)) return;
        if (m_flyout) m_flyout->HideFlyout();
        auto found = m_own.find(id);
        if (found == m_own.end())
        {
            auto window = make_self<InstanceWindow>();
            window->BringBack = [this, id] { BringBack(id); };
            window->Closed([this, id](auto&&, auto&&)
            {
                m_own.erase(id);
                // The main window's page shows the view again, if it is there.
                m_services.InstancesChanged();
                ExitIfIdle();
            });
            found = m_own.emplace(id, window).first;
            // The main window's page lets go of the view first.
            m_services.InstancesChanged();
            window->ShowInstance(id);
        }
        found->second->RestoreAndActivate();
    }

    /// An instance's Start menu shortcut or taskbar pin: the instance in its
    /// own window, started if it was stopped. One deleted since: the main window.
    void App::OpenFromShortcut(std::wstring const& id)
    {
        if (m_services.Find(id))
            m_services.OpenInstance(id);
        else
            OpenMain(false);
    }

    void App::BringBack(std::wstring const& id)
    {
        if (auto found = m_own.find(id); found != m_own.end())
        {
            auto window = found->second;
            window->Close();
        }
        OpenMain(false);
        m_main->ShowInstance(hstring{ id });
    }

    void App::ExitIfIdle()
    {
        if (m_exiting || (m_flyout && m_flyout->IsOpen()) || m_main || !m_own.empty()) return;

        // Nothing left to show: the process goes, and WinUI with it. The
        // next click on the tray starts a fresh one.
        ::Multivy::Trace::Log(L"ui: nothing open - exiting");
        m_exiting = true;

        // Not from inside the window's own event.
        Microsoft::UI::Dispatching::DispatcherQueue::GetForCurrentThread().TryEnqueue([this]
        {
            if (m_flyout) m_flyout->Close();
            Exit();
        });
    }

    void App::Close()
    {
        if (m_exiting) return;

        m_exiting = true;
        if (auto main = m_main) main->Close();
        for (auto const& [id, window] : std::map(m_own)) window->Close();
        if (m_flyout) m_flyout->Close();
        Exit();
    }
}
