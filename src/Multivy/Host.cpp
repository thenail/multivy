#include "pch.h"
#include "Host.h"
#include "CommandLine.h"
#include "Native/Foreground.h"
#include "Native/Shell.h"
#include "Native/StartMenu.h"
#include "Native/Windows.h"
#include "Paths.h"
#include "Settings.h"
#include "Trace.h"

namespace Multivy
{
    namespace
    {
        /// Segoe Fluent Icons' Task View: overlapping windows.
        constexpr wchar_t TrayGlyph = L'';

        enum MenuCommand : UINT { MenuOpen = 1, MenuSettings, MenuQuit };

        /// See m_uiGoneAt.
        constexpr ULONGLONG ReopenGuardMs = 400;

        std::wstring StringOf(Link::Message const& message, wchar_t const* name)
        {
            auto value = message.Find(name);
            return value ? value->AsString().value_or(L"") : L"";
        }

        std::wstring Quote(std::wstring const& text)
        {
            return L"\"" + text + L"\"";
        }

        Host* g_host = nullptr;

        HWND HwndOf(Link::Message const& message)
        {
            auto value = message.Find(L"hwnd");
            return value ? reinterpret_cast<HWND>(static_cast<uintptr_t>(value->AsNumber().value_or(0))) : nullptr;
        }

        int IntOf(Link::Message const& message, wchar_t const* name)
        {
            auto value = message.Find(name);
            return value ? value->AsInt().value_or(0) : 0;
        }
    }

