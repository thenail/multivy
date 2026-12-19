#pragma once

#include <functional>
#include <string>
#include <vector>

/// An instance's test desktop (DESIGN.md section 12): a hidden desktop of its
/// own, Multivy.<id>.Test, where the AI's test runs go. Nothing there can
/// reach the user's screen, mouse or keyboard focus.
///
/// Windows only lets a thread send window messages to, capture or use UI
/// Automation on windows of its own desktop. Whatever looks at the test
/// desktop's windows - the MCP server's tools, the Tests panel - does so from
/// a thread put on that desktop: Run.
namespace Multivy::Native::TestDesktop
{
    /// Multivy.<id>.Test; Multivy.Test.<id>.Test in a test run of Multivy.
    std::wstring Name(std::wstring const& instanceId);

    /// The desktop, made if need be. It lasts while any handle to it does:
    /// the caller closes this one (CloseDesktop) when the instance stops.
    HDESK Create(std::wstring const& instanceId);

    /// A handle of this process's own, opened once and kept; nothing when the
    /// desktop doesn't exist (yet).
    HDESK Open(std::wstring const& instanceId);

    /// Its top-level windows that are shown, front to back.
    std::vector<HWND> Windows(HDESK desktop);

    /// Whether a top-level window is on the desktop.
    bool Has(HDESK desktop, HWND hwnd);

    /// Runs work on a new thread put on the desktop, with COM (MTA), and
    /// waits for it. A null desktop: on this thread.
    void Run(HDESK desktop, std::function<void()> const& work);

    /// Puts the calling thread on the desktop, for a thread that has no
    /// windows yet. False if Windows wouldn't.
    bool Enter(HDESK desktop);
}
