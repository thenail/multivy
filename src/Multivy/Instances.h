#pragma once

#include <functional>
#include <map>
#include <memory>
#include <set>
#include "Instances/Instance.h"
#include "Instances/TestRun.h"
#include "Native/Job.h"

namespace Multivy
{
    /// One of an instance's windows, where it is in the instance's view.
    struct WindowPlace
    {
        HWND Hwnd{};
        DWORD Process{ 0 };
        /// From the view's top-left corner, in pixels.
        Core::Layout::Rect Relative;
        bool Fills{ false };
        /// An app's main window: resizable, not a dialog.
        bool Main{ false };
    };

    /// The host's instances (DESIGN.md section 7): the list in
    /// instances.json - this is its only writer - and each running instance's
    /// job. Runs on the host's thread; launching goes to a thread of its own
    /// and reports back through the dispatcher.
    class Instances
    {
    public:
        explicit Instances(winrt::Windows::System::DispatcherQueue const& dispatcher);

        Core::Instances::InstanceList const& List() const { return m_list; }

        /// The list with each instance's state, as the UI shows it.
        Core::Json::Value ToJson() const;

        /// Raised when the list or any instance's state has changed.
        std::function<void()> Changed;

        /// The user started an app in an instance: its first windows may take
        /// the foreground (the focus guard's Expect).
        std::function<void(std::wstring const&)> Launched;

        /// What the window keeper adds to each instance for the UI: its
        /// windows, and whether it needs attention.
        std::function<Core::Json::Value(std::wstring const&)> WindowsOf;
        std::function<bool(std::wstring const&)> NeedsAttention;

        /// The instance a process is in, or empty. A process's job is set
        /// before it first runs and never changes, so answers are kept, by
        /// process id and start time.
        std::wstring InstanceOf(DWORD processId);

        /// A launch that did not work: instance, app, why.
        std::function<void(std::wstring const&, std::wstring const&, std::wstring const&)> LaunchFailed;

        /// An app the user started in an instance opened outside it: instance,
        /// app, why, and its window if there is one to bring in.
        std::function<void(std::wstring const&, std::wstring const&, std::wstring const&, HWND)> Escaped;

        /// A window was shown or came to the front from a process in no
        /// instance; lastClick: when the user last clicked outside Multivy
        /// and every instance (GetTickCount64), 0 for not since.
        void OnOutsideWindow(HWND hwnd, ULONGLONG clickedElsewhereAt);

        /// One of an instance's processes showed a window it keeps: the
        /// start it came from went where it should.
        void OnInstanceWindow(std::wstring const& id, DWORD processId);

        bool IsRunning(std::wstring const& id) const;

        /// Windows is shutting down: where every window is noted, the reopen
        /// lists left as they are (apps closing now aren't closed by the
        /// user), the running instances marked, the paused ones given their
        /// processor back so their apps can close properly.
        void SessionEnding();
        /// Windows didn't shut down after all.
        void SessionResumed();
        /// After this host has started: the instances that were running when
        /// Windows shut down and should start again, started.
        void RestartAfterReboot();
        void SetRestartAfterReboot(std::wstring const& id, bool restart);

        /// Nothing, or why it could not be made. On success, id is the new
        /// instance's.
        std::optional<std::wstring> Create(std::wstring const& name, std::wstring const& folder, std::wstring& id);
        std::optional<std::wstring> Rename(std::wstring const& id, std::wstring const& name);
        /// Only a stopped instance.
        std::optional<std::wstring> Delete(std::wstring const& id);

        /// Starts one of the instance's taskbar apps in it: with a target, the
        /// folder VS Code or the folder view opens, or the Unity project.
        /// byUser: the user asked for it (not the AI, through the MCP server):
        /// its first window may take the foreground.
        void Launch(std::wstring const& id, size_t pin, std::wstring const& target = {}, bool reopening = false,
                    bool byUser = true);

        /// Starts a stopped instance again: reopens what was open when it
        /// stopped (DESIGN.md section 7).
        void Start(std::wstring const& id);

        /// The instance's taskbar: add a program or a shortcut, add Unity or
        /// the folder view ("unity", "folders"), remove a pin.
        std::optional<std::wstring> AddPin(std::wstring const& id, std::wstring const& path, std::wstring const& app);
        std::optional<std::wstring> RemovePin(std::wstring const& id, size_t pin);

        /// Asks the instance's windows to close, and ends what is left after
        /// a while (DESIGN.md section 7).
        void Stop(std::wstring const& id, bool saveScenes = false);

        /// Puts the instance aside and back: Pause hides its windows, holds
        /// its processes to 1% of the processor and hands their memory back
        /// to Windows; Resume lifts that (DESIGN.md section 7). Not frozen
        /// outright: a frozen app's windows would make anything that asks them
        /// something wait for ever - the user's own apps' broadcasts, UI
        /// Automation walking the desktop.
        void Pause(std::wstring const& id);
        void Resume(std::wstring const& id);

        /// The keeper hides or shows a paused instance's windows - before
        /// its apps freeze, after they thaw.
        std::function<void(std::wstring const&, bool)> PausedChanged;
        /// The keeper's windows of an instance, and where they are.
        std::function<std::vector<WindowPlace>(std::wstring const&)> PlacesOf;