    Host::Host(winrt::Windows::System::DispatcherQueue const& dispatcher) : m_dispatcher(dispatcher)
    {
        m_link = std::make_unique<Link::Endpoint>(Link::HostClass, [this](Link::Message const& m) { OnMessage(m); });
        m_tray = std::make_unique<TrayIcon>(TrayGlyph, [this] { OnTrayClick(); }, [this] { OnTrayRightClick(); });

        g_host = this;
        m_instances = std::make_unique<Instances>(m_dispatcher);
        m_instances->Changed = [this] { SendInstances(); };
        m_instances->Launched = [this](std::wstring const& id)
        {
            // An app can take seconds to open its first window.
            m_guard.Expect(id, GetTickCount64() + 20000);
        };

        // The window keeper, and the events it and the focus guard live on
        // (DESIGN.md sections 9 and 10). Out of context: nothing is loaded
        // into other apps.
        m_keeper = std::make_unique<Keeper>(*m_instances);
        m_keeper->Watch = [this](DWORD pid) { WatchProcess(pid); };
        m_keeper->Changed = [this]
        {
            bool attention = m_keeper->AnyNeedsAttention();
            if (m_tray) m_tray->SetBadge(attention, attention ? L"Multivy - an instance is waiting for an answer" : L"Multivy");
            SendInstances();
        };
        m_instances->WindowsOf = [this](std::wstring const& id) { return m_keeper->WindowsJson(id); };
        m_instances->PausedChanged = [this](std::wstring const& id, bool paused) { m_keeper->SetPaused(id, paused); };

        // Told of Windows shutting down before the instances' apps are: their
        // windows must be the user's to see by then (DESIGN.md section 7).
        SetProcessShutdownParameters(0x3FF, 0);
        WNDCLASSEXW session{ sizeof(session) };
        session.lpfnWndProc = &Host::SessionProc;
        session.hInstance = GetModuleHandleW(nullptr);
        session.lpszClassName = L"Multivy.Session";
        RegisterClassExW(&session);
        m_session = CreateWindowExW(WS_EX_TOOLWINDOW, session.lpszClassName, L"Multivy", WS_POPUP, 0, 0, 0, 0, nullptr,
                                    nullptr, session.hInstance, nullptr);

        // Instances that were running when Windows shut down, and should
        // start again: once sign-in has settled.
        m_restartSoon = m_dispatcher.CreateTimer();
        m_restartSoon.Interval(std::chrono::seconds(5));
        m_restartSoon.IsRepeating(false);
        m_restartSoon.Tick([this](auto&&, auto&&)
        {
            m_restartSoon.Stop();
            m_instances->RestartAfterReboot();
        });
        m_restartSoon.Start();
        m_instances->PlacesOf = [this](std::wstring const& id) { return m_keeper->Places(id); };
        // Paused before this host started: their windows stay hidden.
        for (auto const& instance : m_instances->List().Items)
            if (instance.Paused) m_keeper->SetPaused(instance.Id, true);
        m_instances->NeedsAttention = [this](std::wstring const& id) { return m_keeper->NeedsAttention(id); };
        for (auto [first, last] : { std::pair<DWORD, DWORD>{ EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND },
                                    { EVENT_SYSTEM_MOVESIZESTART, EVENT_SYSTEM_MOVESIZEEND },
                                    { EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZESTART },
                                    { EVENT_OBJECT_DESTROY, EVENT_OBJECT_HIDE },
                                    { EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED },
                                    { EVENT_OBJECT_NAMECHANGE, EVENT_OBJECT_NAMECHANGE } })
            m_hooks.push_back(SetWinEventHook(first, last, nullptr, &Host::WinEventProc, 0, 0,
                                              WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS));
        m_input = std::make_unique<Native::InputWatch>();
        m_cursors = std::make_unique<AgentCursors>();
        Native::Foreground::Prepare();

        m_sendSoon = m_dispatcher.CreateTimer();
        m_sendSoon.Interval(std::chrono::milliseconds(150));
        m_sendSoon.IsRepeating(false);
        m_sendSoon.Tick([this](auto&&, auto&&)
        {
            m_sendSoon.Stop();
            m_sendPending = false;
            SendInstancesNow();
        });
        m_instances->LaunchFailed = [this](std::wstring const& id, std::wstring const& app, std::wstring const& error)
        {
            auto m = Link::Make(Link::Type::LaunchFailed);
            m.Set(L"id", id);
            m.Set(L"app", app);
            m.Set(L"error", error);
            Send(m);
        };
        m_instances->Escaped = [this](std::wstring const& id, std::wstring const& app, std::wstring const& why, HWND window)
        {
            auto m = Link::Make(Link::Type::LaunchFailed);
            m.Set(L"id", id);
            m.Set(L"app", app);
            m.Set(L"error", why);
            if (window) m.Set(L"hwnd", static_cast<double>(reinterpret_cast<uintptr_t>(window)));
            Send(m);
        };

        // Whether an instance's apps are still running is read from its job;
        // nothing announces that the last one has closed.
        m_refresh = m_dispatcher.CreateTimer();
        m_refresh.Interval(std::chrono::seconds(1));
        m_refresh.Tick([this](auto&&, auto&&)
        {
            m_instances->Refresh();
            // Windows brought in from outside go back when their instance
            // stops - not while one runs nothing of its own: a window can be
            // dragged into an empty instance.
            for (auto const& instance : m_instances->List().Items)
            {
                bool running = m_instances->IsRunning(instance.Id);
                if (!running && m_running.contains(instance.Id)) m_keeper->GiveBackAll(instance.Id);
                if (running) m_running.insert(instance.Id);
                else m_running.erase(instance.Id);
            }
        });
        m_refresh.Start();

        // Nothing announces a window being raised over another, so the
        // stacking of the views is looked at twice a second too.
        m_stacking = m_dispatcher.CreateTimer();
        m_stacking.Interval(std::chrono::milliseconds(500));
        m_stacking.Tick([this](auto&&, auto&&)
        {
            m_keeper->KeepStacked();
            NoteClick();
        });
        m_stacking.Start();

        // Take over's watchdog (DESIGN.md section 12): the screen comes back
        // whatever happens on the test desktop.
        m_takeOver = std::make_unique<TakeOver>();
        m_takeOverWatch = m_dispatcher.CreateTimer();
        m_takeOverWatch.Interval(std::chrono::seconds(1));
        m_takeOverWatch.Tick([this](auto&&, auto&&)
        {
            m_takeOver->Check(m_instances->IsRunning(m_takeOver->Instance()));
            if (!m_takeOver->Active()) m_takeOverWatch.Stop();
        });

        // Started by the user, the main window; at sign-in, only the tray.
        // --show opens the flyout, as a click on the icon does (and --pin keeps
        // it open, for a look at it).
        if (auto id = CommandLine::Value(L"--open"))
            Open((L"--open=" + *id).c_str());
        else if (CommandLine::Has(L"--settings"))
            Open(L"--settings");
        else if (CommandLine::Has(L"--show"))
            Open(L"--show");
        else if (!Native::Shell::StartedAtSignIn())
            Open(L"--main");
    }

    Host::~Host()
    {
        // Never left on a test desktop.
        m_takeOver.reset();
        if (m_session) DestroyWindow(m_session);
        for (auto hook : m_hooks) UnhookWinEvent(hook);
        for (auto const& [pid, hook] : m_watched) UnhookWinEvent(hook);
        Native::Foreground::Release();
        g_host = nullptr;
        if (m_uiWait) UnregisterWaitEx(m_uiWait, INVALID_HANDLE_VALUE);
        if (m_uiProcess) CloseHandle(m_uiProcess);
    }

    // ------------------------------------------------------------ tray

