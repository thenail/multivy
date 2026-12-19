#pragma once

#include <atomic>
#include <string>
#include <thread>

namespace Multivy
{
    /// Take over (DESIGN.md section 12): at the user's word, the screen shows
    /// an instance's test desktop instead of their own, so they can use what
    /// runs there with the real mouse and keyboard. The only desktop switch in
    /// Multivy.
    ///
    /// A bar on the test desktop offers Back, as does Ctrl+Alt+Home. The
    /// host's watchdog switches back too: when the bar stops answering, or
    /// the instance stops. In a test run of Multivy (Shell::Realm) nothing is
    /// switched - the bar shows on the test desktop and Back is logged - so a
    /// test can never take the user's screen.
    class TakeOver
    {
    public:
        TakeOver();
        ~TakeOver();

        TakeOver(TakeOver const&) = delete;
        TakeOver& operator=(TakeOver const&) = delete;

        /// Shows the test desktop; false when it couldn't (the log says why).
        bool Start(std::wstring const& instanceId, std::wstring const& instanceName, HDESK desktop);

        /// The user's desktop again.
        void Back();

        bool Active() const { return m_active; }
        std::wstring const& Instance() const { return m_instance; }

        /// The watchdog, every second while active. running: the instance
        /// still runs.
        void Check(bool running);

    private:
        void Bar(HDESK desktop, std::wstring text);
        void Finish();
        bool SwitchTo(HDESK desktop, wchar_t const* what);

        bool m_dryRun{ false };
        bool m_active{ false };
        std::wstring m_instance;
        HDESK m_home{};
        HANDLE m_stop{};
        std::thread m_bar;
        std::atomic<ULONGLONG> m_heartbeat{ 0 };
        std::atomic<bool> m_barDone{ false };
    };
}
