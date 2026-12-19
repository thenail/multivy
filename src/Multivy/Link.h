#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include "Json.h"

/// The line between the host and the UI process (DESIGN.md section 5), as in
/// Kabelpost.
///
/// The host - what sits in the tray all day and owns the instances - is plain
/// Win32. The main window, the instance windows and the tray flyout are
/// WinUI, and WinUI cannot be unloaded once it is in a process, so they run in
/// a process of their own (Multivy.exe --ui) that the host starts when asked
/// and that exits once its windows are closed.
///
/// Messages are JSON objects with a "type", passed as WM_COPYDATA between two
/// message-only windows. Receiving one only queues it and posts a reminder to
/// itself; it is handled once the message loop is back at the top. Nothing
/// runs inside the other side's SendMessage, so neither side can be re-entered
/// halfway through something.
namespace Multivy::Link
{
    /// The host's window class, for a UI or a second launch to find it.
    inline constexpr wchar_t HostClass[] = L"Multivy.Host";
    inline constexpr wchar_t UiClass[] = L"Multivy.Ui";

    /// Message types.
    namespace Type
    {
        // UI -> host
        inline constexpr wchar_t Hello[] = L"hello"; // { hwnd }
        inline constexpr wchar_t CreateInstance[] = L"createInstance"; // { request, name, folder }
        inline constexpr wchar_t RenameInstance[] = L"renameInstance"; // { request, id, name }
        inline constexpr wchar_t DeleteInstance[] = L"deleteInstance"; // { request, id }
        inline constexpr wchar_t StopInstance[] = L"stopInstance";     // { id, saveScenes }
        inline constexpr wchar_t PauseInstance[] = L"pauseInstance";   // { id }
        inline constexpr wchar_t ResumeInstance[] = L"resumeInstance"; // { id }
        inline constexpr wchar_t RestartAfterReboot[] = L"restartAfterReboot"; // { id, on }
        inline constexpr wchar_t SetMcp[] = L"setMcp";                 // { mcp } - Settings > AI
        inline constexpr wchar_t StartInstance[] = L"startInstance";   // { id } - reopens what was open
        inline constexpr wchar_t Launch[] = L"launch";                 // { id, pin, target } - pin: index in its taskbar;
                                                                       // target: a folder or a Unity project
        inline constexpr wchar_t AddPin[] = L"addPin";                 // { request, id, path | app: "unity" | "folders" }
        inline constexpr wchar_t RemovePin[] = L"removePin";           // { request, id, pin }
        inline constexpr wchar_t View[] = L"view";                     // { id, hwnd, left, top, right, bottom, visible }
                                                                       // - offsets from the window's top-left, in pixels
        inline constexpr wchar_t ActivateWindow[] = L"activateWindow"; // { id, hwnd }
        inline constexpr wchar_t CloseWindow[] = L"closeWindow";       // { hwnd }
        inline constexpr wchar_t FillWindow[] = L"fillWindow";         // { hwnd }
        inline constexpr wchar_t BorrowWindow[] = L"borrowWindow";     // { id, hwnd } - an app's window outside, brought in
        inline constexpr wchar_t ReturnWindow[] = L"returnWindow";     // { hwnd }
        inline constexpr wchar_t TakeOver[] = L"takeOver";             // { id } - the test desktop on screen
        inline constexpr wchar_t StopTests[] = L"stopTests";           // { id, run } - Tests panel, test_stop
        // and OpenMain and OpenInstance, from a second launch of the app (Main.cpp)

        // MCP server -> host
        inline constexpr wchar_t StartTest[] = L"startTest";           // { id, request, path, args } - test_start
        inline constexpr wchar_t Cursor[] = L"cursor";                 // { id, agent, label, x, y, hwnd, glide, press, hide }
                                                                       // - an agent's cursor (AgentCursors.h)

        // host -> UI
        inline constexpr wchar_t State[] = L"state";         // { version, packaged, instances }
        inline constexpr wchar_t Instances[] = L"instances"; // { instances } - each with its state
        inline constexpr wchar_t Answer[] = L"answer";       // { request, problem, id } - to create, rename, delete,
                                                             // addPin, removePin
        inline constexpr wchar_t LaunchFailed[] = L"launchFailed"; // { id, app, error, hwnd } - hwnd: the window it
                                                                   // opened outside the instance, to bring in
        inline constexpr wchar_t TogglePanel[] = L"togglePanel";
        inline constexpr wchar_t OpenMain[] = L"openMain";
        inline constexpr wchar_t OpenSettings[] = L"openSettings";
        inline constexpr wchar_t OpenInstance[] = L"openInstance"; // { id } - in its own window; also launcher -> host

        // either way
        inline constexpr wchar_t Quit[] = L"quit";
    }

    using Message = Core::Json::Value;

    /// A message of the given type, for the caller to add fields to.
    Message Make(wchar_t const* type);

    /// The message's type; empty when it has none.
    std::wstring TypeOf(Message const& message);

    /// One side's window: sends to the other side's, and hands what arrives
    /// to the callback on this thread, from the message loop.
    class Endpoint
    {
    public:
        Endpoint(wchar_t const* className, std::function<void(Message const&)> received);
        ~Endpoint();

        Endpoint(Endpoint const&) = delete;
        Endpoint& operator=(Endpoint const&) = delete;

        HWND Hwnd() const { return m_hwnd; }

        /// False when the other side is gone or did not take it within a
        /// second - a hung UI must not freeze the tray.
        bool Send(HWND to, Message const& message) const;

        /// The same, without waiting: handed to a thread of the endpoint's
        /// own that sends them one after another, in order.
        void Post(HWND to, Message const& message);

    private:
        void SendLoop();
        static LRESULT CALLBACK WndProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
        void Drain();

        HWND m_hwnd{};
        std::function<void(Message const&)> m_received;
        std::deque<Message> m_inbox;
        bool m_drainPosted{ false };

        std::mutex m_outLock;
        std::condition_variable m_outWake;
        std::deque<std::pair<HWND, Message>> m_outbox;
        bool m_stopping{ false };
        std::thread m_sender;
    };
}