        /// A window of the instance's appeared: if it is the main window of
        /// an app Start reopened, where it was in the view.
        std::optional<Core::Instances::Opened> PlaceFor(std::wstring const& id, DWORD processId, bool main);

        /// Looks at every instance's job again; raises Changed if anything
        /// moved. Called by the host's timer.
        void Refresh();

        /// test_start (DESIGN.md section 12): starts a program, a Unity player
        /// or a packaged app (path: its AppUserModelID) on the instance's test
        /// desktop, in its job. The run goes in its tests.json, where the MCP
        /// server finds it by request.
        void StartTest(std::wstring const& id, std::wstring const& request, std::wstring const& path,
                       std::wstring const& arguments);
        /// test_stop: ends one run, or all of them (run empty), at once.
        void StopTests(std::wstring const& id, std::wstring const& run = {});
        /// The instance's test desktop while it has one, else null.
        HDESK TestDesktop(std::wstring const& id) const;

    private:
        struct State
        {
            std::shared_ptr<Native::Job> Job;
            /// A job of its own for each packaged app the instance started: a
            /// packaged app is in a job of Windows' already, and a process in
            /// a job can only join one more that is empty (instance i1's are
            /// Local\Multivy.Instance.i1.1, .2, ...).
            std::vector<std::shared_ptr<Native::Job>> Extra;
            /// Windows of its apps Pause hid, besides those the keeper keeps
            /// (a tooltip left on screen, say).
            std::vector<HWND> HiddenAtPause;

            std::vector<DWORD> ProcessIds() const;
            bool Contains(DWORD processId) const;
            void Terminate() const;
            /// The processor cap of Pause on every job of the instance's; 0 lifts it.
            bool CapProcessor(unsigned rate) const;
            bool HasJob() const { return Job || !Extra.empty(); }
            size_t Processes{ 0 };
            bool Stopping{ false };
            int Launching{ 0 };
            bool operator==(State const& o) const
            {
                return Processes == o.Processes && Stopping == o.Stopping && Launching == o.Launching;
            }
        };

        /// A start the user made, watched for a while: it may hand itself to
        /// something outside the instance (DESIGN.md section 11).
        struct Watch
        {
            std::wstring Instance;
            std::wstring App;
            std::wstring Executable;
            DWORD ProcessId{ 0 };
            uint64_t ProcessStarted{ 0 };
            HANDLE Process{};
            /// When it was started: system time, and GetTickCount64.
            uint64_t At{ 0 };
            ULONGLONG Tick{ 0 };
            /// One of its windows is in the instance.
            bool Arrived{ false };
            bool Reported{ false };
            bool ExitChecked{ false };
            /// Its main window has appeared (and was put back where it was).
            bool Placed{ false };
        };

        /// How a stop is going: asked to close at Started, asked again on
        /// every other tick, the editor asked through its bridge at QuitAt.
        struct StopProgress
        {
            ULONGLONG Started{ 0 };
            ULONGLONG Grace{ 0 };
            bool Editor{ false };
            int Asks{ 0 };
            bool Waiting{ false };
            bool QuitAsked{ false };
            ULONGLONG QuitAt{ 0 };
        };

        void Save();
        std::shared_ptr<Native::Job> JobFor(std::wstring const& id);
        void StopStep(std::wstring const& id, StopProgress& progress);
        void FinishStop(std::wstring const& id);
        void CheckWatches();
        /// Notes where each app's main window is - and where the folder view
        /// has got to - in the reopen list.
        void CapturePlaces(std::wstring const& id);
        void BeginStop(std::wstring const& id);
        void ReportEscape(Watch& watch, std::wstring const& why, HWND window);
        bool ForgetClosed();

        /// An instance's test desktop and runs.
        struct Tests
        {
            HDESK Desktop{};
            Core::Instances::TestRuns Runs;
            /// The runs' processes, by run, until they end.
            std::map<std::wstring, HANDLE> Processes;
            /// Shown windows on the test desktop, at the last look.
            int Windows{ 0 };
        };
        std::map<std::wstring, Tests> m_tests;
        void SaveTests(std::wstring const& id);
        /// Ended runs noted, windows counted; true when anything changed.
        bool RefreshTests();
        /// The instance stopped: its runs are gone, its desktop closed.
        void EndTests(std::wstring const& id);
        void MuteTests();

        winrt::Windows::System::DispatcherQueue m_dispatcher;
        std::wstring m_path;
        Core::Instances::InstanceList m_list;
        std::map<std::wstring, State> m_states;
        std::map<std::wstring, winrt::Windows::System::DispatcherQueueTimer> m_stopTimers;
        std::map<DWORD, std::pair<uint64_t, std::wstring>> m_processes;
        std::vector<Watch> m_watches;
        /// Processes the host started outside every instance (Unity Hub): not
        /// an app's escape.
        std::set<DWORD> m_startedOutside;
        int m_refreshes{ 0 };
        bool m_sessionEnding{ false };
        /// Per instance, the reopen entries seen running (process id, start
        /// time): only those are forgotten when they go.
        std::map<std::wstring, std::set<std::pair<uint32_t, uint64_t>>> m_seenRunning;
        /// Reopen entries whose process has gone, since when (GetTickCount64):
        /// forgotten only once nothing has taken their place for a while.
        std::map<std::pair<uint32_t, uint64_t>, ULONGLONG> m_goneSince;
    };
}
