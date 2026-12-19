#include "pch.h"
#include "Guard/FocusGuard.h"

namespace Multivy::Core::Guard
{
    namespace
    {
        bool Within(uint64_t at, uint64_t now, uint64_t span)
        {
            return at != 0 && at <= now && now - at <= span;
        }
    }

    void FocusGuard::Expect(std::wstring const& instance, uint64_t until)
    {
        auto& expected = m_expected[instance];
        expected = std::max(expected, until);
    }

    void FocusGuard::Remember(Window const& window)
    {
        m_last = window;
        if (window.Shell) return;
        std::erase(m_history, window.Handle);
        m_history.push_back(window.Handle);
        if (m_history.size() > 20) m_history.erase(m_history.begin());
    }

    Decision FocusGuard::OnForeground(Window const& now, Input const& input)
    {
        if (now.Instance.empty())
        {
            Remember(now);
            return { Verdict::Outside, L"" };
        }

        Decision decision{ Verdict::Steal, L"" };
        auto expected = m_expected.find(now.Instance);

        // 1. The user pressed a mouse button on one of this instance's windows.
        if (Within(input.ClickAt, input.Now, Recent) && input.ClickedInstance == now.Instance)
            decision = { Verdict::Allowed, L"you clicked it" };
        // 2. Alt+Tab, Start, Win+number.
        else if (Within(input.SwitchKeyAt, input.Now, Recent))
            decision = { Verdict::Allowed, L"Alt or Win" };
        // 3. The user started something in the instance, or picked one of its
        //    windows in Multivy.
        else if (expected != m_expected.end() && input.Now <= expected->second)
        {
            // Once: the window the user asked for has come.
            decision = { Verdict::Allowed, L"you asked for it in Multivy" };
            m_expected.erase(expected);
        }
        // 4. The app the user is using, answering them: the same process
        //    had the foreground, and the user has just clicked or typed.
        else if (m_last.Process == now.Process && m_last.Instance == now.Instance &&
                 (Within(input.ClickAt, input.Now, Recent) || Within(input.KeyAt, input.Now, Recent)))
            decision = { Verdict::Allowed, L"the app answering you" };
        else if (input.ClickAt == 0 && input.KeyAt == 0 && input.SwitchKeyAt == 0)
            decision.Why = L"no input from you at all";
        else
            decision.Why = L"no click or key of yours for it";

        if (decision.What == Verdict::Allowed) Remember(now);
        return decision;
    }

    std::vector<uint64_t> FocusGuard::GiveBackTo() const
    {
        return { m_history.rbegin(), m_history.rend() };
    }

    void FocusGuard::Forget(uint64_t handle)
    {
        std::erase(m_history, handle);
    }
}