    void Host::OnTrayClick()
    {
        switch (m_uiState)
        {
        case UiState::Connected:
            // The click on our own tray icon grants the right to take the
            // foreground; it is ours, and the flyout is in another process.
            AllowSetForegroundWindow(m_uiProcessId);
            Send(Link::Make(Link::Type::TogglePanel));
            break;
        case UiState::Starting:
            // Already on its way.
            break;
        case UiState::None:
            if (GetTickCount64() - m_uiGoneAt < ReopenGuardMs)
            {
                Trace::Log(L"tray: click just closed the flyout - not reopening");
                break;
            }
            LaunchUi(L"--show");
            break;
        }
    }

    void Host::OnTrayRightClick()
    {
        HMENU menu = CreatePopupMenu();
        AppendMenuW(menu, MF_STRING, MenuOpen, L"Open Multivy");
        AppendMenuW(menu, MF_STRING, MenuSettings, L"Settings");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, MenuQuit, L"Quit");
        SetMenuDefaultItem(menu, MenuOpen, FALSE);

        // The menu belongs to the icon's window, which must be foreground for
        // the menu to close when the user clicks elsewhere.
        POINT at{};
        GetCursorPos(&at);
        HWND owner = m_tray->Hwnd();
        SetForegroundWindow(owner);
        UINT flags = TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON |
                     (GetSystemMetrics(SM_MENUDROPALIGNMENT) ? TPM_RIGHTALIGN : TPM_LEFTALIGN);
        UINT command = TrackPopupMenuEx(menu, flags, at.x, at.y, owner, nullptr);
        PostMessageW(owner, WM_NULL, 0, 0);
        DestroyMenu(menu);

