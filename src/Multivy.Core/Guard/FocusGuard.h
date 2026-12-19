#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

/// The focus guard's rules (DESIGN.md section 10), apart from Windows so they
/// can be tested against recorded event sequences.
///
/// The native side reports each change of the foreground window, with what
/// the user last did; the guard says whether the change was the user's doing
/// or an instance's app taking the foreground on its own - a steal - and
/// keeps the windows the foreground may go back to.
namespace Multivy::Core::Guard
{
    /// A top-level window, as the guard needs to know it.
    struct Window
    {
        uint64_t Handle{ 0 };
        uint32_t Process{ 0 };
        /// The instance its process is in; empty for the user's own windows
        /// and Multivy's.
        std::wstring Instance;
        /// The taskbar, Start and the like: never somewhere to give the
        /// foreground back to.
        bool Shell{ false };
    };

    /// What the user last did, on one clock in milliseconds.
    struct Input
    {
        uint64_t Now{ 0 };
        /// The last mouse button press, and the instance of the window it
        /// landed on (empty: one of the user's own windows, or Multivy's).
        uint64_t ClickAt{ 0 };
        std::wstring ClickedInstance;
        /// The last key press of any kind.
        uint64_t KeyAt{ 0 };
        /// The last press or release of Alt or a Windows key: Alt+Tab and
        /// Win+number switch on the release.
        uint64_t SwitchKeyAt{ 0 };
    };

    enum class Verdict
    {
        /// Not an instance's window: nothing to judge.
        Outside,
        /// An instance's window, which the user asked for.
        Allowed,
        /// An instance's window, which took the foreground by itself.
        Steal,
    };

    struct Decision
    {
        Verdict What{ Verdict::Outside };
        /// Why, for the log.
        std::wstring Why;
    };

    class FocusGuard
    {
    public:
        /// How recent the user's input must be to count, in milliseconds.
        static constexpr uint64_t Recent = 1000;

        /// The user started an app in this instance, or picked one of its
        /// windows from Multivy: the first of its windows to take the
        /// foreground before then may - an app can take seconds to open its
        /// first window.
        void Expect(std::wstring const& instance, uint64_t until);

        Decision OnForeground(Window const& now, Input const& input);

        /// Where the foreground goes back to after a steal: the windows the
        /// user had it in, the latest first. The caller skips any that have
        /// gone since.
        std::vector<uint64_t> GiveBackTo() const;

        /// A window that is gone, or hidden.
        void Forget(uint64_t handle);

    private:
        void Remember(Window const& window);

        /// The last window the foreground legitimately went to.
        Window m_last;
        /// Legitimate foreground windows, oldest first, at most 20.
        std::vector<uint64_t> m_history;
        std::map<std::wstring, uint64_t> m_expected;
    };
}
