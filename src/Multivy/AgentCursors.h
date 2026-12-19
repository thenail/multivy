#pragma once

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>

/// Agent cursors (DESIGN.md milestone M5.5, spikes C1 and C2): each AI
/// agent's pointer, shown over the instance window it points at, so the user
/// can see where each agent works. Never the real mouse: the MCP server acts
/// at the point through UI Automation, the Unity bridges or window messages,
/// and tells the host where its cursor is.
///
/// A cursor is a small layered window (WS_EX_LAYERED | TRANSPARENT |
/// NOACTIVATE | TOOLWINDOW): an arrow in the instance's colour with a name
/// tag, a ring while it presses. Hit tests, UI Automation included, go
/// through it, and it never takes the foreground. It is kept just above the
/// window it points at, so the user's windows above that one cover it. All
/// cursors belong to one thread of their own, which lives as long as the
/// host: a window dies with the thread that made it.
namespace Multivy
{
    class AgentCursors
    {
    public:
        struct Update
        {
            /// The agent: its instance and MCP server.
            std::wstring Key;
            std::wstring Label;
            COLORREF Color{};
            /// Screen pixels (per-monitor DPI aware).
            POINT At{};
            /// The top-level window at the point: the cursor stays just above it.
            HWND Above{};
            /// Glide there over this many ms; 0 jumps.
            int GlideMs{ 250 };
            /// Show a press once there.
            bool Press{ false };
            /// Take the cursor away.
            bool Hide{ false };
        };

        AgentCursors();
        ~AgentCursors();

        AgentCursors(AgentCursors const&) = delete;
        AgentCursors& operator=(AgentCursors const&) = delete;

        /// From any thread.
        void Apply(Update update);
        /// Every cursor of an instance (its id), as when it stops.
        void HideInstance(std::wstring const& instanceId);

        /// The instance's colour, from its id: the same in every view.
        static COLORREF ColorFor(std::wstring const& instanceId);

    private:
        struct Cursor;
        void Run();
        static LRESULT CALLBACK ControlProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
        void Drain();
        void Tick();
        void Paint(Cursor& c);
        void Place(Cursor& c);
        void HideCursor(Cursor& c);

        std::thread m_thread;
        std::atomic<HWND> m_control{};
        std::mutex m_lock;
        std::deque<Update> m_queue;
        std::deque<std::wstring> m_hideInstances;
        std::map<std::wstring, std::unique_ptr<Cursor>> m_cursors;   // the cursor thread's alone
        bool m_ticking{ false };
    };
}