        switch (command)
        {
        case MenuOpen: Open(L"--main"); break;
        case MenuSettings: Open(L"--settings"); break;
        case MenuQuit: Quit(); break;
        }
    }

    // ------------------------------------------------------------ the UI process

    void Host::Open(wchar_t const* action)
    {
        switch (m_uiState)
        {
        case UiState::Connected:
            // The click that asked for it is ours to pass on.
            AllowSetForegroundWindow(m_uiProcessId);
            if (std::wstring_view(action).starts_with(L"--open="))
            {
                auto open = Link::Make(Link::Type::OpenInstance);
                open.Set(L"id", std::wstring(action + 7));
                Send(open);
                break;
            }
            Send(Link::Make(std::wstring(action) == L"--show"       ? Link::Type::TogglePanel
                            : std::wstring(action) == L"--settings" ? Link::Type::OpenSettings
                                                                    : Link::Type::OpenMain));
            break;
        case UiState::Starting:
            m_pendingAction = action;
            break;
        case UiState::None:
            LaunchUi(action);
            break;
        }
    }

    void Host::LaunchUi(wchar_t const* action)
    {
        auto exe = Native::Shell::ExecutablePath();
        std::wstring command = Quote(exe) + L" --ui " + action;

        wchar_t hwnd[32];
        swprintf_s(hwnd, L" --host=%llu", static_cast<unsigned long long>(reinterpret_cast<UINT_PTR>(m_link->Hwnd())));
        command += hwnd;
        if (auto theme = CommandLine::Value(L"--theme")) command += L" --theme=" + *theme;
        if (CommandLine::Has(L"--pin")) command += L" --pin";

        Trace::Log(L"ui: starting (" + std::wstring(action) + L")");

        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                            &process))
        {
            Trace::Log(L"ui: could not start (" + std::to_wstring(GetLastError()) + L")");
            return;
        }

        CloseHandle(process.hThread);
        AllowSetForegroundWindow(process.dwProcessId);

        if (m_uiProcess) CloseHandle(m_uiProcess);
        m_uiProcess = process.hProcess;
        m_uiProcessId = process.dwProcessId;
        m_uiState = UiState::Starting;
        m_pendingAction.clear();

        // Its exit, however it comes - a quit, a close, a crash - arrives on
        // the thread pool and is handed back to this thread.
        RegisterWaitForSingleObject(&m_uiWait, m_uiProcess, [](void* context, BOOLEAN)
        {
            auto self = static_cast<Host*>(context);
            self->m_dispatcher.TryEnqueue([self] { self->OnUiGone(); });
        }, this, INFINITE, WT_EXECUTEONLYONCE);
    }

    void Host::OnUiConnected(HWND hwnd)
    {
        DWORD processId = 0;
        GetWindowThreadProcessId(hwnd, &processId);

        // Only the UI this host started.
        if (processId != m_uiProcessId)
        {
            Trace::Log(L"ui: ignoring a UI this host did not start");
            return;
        }

        m_uiHwnd = hwnd;
        m_uiState = UiState::Connected;
        WatchProcess(m_uiProcessId);
        Trace::Log(L"ui: connected");

        Send(MakeState());
        if (!m_pendingAction.empty())
        {
            auto action = std::exchange(m_pendingAction, {});
            Open(action.c_str());
        }
    }

    void Host::OnUiGone()
    {
        if (m_uiWait)
        {
            UnregisterWaitEx(m_uiWait, nullptr);
            m_uiWait = nullptr;
        }
        if (m_uiProcess)
        {
            CloseHandle(m_uiProcess);
            m_uiProcess = nullptr;
        }

        UnwatchProcess(m_uiProcessId);
        m_uiProcessId = 0;
        m_uiHwnd = nullptr;
        // Its windows went with it, and every view: the instances are hidden.
        m_keeper->ClearViews();
        m_uiState = UiState::None;
        m_uiGoneAt = GetTickCount64();
        Trace::Log(L"ui: gone");

        // Asked for while the UI was on its way out.
        if (!m_pendingAction.empty())
            LaunchUi(std::exchange(m_pendingAction, {}).c_str());
    }

    // ------------------------------------------------------------ messages

    void Host::OnMessage(Link::Message const& message)
    {
        auto type = Link::TypeOf(message);

        if (type == Link::Type::Hello)
        {
            auto hwnd = message.Find(L"hwnd");
            if (auto number = hwnd ? hwnd->AsNumber() : std::nullopt)
                OnUiConnected(reinterpret_cast<HWND>(static_cast<UINT_PTR>(*number)));
        }
        else if (type == Link::Type::OpenMain)
        {
            Open(L"--main");
        }
        else if (type == Link::Type::OpenInstance)
        {
            Open((L"--open=" + StringOf(message, L"id")).c_str());
        }
        else if (type == Link::Type::CreateInstance)
        {
            std::wstring id;
            auto problem = m_instances->Create(StringOf(message, L"name"), StringOf(message, L"folder"), id);
            Answer(message, problem, id);
        }
        else if (type == Link::Type::RenameInstance)
        {
            auto id = StringOf(message, L"id");
            auto problem = m_instances->Rename(id, StringOf(message, L"name"));
            if (!problem) Native::StartMenu::Rename(id, StringOf(message, L"name"));
            Answer(message, problem);
        }
        else if (type == Link::Type::DeleteInstance)
        {
            auto id = StringOf(message, L"id");
            auto problem = m_instances->Delete(id);
            if (!problem) Native::StartMenu::Remove(id);
            Answer(message, problem);
        }
        else if (type == Link::Type::StopInstance)
        {
            auto save = message.Find(L"saveScenes");
            m_cursors->HideInstance(StringOf(message, L"id"));
            m_instances->Stop(StringOf(message, L"id"), save && save->AsBool().value_or(false));
        }
        else if (type == Link::Type::PauseInstance)
        {
            m_cursors->HideInstance(StringOf(message, L"id"));
            m_instances->Pause(StringOf(message, L"id"));
        }
        else if (type == Link::Type::Cursor)
        {
            // From an instance's MCP server. Only drawn over a window of that
            // instance: anything can send the host a message.
            auto id = StringOf(message, L"id");
            AgentCursors::Update update;
            update.Key = id + L":" + StringOf(message, L"agent");
            auto hide = message.Find(L"hide");
            update.Hide = hide && hide->AsBool().value_or(false);
            update.Above = HwndOf(message);
            if (!update.Hide && (id.empty() || !IsWindow(update.Above) ||
                                 m_instances->InstanceOf(Native::Windows::ProcessOf(update.Above)) != id))
                return;
            update.Label = StringOf(message, L"label");
            update.Color = AgentCursors::ColorFor(id);
            update.At = { IntOf(message, L"x"), IntOf(message, L"y") };
            update.GlideMs = std::clamp(IntOf(message, L"glide"), 0, 2000);
            auto press = message.Find(L"press");
            update.Press = press && press->AsBool().value_or(false);
            m_cursors->Apply(std::move(update));
        }
        else if (type == Link::Type::SetMcp)
        {
            // The host is settings.json's only writer.
            auto path = Core::Paths::DataDirectory() + L"\\settings.json";
            auto settings = Core::AppSettings::Load(path);
            if (auto mcp = message.Find(L"mcp")) settings.Mcp = Core::Mcp::Permissions::FromJson(*mcp);
            if (!settings.Save(path)) Trace::Log(L"settings: could not save " + path);
        }
        else if (type == Link::Type::RestartAfterReboot)
        {
            auto on = message.Find(L"on");
            m_instances->SetRestartAfterReboot(StringOf(message, L"id"), on && on->AsBool().value_or(false));
        }
        else if (type == Link::Type::ResumeInstance)
        {
            m_instances->Resume(StringOf(message, L"id"));
        }
        else if (type == Link::Type::View)
        {
            Keeper::Rect offset{ IntOf(message, L"left"), IntOf(message, L"top"), IntOf(message, L"right"),
                                 IntOf(message, L"bottom") };
            auto visible = message.Find(L"visible");
            m_keeper->SetView(StringOf(message, L"id"), HwndOf(message), offset, visible && visible->AsBool().value_or(false));
        }
        else if (type == Link::Type::ActivateWindow)
        {
            // Picked on the instance's taskbar: the user's choice.
            m_guard.Expect(StringOf(message, L"id"), GetTickCount64() + 2000);
            m_keeper->Activate(HwndOf(message));
        }
        else if (type == Link::Type::CloseWindow)
        {
            m_keeper->Close(HwndOf(message));
        }
        else if (type == Link::Type::FillWindow)
        {
            m_keeper->Fill(HwndOf(message));
        }
        else if (type == Link::Type::BorrowWindow)
        {
            m_keeper->Borrow(HwndOf(message), StringOf(message, L"id"));
        }
        else if (type == Link::Type::ReturnWindow)
        {
            m_keeper->GiveBack(HwndOf(message));
        }
        else if (type == Link::Type::Launch)
        {
            auto pin = message.Find(L"pin");
            auto byAi = message.Find(L"byAi");
            m_instances->Launch(StringOf(message, L"id"), static_cast<size_t>(pin ? pin->AsInt().value_or(-1) : -1),
                                StringOf(message, L"target"), false, !(byAi && byAi->AsBool().value_or(false)));
        }
        else if (type == Link::Type::StartInstance)
        {
            m_instances->Start(StringOf(message, L"id"));
        }
        else if (type == Link::Type::AddPin)
        {
            Answer(message, m_instances->AddPin(StringOf(message, L"id"), StringOf(message, L"path"), StringOf(message, L"app")));
        }
        else if (type == Link::Type::RemovePin)
        {
            auto pin = message.Find(L"pin");
            Answer(message, m_instances->RemovePin(StringOf(message, L"id"),
                                                   static_cast<size_t>(pin ? pin->AsInt().value_or(-1) : -1)));
        }
        else if (type == Link::Type::StartTest)
        {
            m_instances->StartTest(StringOf(message, L"id"), StringOf(message, L"request"), StringOf(message, L"path"),
                                   StringOf(message, L"args"));
        }
        else if (type == Link::Type::StopTests)
        {
            m_instances->StopTests(StringOf(message, L"id"), StringOf(message, L"run"));
        }
        else if (type == Link::Type::TakeOver)
        {
            auto id = StringOf(message, L"id");
            auto instance = m_instances->List().Find(id);
            if (instance && !m_takeOver->Active() && m_takeOver->Start(id, instance->Name, m_instances->TestDesktop(id)))
                m_takeOverWatch.Start();
        }
        else if (type == Link::Type::Quit)
        {
            Quit();
        }
    }

    void Host::Send(Link::Message const& message)
    {
        if (m_uiState == UiState::Connected) m_link->Post(m_uiHwnd, message);
    }

    Link::Message Host::MakeState() const
    {
        auto m = Link::Make(Link::Type::State);
        m.Set(L"version", Native::Shell::Version());
        m.Set(L"packaged", Native::Shell::IsPackaged());
        m.Set(L"instances", m_instances->ToJson());
        return m;
    }

    void Host::SendInstances()
    {
        // A non-repeating timer still says it is running after its tick, so
        // whether one is on its way is kept here.
        if (!m_sendSoon || m_sendPending) return;
        m_sendPending = true;
        m_sendSoon.Start();
    }

    void Host::SendInstancesNow()
    {
        auto m = Link::Make(Link::Type::Instances);
        m.Set(L"instances", m_instances->ToJson());
        Send(m);
    }

    void Host::Answer(Link::Message const& request, std::optional<std::wstring> const& problem, std::wstring const& id)
    {
        // The list goes first: a new instance's page is shown on the answer.
        if (m_sendPending)
        {
            m_sendSoon.Stop();
            m_sendPending = false;
            SendInstancesNow();
        }
        auto m = Link::Make(Link::Type::Answer);
        m.Set(L"request", StringOf(request, L"request"));
        m.Set(L"problem", problem.value_or(L""));
        m.Set(L"id", id);
        Send(m);
    }

    void Host::Quit()
    {
        Trace::Log(L"quit");

        // The UI is told, not waited for: it closes its windows and goes.
        Send(Link::Make(Link::Type::Quit));

        // Nothing left hidden or off the taskbar once Multivy is gone, and
        // the user's own desktop on screen.
        m_keeper->Release();
        m_takeOver->Back();

        m_tray.reset();
        PostQuitMessage(0);
    }

    // ------------------------------------------------------------ window events

    void CALLBACK Host::WinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD)
    {
        if (!g_host || !hwnd || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
        g_host->OnWinEvent(event, hwnd);
    }

    void Host::OnWinEvent(DWORD event, HWND hwnd)
    {
        switch (event)
        {
        case EVENT_OBJECT_SHOW:
            if (Native::Windows::IsTopLevel(hwnd))
            {
                auto now = GetTickCount64();
                if (m_shownAt.size() > 200) std::erase_if(m_shownAt, [now](auto const& e) { return now - e.second > 10000; });
                m_shownAt[hwnd] = now;
                m_notTaken.erase(hwnd);
                m_keeper->OnShow(hwnd);
                OutsideWindow(hwnd);
            }
            break;
        case EVENT_OBJECT_UNCLOAKED:
            // File Explorer keeps frames for Windows' own windows (sign-ins)
            // open and cloaked, and uncloaks one to show it: shown, as far as
            // the user can tell, with no EVENT_OBJECT_SHOW.
            if (Native::Windows::IsTopLevel(hwnd) && IsWindowVisible(hwnd))
            {
                m_shownAt[hwnd] = GetTickCount64();
                m_notTaken.erase(hwnd);
                OutsideWindow(hwnd);
            }
            break;
        case EVENT_OBJECT_HIDE:
            if (m_keeper->IsKept(hwnd)) m_keeper->OnHide(hwnd);
            break;
        case EVENT_OBJECT_DESTROY:
            if (m_keeper->IsKept(hwnd)) m_keeper->OnDestroy(hwnd);
            m_guard.Forget(reinterpret_cast<uint64_t>(hwnd));
            break;
        case EVENT_OBJECT_LOCATIONCHANGE:
            m_keeper->OnLocation(hwnd);
            break;
        case EVENT_SYSTEM_MOVESIZESTART:
            m_keeper->OnMoveSizeStart(hwnd);
            break;
        case EVENT_SYSTEM_MOVESIZEEND:
            m_keeper->OnMoveSizeEnd(hwnd);
            break;
        case EVENT_SYSTEM_MINIMIZESTART:
            m_keeper->OnMinimize(hwnd);
            break;
        case EVENT_OBJECT_NAMECHANGE:
            if (m_keeper->IsKept(hwnd)) m_keeper->OnTitle(hwnd);
            break;
        case EVENT_SYSTEM_FOREGROUND:
            Guard(hwnd);
            m_keeper->OnForeground(hwnd);
            OutsideWindow(hwnd);
            break;
        }
    }

    void Host::WatchProcess(DWORD processId)
    {
        if (!processId || m_watched.contains(processId)) return;
        if (auto hook = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, nullptr,
                                        &Host::WinEventProc, processId, 0, WINEVENT_OUTOFCONTEXT))
            m_watched.emplace(processId, hook);
    }

    void Host::UnwatchProcess(DWORD processId)
    {
        if (auto found = m_watched.find(processId); found != m_watched.end())
        {
            UnhookWinEvent(found->second);
            m_watched.erase(found);
        }
    }

    // ------------------------------------------------------------ the focus guard

    void Host::OutsideWindow(HWND hwnd)
    {
        // A window from a process in no instance - perhaps an app the user
        // just started in one, handing itself to something outside.
        if (m_keeper->IsKept(hwnd)) return;
        auto pid = Native::Windows::ProcessOf(hwnd);
        // The UI's windows, and the host's own (the agents' cursors).
        if (pid == m_uiProcessId || pid == GetCurrentProcessId() || !m_instances->InstanceOf(pid).empty()) return;
        if (OpenedFromInstance(hwnd) || SignInWindow(hwnd, 5)) return;

        // When the user last clicked somewhere else than Multivy and its
        // instances: what opens after that may be theirs.
        ULONGLONG elsewhere = 0;
        if (HWND clicked = m_input->ClickedWindow())
        {
            auto clickedProcess = m_input->ClickedProcess();
            if (clickedProcess != m_uiProcessId && m_instances->InstanceOf(clickedProcess).empty() &&
                !m_keeper->IsKept(GetAncestor(clicked, GA_ROOT)))
                elsewhere = m_input->ClickAt();
        }
        m_instances->OnOutsideWindow(hwnd, elsewhere);
    }

    namespace
    {
        /// Windows shows sign-ins from processes of its own, outside every
        /// instance: the account broker (Microsoft accounts, work accounts -
        /// in a frame File Explorer hosts) and Windows Security's prompt.
        bool IsSignInProcess(DWORD pid)
        {
            auto exe = Native::Windows::ExecutableOf(pid);
            auto name = exe.substr(exe.find_last_of(L'\\') + 1);
            return _wcsicmp(name.c_str(), L"Microsoft.AAD.BrokerPlugin.exe") == 0 ||
                   _wcsicmp(name.c_str(), L"CredentialUIBroker.exe") == 0;
        }
    }

    namespace
    {
        /// A sign-in window as it stands: the broker's frame with its content
        /// in it, or Windows Security's prompt. Not the broker's bare core
        /// window: it is put into a frame a moment after it shows.
        bool LooksLikeSignIn(HWND hwnd, bool& frame)
        {
            frame = Native::Windows::ClassOf(hwnd) == L"ApplicationFrameWindow";
            if (!frame)
                return IsSignInProcess(Native::Windows::ProcessOf(hwnd)) && Native::Windows::IsPlaceable(hwnd) &&
                       Native::Windows::ClassOf(hwnd) != L"Windows.UI.Core.CoreWindow";
            // The broker's content is a child of the frame.
            struct Search
            {
                bool Found;
            } search{ false };
            EnumChildWindows(hwnd, [](HWND child, LPARAM context) -> BOOL
            {
                if (!IsSignInProcess(Native::Windows::ProcessOf(child))) return TRUE;
                reinterpret_cast<Search*>(context)->Found = true;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&search));
            return search.Found;
        }
    }

    void Host::NoteClick()
    {
        auto at = m_input->ClickAt();
        if (at == m_clickSeen) return;
        m_clickSeen = at;
        HWND clicked = m_input->ClickedWindow();
        if (!clicked) return;
        HWND root = GetAncestor(clicked, GA_ROOT);
        // By the process clicked, as it was then: the window may be gone
        // already (the dialog whose button started the sign-in).
        auto instance = m_instances->InstanceOf(m_input->ClickedProcess());
        if (instance.empty()) instance = m_keeper->InstanceOfKept(root);
        if (instance.empty() && !IsWindow(clicked)) return;
        bool frame = false;
        if (!instance.empty())
        {
            m_clickedInstance = instance;
            m_clickedInstanceAt = at;
        }
        else if (!LooksLikeSignIn(root, frame) && !IsSignInProcess(m_input->ClickedProcess()))
        {
            // Somewhere else of the user's: what opens now is theirs.
            m_clickedInstance.clear();
        }
    }

    bool Host::OpenedFromInstance(HWND hwnd)
    {
        NoteClick();
        auto now = GetTickCount64();
        // Only what appears soon after a click in an instance is looked at.
        if (m_clickedInstance.empty() || now - m_clickedInstanceAt > 15000) return false;
        auto shown = m_shownAt.find(hwnd);
        std::wstring why;
        if (Native::Windows::IsShell(hwnd)) return false;
        if (!Native::Windows::IsPlaceable(hwnd)) why = L"it isn't an ordinary window (no caption or sizing frame)";
        else if (GetForegroundWindow() != hwnd) why = L"it doesn't have the foreground";
        else if (shown == m_shownAt.end() || now - shown->second > 5000) why = L"it was already open";
        else if (shown->second + 500 < m_clickedInstanceAt) why = L"it was shown before the click";
        else if (m_input->SwitchKeyAt() > m_clickedInstanceAt) why = L"the Windows key or Alt was pressed since";
        auto what = Native::Windows::ClassOf(hwnd) + L" of " + Native::Windows::ExecutableOf(Native::Windows::ProcessOf(hwnd));
        if (!why.empty())
        {
            // Said once per window: what didn't come in, and why.
            if (m_notTaken.size() > 500) m_notTaken.clear();
            if (m_notTaken.insert(hwnd).second)
                Trace::Log(L"host: " + what + L" appeared after a click in " + m_clickedInstance + L" - not taken: " + why);
            return false;
        }
        Trace::Log(L"host: " + what + L" opened from " + m_clickedInstance + L" - brought in");
        m_keeper->Borrow(hwnd, m_clickedInstance);
        return m_keeper->IsKept(hwnd);
    }

    bool Host::SignInWindow(HWND hwnd, int again)
    {
        if (!IsWindow(hwnd) || !IsWindowVisible(hwnd) || m_keeper->IsKept(hwnd)) return false;
        bool frame = false;
        bool signIn = LooksLikeSignIn(hwnd, frame);
        if (!signIn)
        {
            // A frame shows before its content is in it: looked at again.
            if (frame && again > 0 && (again < 5 || m_signInWatched.insert(hwnd).second))
            {
                // Its content can take seconds: it loads from the network.
                static constexpr int Delays[] = { 10000, 4000, 3000, 1500, 600, 400 };
                auto timer = m_dispatcher.CreateTimer();
                timer.Interval(std::chrono::milliseconds(Delays[std::min(again, 5)]));
                timer.IsRepeating(false);
                timer.Tick([this, hwnd, again](auto const& sender, auto&&)
                {
                    sender.Stop();
                    std::erase_if(m_signInChecks, [](auto const& t) { return !t.IsRunning(); });
                    SignInWindow(hwnd, again - 1);
                });
                timer.Start();
                m_signInChecks.push_back(timer);
            }
            else if (again < 5)
            {
                m_signInWatched.erase(hwnd);
            }
            return false;
        }
        m_signInWatched.erase(hwnd);

        // Asked for from the instance the user last clicked in, lately.
        NoteClick();
        if (m_clickedInstance.empty() || GetTickCount64() - m_clickedInstanceAt > 30000) return false;
        auto instance = m_clickedInstance;
        Trace::Log(L"host: a Windows sign-in for " + instance + L" - brought in");
        m_keeper->Borrow(hwnd, instance);
        return m_keeper->IsKept(hwnd);
    }

    LRESULT CALLBACK Host::SessionProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (g_host && message == WM_QUERYENDSESSION)
        {
            g_host->OnSessionEnding();
            return TRUE;
        }
        if (g_host && message == WM_ENDSESSION)
        {
            g_host->OnSessionEnded(wParam != FALSE);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    void Host::OnSessionEnding()
    {
        if (m_sessionEnding) return;
        m_sessionEnding = true;
        // Windows' own questions about unsaved work show on the user's desktop.
        m_takeOver->Back();
        // Done before Windows asks the instances' apps to close: lists kept,
        // paused ones at full speed again, every window an ordinary one.
        m_instances->SessionEnding();
        m_keeper->StandDown(true);
    }

    void Host::OnSessionEnded(bool ending)
    {
        if (ending)
        {
            Trace::Log(L"session: ending");
            return;
        }
        // Cancelled - an app said no, or the user did.
        m_sessionEnding = false;
        m_instances->SessionResumed();
        m_keeper->StandDown(false);
    }

    void Host::Guard(HWND hwnd)
    {
        // The foreground moving because the guard gave it back is not judged,
        // and while Windows shuts down, apps asking about unsaved work must
        // be able to come forward.
        if (m_givingBack || m_sessionEnding) return;

        Core::Guard::Window window;
        window.Handle = reinterpret_cast<uint64_t>(hwnd);
        window.Process = Native::Windows::ProcessOf(hwnd);
        window.Instance = m_instances->InstanceOf(window.Process);
        window.Shell = Native::Windows::IsShell(hwnd);

        Core::Guard::Input input;
        input.Now = GetTickCount64();
        input.ClickAt = m_input->ClickAt();
        if (HWND clicked = m_input->ClickedWindow())
            input.ClickedInstance = m_instances->InstanceOf(m_input->ClickedProcess());
        input.KeyAt = m_input->KeyAt();
        input.SwitchKeyAt = m_input->SwitchKeyAt();

        auto decision = m_guard.OnForeground(window, input);
        if (decision.What == Core::Guard::Verdict::Outside) return;
        if (decision.What == Core::Guard::Verdict::Allowed)
        {
            Trace::Log(L"guard: " + Native::Windows::ClassOf(hwnd) + L" in " + window.Instance + L" allowed (" +
                       decision.Why + L")");
            return;
        }

        // A steal: the foreground goes back where the user was.
        for (auto handle : m_guard.GiveBackTo())
        {
            auto target = reinterpret_cast<HWND>(handle);
            if (target == hwnd || !IsWindow(target) || !IsWindowVisible(target) || Native::Windows::IsCloaked(target))
            {
                m_guard.Forget(handle);
                continue;
            }
            m_givingBack = true;
            auto started = GetTickCount64();
            auto how = Native::Foreground::GiveBack(target);
            m_givingBack = false;
            Trace::Log(L"guard: " + Native::Windows::ClassOf(hwnd) + L" in " + window.Instance + L" took the foreground (" +
                       decision.Why + L"); " +
                       (how.empty() ? L"NOT given back" : L"given back to " + Native::Windows::ClassOf(target) + L" in " +
                                                              std::to_wstring(GetTickCount64() - started) + L" ms [" + how + L"]"));
            return;
        }
        Trace::Log(L"guard: " + Native::Windows::ClassOf(hwnd) + L" in " + window.Instance +
                   L" took the foreground, with nowhere to give it back to");
    }
}
