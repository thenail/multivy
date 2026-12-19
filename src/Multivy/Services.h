#pragma once

#include <functional>
#include <string>
#include <vector>
#include "Event.h"
#include "Instances/Instance.h"

namespace Multivy
{
    /// One of an instance's windows, for its taskbar.
    struct InstanceWindow
    {
        HWND Hwnd{};
        std::wstring Title;
        std::wstring Executable;
        bool Dialog{ false };
        bool Minimized{ false };
        /// An app's window from outside the instance, brought in by the user.
        bool Borrowed{ false };
    };

    /// An instance as the windows show it: what instances.json holds, and
    /// what the host knows about it now.
    struct InstanceView
    {
        Core::Instances::Instance Instance;
        std::vector<InstanceWindow> Windows;
        /// A dialog is waiting in it while it is not on screen.
        bool Attention{ false };
        bool Running{ false };
        bool Stopping{ false };
        bool Launching{ false };
        int Processes{ 0 };
        /// Its test desktop (DESIGN.md section 12): the windows shown there,
        /// and the test runs still going.
        int TestWindows{ 0 };
        int TestRuns{ 0 };
    };

    /// What the UI process's windows share, as in Kabelpost: the host's
    /// latest word on the instances, and the ways to ask the host for
    /// something. Set up by the App; used on the UI thread only.
    struct Services
    {
        static Services& Get();
        static void Set(Services* services);

        std::wstring Version;
        bool Packaged{ false };
        std::vector<InstanceView> Instances;

        InstanceView const* Find(std::wstring const& id) const;

        /// The instances or their states changed.
        Event<> InstancesChanged;
        /// An app would not start, or opened outside its instance: instance,
        /// app, why, and the window it opened outside, to bring in (or null).
        Event<std::wstring const&, std::wstring const&, std::wstring const&, HWND> LaunchFailed;

        /// What the host answers to a create, a rename or a delete: a
        /// problem to show (empty when it worked), and - for a create - the
        /// new instance's id.
        using Answered = std::function<void(std::wstring const& problem, std::wstring const& id)>;

        std::function<void()> OpenMain;
        std::function<void()> OpenSettings;
        std::function<void()> OpenNewInstance;
        std::function<void(std::wstring const&)> OpenInstance;
        std::function<void()> Quit;

        std::function<void(std::wstring const& name, std::wstring const& folder, Answered)> Create;
        std::function<void(std::wstring const& id, std::wstring const& name, Answered)> Rename;
        std::function<void(std::wstring const& id, Answered)> Delete;
        /// saveScenes: the Unity Editor saves its open scenes first.
        std::function<void(std::wstring const& id, bool saveScenes)> Stop;
        std::function<void(std::wstring const& id)> Pause;
        std::function<void(std::wstring const& id)> Resume;
        std::function<void(std::wstring const& id, bool on)> SetRestartAfterReboot;
        /// Settings > AI: the MCP permissions, for the host to save.
        std::function<void(Core::Json::Value const& permissions)> SetMcpPermissions;
        std::function<void(std::wstring const& id)> Start;
        /// target: the folder VS Code or the folder view opens, the Unity
        /// project; empty for the instance's own.
        std::function<void(std::wstring const& id, size_t pin, std::wstring const& target)> Launch;
        /// A program or shortcut (path), "unity" or "folders" (app), or a
        /// packaged app: "packaged", with its AppUserModelID as the path.
        std::function<void(std::wstring const& id, std::wstring const& path, std::wstring const& app, Answered)> AddPin;
        std::function<void(std::wstring const& id, size_t pin, Answered)> RemovePin;

        /// Where an instance's view is now (DESIGN.md section 9): offsets
        /// from the window's top-left corner, in pixels.
        std::function<void(std::wstring const& id, HWND window, int left, int top, int right, int bottom, bool visible)> ReportView;
        std::function<void(std::wstring const& id, HWND hwnd)> ActivateWindow;
        std::function<void(HWND hwnd)> CloseWindow;
        std::function<void(HWND hwnd)> FillWindow;
        /// A window that opened outside the instance, brought in; and given back.
        std::function<void(std::wstring const& id, HWND hwnd)> BorrowWindow;
        std::function<void(HWND hwnd)> ReturnWindow;
        /// The test desktop on screen (Take over); test runs ended (run empty: all).
        std::function<void(std::wstring const& id)> TakeOver;
        std::function<void(std::wstring const& id, std::wstring const& run)> StopTests;

        /// Whether the instance is in a window of its own; showing it there,
        /// and back in the main window.
        std::function<bool(std::wstring const& id)> InOwnWindow;
        std::function<void(std::wstring const& id)> OpenOwnWindow;
        std::function<void(std::wstring const& id)> BringBack;
    };

    /// "Not running", "Starting...", "Running - 3 processes", "Stopping...".
    std::wstring StatusText(InstanceView const& view);
}
