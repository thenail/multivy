#pragma once

#include <memory>
#include "AgentCursors.h"
#include "Guard/FocusGuard.h"
#include "Instances.h"
#include "Keeper.h"
#include "Native/InputWatch.h"
#include "Link.h"
#include "TakeOver.h"
#include "TrayIcon.h"

namespace Multivy
{
    /// The process that lives in the tray (DESIGN.md section 5): the tray
    /// icon and its menu, the UI process it starts and talks to, and the
    /// instances - their list and their jobs. From M2 also the window keeper
    /// and the focus guard. No WinUI; see Link.h.
    class Host
    {
    public:
        explicit Host(winrt::Windows::System::DispatcherQueue const& dispatcher);
        ~Host();

        Host(Host const&) = delete;
        Host& operator=(Host const&) = delete;

    private:
        enum class UiState { None, Starting, Connected };

        void OnTrayClick();
        void OnTrayRightClick();

        /// Opens a window in the UI process - starting it if need be - with
        /// one of the UI's actions: --show (the flyout), --main or --settings.
        void Open(wchar_t const* action);
        void LaunchUi(wchar_t const* action);
        void OnUiConnected(HWND hwnd);
        void OnUiGone();

        void OnMessage(Link::Message const& message);
        void Send(Link::Message const& message);
        Link::Message MakeState() const;

        void Quit();

        /// The UI is told whenever the instances change - soon, not at once:
        /// windows come and go in bursts.
        void SendInstances();
        void SendInstancesNow();

        /// Every WinEvent the host listens for arrives here, on its thread.
        static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd, LONG idObject, LONG idChild,
                                          DWORD thread, DWORD time);
        void OnWinEvent(DWORD event, HWND hwnd);
        /// Window moves are only listened for in the processes that matter:
        /// the UI's, and those with windows the keeper keeps.
        void WatchProcess(DWORD processId);
        void UnwatchProcess(DWORD processId);

        /// The focus guard (DESIGN.md section 10).
        void Guard(HWND hwnd);

        /// Windows signing out, restarting or shutting down: a hidden
        /// top-level window of the host's own hears it (Link's are
        /// message-only and don't).
        static LRESULT CALLBACK SessionProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
        void OnSessionEnding();
        void OnSessionEnded(bool ending);
        /// A window from outside every instance shown or brought forward.
        void OutsideWindow(HWND hwnd);
        /// Windows' own sign-in, asked for by an app in the instance the
        /// user last clicked in: brought into it. again: looks again later,
        /// for a frame whose content hasn't arrived yet.
        bool SignInWindow(HWND hwnd, int again);
        /// Any new window from outside that the user's click in an instance
        /// brought on: it opened after the click, and took the foreground.
        /// Brought into that instance.
        bool OpenedFromInstance(HWND hwnd);
        /// When each top-level window was last shown, for a while.
        std::map<HWND, ULONGLONG> m_shownAt;
        /// Windows logged as not taken in, so each is logged once.
        std::set<HWND> m_notTaken;
        /// The instance the user last clicked in, while they haven't clicked
        /// anywhere else since (a sign-in window itself aside), and when.
        void NoteClick();
        std::wstring m_clickedInstance;
        ULONGLONG m_clickedInstanceAt{ 0 };
        ULONGLONG m_clickSeen{ 0 };
        /// Frames being looked at again, so each is looked at once at a time.
        std::set<HWND> m_signInWatched;
        void Answer(Link::Message const& request, std::optional<std::wstring> const& problem, std::wstring const& id = {});

        winrt::Windows::System::DispatcherQueue m_dispatcher;

        std::unique_ptr<TrayIcon> m_tray;
        std::unique_ptr<Instances> m_instances;
        std::unique_ptr<Keeper> m_keeper;
        std::unique_ptr<Native::InputWatch> m_input;
        std::unique_ptr<TakeOver> m_takeOver;
        /// The AI agents' cursors (milestone M5.5).
        std::unique_ptr<AgentCursors> m_cursors;
        /// Sign-in frames looked at again shortly (SignInWindow).
        std::vector<winrt::Windows::System::DispatcherQueueTimer> m_signInChecks;
        winrt::Windows::System::DispatcherQueueTimer m_takeOverWatch{ nullptr };
        Core::Guard::FocusGuard m_guard;
        bool m_givingBack{ false };
        std::vector<HWINEVENTHOOK> m_hooks;
        std::map<DWORD, HWINEVENTHOOK> m_watched;
        winrt::Windows::System::DispatcherQueueTimer m_sendSoon{ nullptr };
        bool m_sendPending{ false };
        winrt::Windows::System::DispatcherQueueTimer m_refresh{ nullptr };
        winrt::Windows::System::DispatcherQueueTimer m_stacking{ nullptr };
        /// The instances that were running at the last look.
        std::set<std::wstring> m_running;
        HWND m_session{};
        bool m_sessionEnding{ false };
        winrt::Windows::System::DispatcherQueueTimer m_restartSoon{ nullptr };
        std::unique_ptr<Link::Endpoint> m_link;

        UiState m_uiState{ UiState::None };
        HWND m_uiHwnd{};
        HANDLE m_uiProcess{};
        DWORD m_uiProcessId{};
        HANDLE m_uiWait{};

        /// What to open once a UI that is still starting has connected: a
        /// second request while it starts replaces the first.
        std::wstring m_pendingAction;

        /// When the UI process last went away. A click on the tray icon while
        /// the flyout is open first takes focus from it, which closes it and
        /// ends the process - and the click itself arrives just after. It
        /// meant "close", so it must not start a new UI.
        ULONGLONG m_uiGoneAt{ 0 };
    };
}
