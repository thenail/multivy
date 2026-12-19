#include "pch.h"
#include "Instances.h"
#include "Native/Audio.h"
#include "Native/Launcher.h"
#include "Native/Packaged.h"
#include "Native/Pins.h"
#include "Native/Programs.h"
#include "Native/Shell.h"
#include "Native/TestDesktop.h"
#include "Native/UnityBridge.h"
#include "Native/UnityHub.h"
#include "Native/Windows.h"
#include "Paths.h"
#include "Trace.h"

#include <ShlObj.h>

namespace Multivy
{
    namespace
    {
        /// How long the apps get to close themselves before the rest is ended.
        constexpr ULONGLONG StopGrace = 10000;
        /// A paused instance's share of the processor, in hundredths of a
        /// percent.
        constexpr unsigned PausedProcessorRate = 100;
        constexpr ULONGLONG EditorStopGrace = 60000;
        /// After the editor was asked through its bridge to quit.
        constexpr ULONGLONG EditorQuitGrace = 20000;
        constexpr auto StopTick = std::chrono::seconds(5);

        /// A Unity Editor among the processes.
        bool HasEditor(Native::Job const& job)
        {
            for (auto pid : job.ProcessIds())
            {
                auto exe = Native::Windows::ExecutableOf(pid);
                if (exe.size() >= 10 && _wcsicmp(exe.c_str() + exe.size() - 10, L"\\Unity.exe") == 0) return true;
            }
            return false;
        }

        /// How long after a start a window outside every instance may be the
        /// app's escape, in milliseconds.
        constexpr ULONGLONG EscapeWindow = 20000;

        uint64_t FileTimeNow()
        {
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            return (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
        }

        std::wstring FileName(std::wstring const& path)
        {
            return path.substr(path.find_last_of(L"\\/") + 1);
        }

        /// A shown window of one of these processes, the one to bring in.
        HWND WindowOf(std::vector<DWORD> const& processes)
        {
            struct Search
            {
                std::vector<DWORD> const* Processes;
                HWND Found;
            } search{ &processes, nullptr };
            EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
            {
                auto s = reinterpret_cast<Search*>(context);
                auto pid = Native::Windows::ProcessOf(hwnd);
                if (std::find(s->Processes->begin(), s->Processes->end(), pid) == s->Processes->end() ||
                    !IsWindowVisible(hwnd) || !Native::Windows::IsPlaceable(hwnd))
                    return TRUE;
                s->Found = hwnd;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&search));
            return search.Found;
        }

        /// The name of an instance's job: its id, after the realm (a test
        /// run's instances never share a job with the user's).
        std::wstring JobKey(std::wstring const& id)
        {
            return Native::Shell::Realm() + id;
        }

        std::wstring KnownFolder(KNOWNFOLDERID const& id)
        {
            PWSTR path = nullptr;
            std::wstring result;
            if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &path))) result = path;
            CoTaskMemFree(path);
            return result;
        }

        /// Where the folder view opens for an instance without a folder.
        std::wstring Home()
        {
            return KnownFolder(FOLDERID_Profile);
        }

        /// An app in the reopen list still runs: the same process, by id
        /// and start time.
        bool Alive(Core::Instances::Opened const& opened)
        {
            return opened.Process && opened.Started && Native::Windows::IsRunning(opened.Process, opened.Started);
        }

        /// A new VS Code profile gets the user's settings, keybindings and
        /// snippets - once: after that it is the instance's own.
        void CopyVsCodeSettings(std::wstring const& from, std::wstring const& to)
        {
            if (from.empty() || GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES) return;
            if (GetFileAttributesW(from.c_str()) == INVALID_FILE_ATTRIBUTES) return;
            SHCreateDirectoryExW(nullptr, to.c_str(), nullptr);
            int copied = 0;
            for (auto file : { L"\\settings.json", L"\\keybindings.json" })
                copied += CopyFileW((from + file).c_str(), (to + file).c_str(), TRUE) ? 1 : 0;

            WIN32_FIND_DATAW found{};
            HANDLE search = FindFirstFileW((from + L"\\snippets\\*").c_str(), &found);
            if (search != INVALID_HANDLE_VALUE)
            {
                CreateDirectoryW((to + L"\\snippets").c_str(), nullptr);
                do
                {
                    if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    std::wstring name = found.cFileName;
                    copied += CopyFileW((from + L"\\snippets\\" + name).c_str(), (to + L"\\snippets\\" + name).c_str(), TRUE) ? 1 : 0;
                } while (FindNextFileW(search, &found));
                FindClose(search);
            }
            Trace::Log(L"instances: VS Code settings copied into the new profile (" + std::to_wstring(copied) + L" files)");
        }

        /// The visible top-level windows of these processes.
        std::vector<HWND> VisibleWindowsOf(std::vector<DWORD> const& processes)
        {
            struct Search
            {
                std::set<DWORD> Processes;
                std::vector<HWND> Found;
            } search{ { processes.begin(), processes.end() }, {} };

            EnumWindows([](HWND hwnd, LPARAM context) -> BOOL
            {
                auto s = reinterpret_cast<Search*>(context);
                DWORD pid = 0;
                GetWindowThreadProcessId(hwnd, &pid);
                if (s->Processes.contains(pid) && IsWindowVisible(hwnd)) s->Found.push_back(hwnd);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&search));
            return search.Found;
        }
    }

    Instances::Instances(winrt::Windows::System::DispatcherQueue const& dispatcher) : m_dispatcher(dispatcher)
    {
        m_path = Core::Paths::DataDirectory() + L"\\instances.json";
        m_list = Core::Instances::InstanceList::Load(m_path);

        // Pins kept before Multivy knew their AppUserModelID - File
        // Explorer's has nothing else to tell it by - and Hub's, which shows
        // as Unity.
        bool updated = false;
        for (auto& instance : m_list.Items)
            for (auto& pin : instance.Taskbar)
            {
                auto before = pin;
                if (pin.AppId.empty() && !pin.Shortcut.empty() &&
                    GetFileAttributesW(pin.Shortcut.c_str()) != INVALID_FILE_ATTRIBUTES)
                    pin.AppId = Native::Pins::AppIdOf(pin.Shortcut);
                pin = Core::Instances::Normalized(pin);
                updated |= !(pin == before);
            }
        if (updated) Save();

        // Instances still running from a host before this one: their jobs
        // are still there, by name.
        for (auto const& instance : m_list.Items)
        {
            if (Native::Job::Exists(JobKey(instance.Id)))
                m_states[instance.Id].Job = std::make_shared<Native::Job>(JobKey(instance.Id));
            for (int n = 1; n <= 64; ++n)
            {
                auto key = JobKey(instance.Id) + L"." + std::to_wstring(n);
                if (Native::Job::Exists(key)) m_states[instance.Id].Extra.push_back(std::make_shared<Native::Job>(key));
            }

            // Its test runs, still going on its test desktop.
            auto runs = Core::Instances::TestRuns::Load(Core::Instances::TestRunsPath(Core::Paths::DataDirectory(), instance.Id));
            if (runs.Items.empty() || !m_states.contains(instance.Id) || !m_states[instance.Id].HasJob()) continue;
            auto& tests = m_tests[instance.Id];
            tests.Runs = runs;
            tests.Desktop = Native::TestDesktop::Create(instance.Id);
            for (auto& run : tests.Runs.Items)
            {
                if (run.Ended || !run.Process) continue;
                HANDLE process = Native::Windows::IsRunning(run.Process, run.Started)
                                     ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                                                   FALSE, run.Process)
                                     : nullptr;
                if (process) tests.Processes[run.Id] = process;
                else run.Ended = true;
            }
        }
        Refresh();
        Trace::Log(L"instances: " + std::to_wstring(m_list.Items.size()) + L" loaded");
    }

    void Instances::Save()
    {
        if (!m_list.Save(m_path)) Trace::Log(L"instances: could not save " + m_path);
    }

    Core::Json::Value Instances::ToJson() const
    {
        auto list = Core::Json::Value::MakeArray();
        for (auto const& instance : m_list.Items)
        {
            auto o = instance.ToJson();
            auto found = m_states.find(instance.Id);
            State state = found == m_states.end() ? State{} : found->second;
            o.Set(L"processes", static_cast<double>(state.Processes));
            o.Set(L"running", state.Processes > 0);
            o.Set(L"stopping", state.Stopping);
            o.Set(L"launching", state.Launching > 0);
            if (WindowsOf) o.Set(L"windows", WindowsOf(instance.Id));
            // Its test desktop: what the Tests panel shows (DESIGN.md section 12).
            if (auto tests = m_tests.find(instance.Id); tests != m_tests.end())
            {
                o.Set(L"testWindows", tests->second.Windows);
                o.Set(L"testRuns", static_cast<double>(std::count_if(tests->second.Runs.Items.begin(),
                                                                     tests->second.Runs.Items.end(),
                                                                     [](auto const& r) { return !r.Ended && r.Error.empty(); })));
            }
            if (NeedsAttention) o.Set(L"attention", NeedsAttention(instance.Id));
            list.Append(o);
        }
        return list;
    }

    std::optional<std::wstring> Instances::Create(std::wstring const& name, std::wstring const& folder, std::wstring& id)
    {
        if (auto problem = Core::Instances::NameProblem(m_list.Items, name)) return problem;
        auto trimmed = Core::Instances::Trimmed(folder);
        if (!trimmed.empty() && !(GetFileAttributesW(trimmed.c_str()) & FILE_ATTRIBUTE_DIRECTORY))
            return L"That folder doesn't exist.";

        auto& instance = m_list.Add(name, trimmed, Native::Pins::Read());
        id = instance.Id;
        Save();
        Trace::Log(L"instances: created " + id + L" with " + std::to_wstring(instance.Taskbar.size()) + L" pins");
        if (Changed) Changed();
        return std::nullopt;
    }

    std::optional<std::wstring> Instances::Rename(std::wstring const& id, std::wstring const& name)
    {
        auto instance = m_list.Find(id);
        if (!instance) return L"That instance is gone.";
        if (auto problem = Core::Instances::NameProblem(m_list.Items, name, id)) return problem;
        instance->Name = Core::Instances::Trimmed(name);
        Save();
        if (Changed) Changed();
        return std::nullopt;
    }

    std::optional<std::wstring> Instances::Delete(std::wstring const& id)
    {
        if (auto state = m_states.find(id); state != m_states.end() && state->second.Processes > 0)
            return L"Stop the instance first.";
        if (!m_list.Remove(id)) return L"That instance is gone.";
        m_states.erase(id);
        Save();
        Trace::Log(L"instances: deleted " + id);
        if (Changed) Changed();
        return std::nullopt;
    }

    std::vector<DWORD> Instances::State::ProcessIds() const
    {
        std::vector<DWORD> pids = Job ? Job->ProcessIds() : std::vector<DWORD>{};
        for (auto const& extra : Extra)
            for (auto pid : extra->ProcessIds())
                if (std::find(pids.begin(), pids.end(), pid) == pids.end()) pids.push_back(pid);
        return pids;
    }

    bool Instances::State::Contains(DWORD processId) const
    {
        if (Job && Job->Contains(processId)) return true;
        return std::any_of(Extra.begin(), Extra.end(), [&](auto const& extra) { return extra->Contains(processId); });
    }

    void Instances::State::Terminate() const
    {
        if (Job) Job->Terminate();
        for (auto const& extra : Extra) extra->Terminate();
    }

    bool Instances::State::CapProcessor(unsigned rate) const
    {
        bool ok = !Job || Job->CapProcessor(rate);
        for (auto const& extra : Extra) ok &= extra->CapProcessor(rate);
        return ok;
    }

    std::shared_ptr<Native::Job> Instances::JobFor(std::wstring const& id)
    {
        auto& state = m_states[id];
        if (!state.Job) state.Job = std::make_shared<Native::Job>(JobKey(id));
        return state.Job;
    }

    void Instances::Launch(std::wstring const& id, size_t pinIndex, std::wstring const& target, bool reopening, bool byUser)
    {
        using Core::Instances::App;
        auto instance = m_list.Find(id);
        if (!instance || pinIndex >= instance->Taskbar.size()) return;
        auto pin = instance->Taskbar[pinIndex];
        auto app = Core::Instances::AppOf(pin);
        auto fail = [&](std::wstring const& why)
        {
            Trace::Log(L"instances: " + pin.Name + L" not started in " + id + L": " + why);
            if (LaunchFailed) LaunchFailed(id, pin.Name, why);
        };

        Core::Instances::LaunchContext context{ Core::Paths::DataDirectory(), Native::Shell::ExecutablePath(), L"", Home() };
        context.Reopening = reopening;
        if (app == App::Program)
        {
            context.Console = Native::Programs::IsConsole(pin.Path);
            context.ConsoleHost = Native::Programs::ConsoleHost();
            context.Electron = Native::Programs::IsElectron(pin.Path);
        }
        if (app == App::Unity)
        {
            // The editor the project was made with, as Hub would pick it.
            if (target.empty()) return fail(L"Pick a project.");
            if (!Native::UnityHub::IsProject(target)) return fail(target + L" isn't a Unity project.");
            auto editor = Native::UnityHub::EditorFor(target);
            if (editor.Path.empty())
                return fail(L"It needs Unity " + editor.Version + L", which isn't installed. Install it from Unity Hub.");
            context.UnityEditor = editor.Path;
        }

        auto launch = Core::Instances::LaunchFor(pin, *instance, context, target);
        if (!launch) return fail(L"It can't run in an instance.");

        auto job = JobFor(id);
        if (!job->Valid()) return fail(L"The instance's job could not be made.");

        // VS Code's profile starts with the user's own settings, keys and
        // snippets (DESIGN.md section 11).
        std::wstring settingsFrom, settingsTo;
        if (app == App::VsCode)
        {
            settingsFrom = Core::Instances::VsCodeUserDirectory(pin.Path, KnownFolder(FOLDERID_RoamingAppData));
            settingsTo = Core::Instances::InstanceDirectory(*instance, context.DataDirectory) + L"\\vscode\\User";
        }
        // The editor starts Unity Hub for its licence if Hub isn't running,
        // and Hub started inside the instance would stay there - and take
        // over the user's own next start of Hub. Started outside, it is the
        // user's (DESIGN.md section 19, R5).
        std::wstring hub = app == App::Unity && !Native::UnityHub::HubRunning() ? Native::UnityHub::HubExecutable() : L"";

        ++m_states[id].Launching;
        if (Changed) Changed();
        Trace::Log(L"instances: launching " + pin.Name + L" in " + id + L": " +
                   (launch->AppUserModelId.empty() ? launch->CommandLine : L"the packaged app " + launch->AppUserModelId));

        auto launchedAt = FileTimeNow();
        auto launchedTick = GetTickCount64();

        // A packaged app goes in an empty job of its own, kept with the
        // instance's (State::Extra).
        std::wstring extraKey;
        if (!launch->AppUserModelId.empty())
        {
            for (int n = 1; n <= 64 && extraKey.empty(); ++n)
            {
                auto key = JobKey(id) + L"." + std::to_wstring(n);
                if (!Native::Job::Exists(key)) extraKey = key;
            }
            if (extraKey.empty()) return fail(L"The instance has too many Store apps open.");
            m_states[id].Extra.push_back(std::make_shared<Native::Job>(extraKey));
        }
        std::thread([this, id, name = pin.Name, app, launch = *launch, job, settingsFrom, settingsTo, hub, launchedAt,
                     launchedTick, extraKey, byUser, dispatcher = m_dispatcher]
        {
            if (!settingsTo.empty()) CopyVsCodeSettings(settingsFrom, settingsTo);
            if (!launch.Profile.empty())
            {
                SHCreateDirectoryExW(nullptr, launch.Profile.c_str(), nullptr);
                // Firefox: its last session comes back each time it starts.
                if (app == Core::Instances::App::Firefox)
                {
                    auto prefs = launch.Profile + L"\\user.js";
                    HANDLE file = CreateFileW(prefs.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (file != INVALID_HANDLE_VALUE)
                    {
                        static char const text[] = "user_pref(\"browser.startup.page\", 3);\r\n";
                        DWORD written = 0;
                        WriteFile(file, text, sizeof(text) - 1, &written, nullptr);
                        CloseHandle(file);
                    }
                }
            }
            DWORD hubProcess = 0;
            if (!hub.empty())
            {
                auto started = Native::LaunchOutside(Core::Instances::QuoteArgument(hub) + L" -- --silent", L"");
                if (started.Process) CloseHandle(started.Process);
                hubProcess = started.ProcessId;
                Trace::Log(L"instances: Unity Hub wasn't running - started it outside the instance (" +
                           (started.Ok ? L"pid " + std::to_wstring(started.ProcessId) : started.Error) + L")");
            }
            auto result = launch.AppUserModelId.empty()
                              ? Native::LaunchInJob(launch.CommandLine, launch.WorkingDirectory, *job)
                              : Native::Packaged::Activate(launch.AppUserModelId, extraKey, Native::Shell::ExecutablePath());
            dispatcher.TryEnqueue([this, id, name, app, target = launch.Target, result, hubProcess, launchedAt, launchedTick, extraKey, byUser]
            {
                if (hubProcess) m_startedOutside.insert(hubProcess);
                if (auto state = m_states.find(id); state != m_states.end()) --state->second.Launching;
                if (result.Ok)
                {
                    // The user asked for it: it may come to the front. Not
                    // what the AI starts.
                    if (byUser)
                    {
                        if (Launched) Launched(id);
                        AllowSetForegroundWindow(result.ProcessId);
                    }
                    Trace::Log(L"instances: " + name + L" started in " + id + L" (pid " +
                               std::to_wstring(result.ProcessId) + L")");

                    auto started = Native::Windows::StartTimeOf(result.ProcessId);
                    bool packagedOutside = !extraKey.empty() && !result.Outside &&
                                           !(m_states.contains(id) && m_states[id].Contains(result.ProcessId));
                    if (packagedOutside)
                    {
                        // Windows started it, but it didn't go into the instance.
                        if (result.Process) CloseHandle(result.Process);
                        Trace::Log(L"instances: " + name + L" (pid " + std::to_wstring(result.ProcessId) +
                                   L") didn't go into " + id);
                        if (Escaped)
                            Escaped(id, name, L"Windows started it, but it couldn't be put in the instance, so it runs "
                                              L"outside it. You can bring its window in.",
                                    nullptr);
                    }
                    else if (result.Outside)
                    {
                        // A classic UWP app: Windows wouldn't start it for the instance.
                        if (result.Process) CloseHandle(result.Process);
                        Trace::Log(L"instances: " + name + L" is a UWP app - it runs outside " + id);
                        if (Escaped)
                            Escaped(id, name,
                                    L"It's a UWP app: Windows runs its window in a process it shares between them, "
                                    L"outside every instance. Your own Store and WinUI apps (packaged desktop apps) "
                                    L"run in the instance.",
                                    nullptr);
                    }
                    else
                    {
                        if (auto instance = m_list.Find(id))
                        {
                            Core::Instances::Opened opened{ name, target, result.ProcessId, started };
                            opened.Program = Native::Windows::ExecutableOf(result.ProcessId);
                            Core::Instances::Remember(*instance, opened, Alive);
                            m_seenRunning[id].insert({ result.ProcessId, started });
                            Save();
                        }
                        // Any app may hand its start to something outside
                        // the instance: watched for a while (DESIGN.md
                        // section 11).
                        Watch watch;
                        watch.Instance = id;
                        watch.App = name;
                        watch.Executable = Native::Windows::ExecutableOf(result.ProcessId);
                        watch.ProcessId = result.ProcessId;
                        watch.ProcessStarted = started;
                        watch.Process = result.Process;
                        watch.At = launchedAt;
                        watch.Tick = launchedTick;
                        m_watches.push_back(std::move(watch));
                        (void)app;
                    }
                }
                else
                {
                    Trace::Log(L"instances: " + name + L" failed in " + id + L": " + result.Error);
                    if (LaunchFailed) LaunchFailed(id, name, result.Error);
                }
                Refresh();
                if (Changed) Changed();
            });
        }).detach();
    }

    void Instances::Start(std::wstring const& id)
    {
        auto instance = m_list.Find(id);
        if (!instance) return;
        if (auto state = m_states.find(id); state != m_states.end() && (state->second.Processes > 0 || state->second.Launching))
            return;

        auto reopen = instance->Reopen;
        Trace::Log(L"instances: starting " + id + L", reopening " + std::to_wstring(reopen.size()));
        for (auto const& opened : reopen)
        {
            auto const& pins = instance->Taskbar;
            auto pin = std::find_if(pins.begin(), pins.end(),
                                    [&](auto const& p) { return _wcsicmp(p.Name.c_str(), opened.Pin.c_str()) == 0; });
            if (pin == pins.end())
            {
                Trace::Log(L"instances: " + opened.Pin + L" is no longer on " + id + L"'s taskbar");
                continue;
            }
            Launch(id, static_cast<size_t>(pin - pins.begin()), opened.Target, true);
        }
    }

    std::optional<std::wstring> Instances::AddPin(std::wstring const& id, std::wstring const& path, std::wstring const& app)
    {
        auto instance = m_list.Find(id);
        if (!instance) return L"That instance is gone.";

        std::optional<Core::Instances::Pin> pin;
        if (app == L"unity")
        {
            pin = Native::Pins::Unity();
            if (!pin) return L"Unity Hub isn't installed.";
        }
        else if (app == L"folders")
        {
            pin = Native::Pins::Folders();
        }
        else if (app == L"packaged")
        {
            // path: the app's AppUserModelID; its name as Start shows it.
            for (auto const& store : Native::Programs::StoreApps())
                if (store.AppUserModelId == path)
                {
                    Core::Instances::Pin packaged;
                    packaged.Name = store.Name;
                    packaged.AppId = store.AppUserModelId;
                    pin = packaged;
                    break;
                }
            if (!pin) return L"That app isn't installed.";
        }
        else
        {
            pin = Native::Pins::FromFile(path);
            if (!pin) return L"That isn't a program, or a shortcut to one.";
        }

        auto kind = Core::Instances::AppOf(*pin);
        for (auto const& existing : instance->Taskbar)
        {
            bool same = kind == Core::Instances::App::Packaged ? existing.AppId == pin->AppId
                        : kind == Core::Instances::App::Program || kind == Core::Instances::App::Browser ||
                                  kind == Core::Instances::App::Firefox
                            ? _wcsicmp(existing.Path.c_str(), pin->Path.c_str()) == 0 && existing.Arguments == pin->Arguments
                            : Core::Instances::AppOf(existing) == kind;
            if (same) return existing.Name + L" is on the taskbar already.";
        }

        instance->Taskbar.push_back(*pin);
        Save();
        Trace::Log(L"instances: " + pin->Name + L" added to " + id + L"'s taskbar");
        if (Changed) Changed();
        return std::nullopt;
    }

    std::optional<std::wstring> Instances::RemovePin(std::wstring const& id, size_t pin)
    {
        auto instance = m_list.Find(id);
        if (!instance) return L"That instance is gone.";
        if (pin >= instance->Taskbar.size()) return L"That app is gone.";
        Trace::Log(L"instances: " + instance->Taskbar[pin].Name + L" removed from " + id + L"'s taskbar");
        instance->Taskbar.erase(instance->Taskbar.begin() + static_cast<ptrdiff_t>(pin));
        Save();
        if (Changed) Changed();
        return std::nullopt;
    }

    bool Instances::IsRunning(std::wstring const& id) const
    {
        auto state = m_states.find(id);
        return state != m_states.end() && (state->second.Processes > 0 || state->second.Launching);
    }

    void Instances::ReportEscape(Watch& watch, std::wstring const& why, HWND window)
    {
        watch.Reported = true;
        Trace::Log(L"instances: " + watch.App + L" opened outside " + watch.Instance + L": " + why);
        // Nothing of it is open in the instance to reopen.
        if (auto instance = m_list.Find(watch.Instance))
            if (std::erase_if(instance->Reopen, [&](auto const& o)
                              { return o.Process == watch.ProcessId && o.Started == watch.ProcessStarted; }) > 0)
            {
                Save();
                if (Changed) Changed();
            }
        if (Escaped) Escaped(watch.Instance, watch.App, why, window);
    }

    std::optional<Core::Instances::Opened> Instances::PlaceFor(std::wstring const& id, DWORD processId, bool main)
    {
        if (!main) return std::nullopt;
        for (auto& watch : m_watches)
        {
            if (watch.Instance != id || watch.Placed) continue;
            DWORD pid = processId;
            bool ours = false;
            for (int depth = 0; depth < 6 && pid && !ours; ++depth)
            {
                ours = pid == watch.ProcessId;
                pid = Native::Programs::ParentOf(pid);
            }
            if (!ours) continue;
            watch.Placed = true;
            if (auto instance = m_list.Find(id))
                for (auto const& opened : instance->Reopen)
                    if (opened.Process == watch.ProcessId && opened.Started == watch.ProcessStarted && opened.Placed)
                    {
                        Trace::Log(L"instances: " + watch.App + L"'s window back where it was in " + id);
                        return opened;
                    }
            return std::nullopt;
        }
        return std::nullopt;
    }

    void Instances::CapturePlaces(std::wstring const& id)
    {
        auto instance = m_list.Find(id);
        if (!instance || !PlacesOf || instance->Paused || instance->Reopen.empty()) return;
        auto places = PlacesOf(id);
        if (places.empty()) return;
        auto parents = Native::Programs::Parents();
        auto from = [&](DWORD pid, DWORD ancestor)
        {
            for (int depth = 0; depth < 8 && pid; ++depth)
            {
                if (pid == ancestor) return true;
                auto parent = parents.find(pid);
                pid = parent == parents.end() ? 0 : parent->second;
            }
            return false;
        };

        bool changed = false;
        for (auto& opened : instance->Reopen)
        {
            if (!Alive(opened)) continue;
            WindowPlace const* best = nullptr;
            for (auto const& place : places)
                if (place.Main && from(place.Process, opened.Process) &&
                    (!best || place.Relative.Width() * place.Relative.Height() > best->Relative.Width() * best->Relative.Height()))
                    best = &place;
            if (!best) continue;
            auto before = opened;
            opened.Placed = true;
            opened.Fills = best->Fills;
            opened.Place = best->Relative;
            // The folder view: where the user has browsed to.
            if (Native::Windows::ClassOf(best->Hwnd) == L"Multivy.FolderView")
            {
                auto folder = Native::Windows::FolderViewPath(best->Hwnd);
                if (!folder.empty()) opened.Target = folder;
            }
            changed |= !(before == opened);
        }
        if (changed) Save();
    }

    void Instances::Pause(std::wstring const& id)
    {
        auto instance = m_list.Find(id);
        auto state = m_states.find(id);
        if (!instance || instance->Paused || state == m_states.end() || state->second.Processes == 0 || state->second.Stopping)
            return;
        CapturePlaces(id);
        // Its windows go: the keeper's, and the rest - a tooltip or a menu
        // that was up.
        if (PausedChanged) PausedChanged(id, true);
        auto pids = state->second.ProcessIds();
        auto& hidden = state->second.HiddenAtPause;
        hidden.clear();
        for (auto hwnd : VisibleWindowsOf(pids))
        {
            ShowWindow(hwnd, SW_HIDE);
            hidden.push_back(hwnd);
        }
        // Then 1% of the processor, and its memory handed back to Windows.
        bool capped = state->second.CapProcessor(PausedProcessorRate);
        for (auto pid : pids) Native::Programs::Trim(pid);
        size_t frozen = capped ? pids.size() : 0;
        instance->Paused = true;
        Save();
        Trace::Log(L"instances: paused " + id + L" (" + std::to_wstring(frozen) + L" of " + std::to_wstring(pids.size()) +
                   L" processes held to 1% of the processor)");
        if (Changed) Changed();
    }

    void Instances::Resume(std::wstring const& id)
    {
        auto instance = m_list.Find(id);
        if (!instance || !instance->Paused) return;
        if (auto state = m_states.find(id); state != m_states.end())
        {
            state->second.CapProcessor(0);
            // What Pause hid besides the kept windows comes back - but not a
            // tooltip, a menu or a shadow from that moment, long stale.
            static wchar_t const* const transient[] = { L"tooltips_class32", L"SysShadow", L"#32768", L"ComboLBox",
                                                        L"DropDown", L"Xaml_WindowedPopupClass" };
            for (auto hwnd : state->second.HiddenAtPause)
            {
                if (!IsWindow(hwnd) || IsWindowVisible(hwnd)) continue;
                auto cls = Native::Windows::ClassOf(hwnd);
                if (std::any_of(std::begin(transient), std::end(transient), [&](wchar_t const* t) { return cls == t; }))
                    continue;
                ShowWindow(hwnd, SW_SHOWNA);
            }
            state->second.HiddenAtPause.clear();
        }
        instance->Paused = false;
        Save();
        // Shown once they run again.
        if (PausedChanged) PausedChanged(id, false);
        Trace::Log(L"instances: resumed " + id);
        if (Changed) Changed();
    }

    void Instances::OnInstanceWindow(std::wstring const& id, DWORD processId)
    {
        // Its own process, or one it started.
        for (auto& watch : m_watches)
        {
            if (watch.Instance != id || watch.Arrived) continue;
            DWORD pid = processId;
            for (int depth = 0; depth < 6 && pid; ++depth)
            {
                if (pid == watch.ProcessId)
                {
                    watch.Arrived = true;
                    break;
                }
                pid = Native::Programs::ParentOf(pid);
            }
        }
    }

    void Instances::OnOutsideWindow(HWND hwnd, ULONGLONG clickedElsewhereAt)
    {
        if (m_watches.empty() || Native::Windows::IsShell(hwnd) || !Native::Windows::IsPlaceable(hwnd)) return;
        auto pid = Native::Windows::ProcessOf(hwnd);
        if (m_startedOutside.contains(pid)) return;
        auto exe = Native::Windows::ExecutableOf(pid);
        // Multivy's own windows.
        if (_wcsicmp(exe.c_str(), Native::Shell::ExecutablePath().c_str()) == 0) return;
        auto now = GetTickCount64();

        for (auto& watch : m_watches)
        {
            if (watch.Reported || watch.Arrived || now > watch.Tick + EscapeWindow) continue;
            // The user went to another app meanwhile: what opens there is theirs.
            if (clickedElsewhereAt > watch.Tick) continue;

            bool sameProgram = !watch.Executable.empty() && _wcsicmp(exe.c_str(), watch.Executable.c_str()) == 0;
            bool newer = Native::Windows::StartTimeOf(pid) >= watch.At;
            bool launcherGone = !watch.Process || WaitForSingleObject(watch.Process, 0) == WAIT_OBJECT_0;
            if (!sameProgram && !newer && !launcherGone) continue;

            std::wstring why;
            if (sameProgram)
                why = L"It's already running outside this instance, so the start went to that copy. Close it there to "
                      L"run it in here, or bring its window in.";
            else if (Native::Programs::IsPackaged(pid))
                why = L"It handed the start to " + FileName(exe) + L", a Store app, which Windows ran outside the "
                      L"instance. Pin the Store app itself instead (+ → A Store app), or bring its window in.";
            else
                why = L"It handed the start to " + FileName(exe) + L", which runs outside this instance. You can bring "
                      L"its window in.";
            ReportEscape(watch, why, hwnd);
            return;
        }
    }

    void Instances::CheckWatches()
    {
        auto now = GetTickCount64();
        for (auto& watch : m_watches)
        {
            if (watch.Reported || watch.Arrived || watch.ExitChecked || !watch.Process) continue;
            if (WaitForSingleObject(watch.Process, 0) != WAIT_OBJECT_0) continue;
            watch.ExitChecked = true;

            // Quit, leaving nothing behind in the instance, while the same
            // program runs outside it: the start went to that copy - which
            // may not show anything new when it gets it.
            // Left behind: a process the started one started (a launcher's
            // app) - not whatever else the instance's other apps started
            // meanwhile.
            bool leftSomething = false;
            if (auto state = m_states.find(watch.Instance); state != m_states.end())
            {
                auto parents = Native::Programs::Parents();
                for (auto pid : state->second.ProcessIds())
                {
                    auto parent = parents.find(pid);
                    leftSomething |= parent != parents.end() && parent->second == watch.ProcessId &&
                                     Native::Windows::StartTimeOf(pid) >= watch.At;
                }
            }
            if (leftSomething || watch.Executable.empty()) continue;
            std::vector<DWORD> outside;
            for (auto pid : Native::Windows::ProcessesRunning(watch.Executable))
                if (InstanceOf(pid).empty()) outside.push_back(pid);
            if (!outside.empty())
                ReportEscape(watch,
                             L"It's already running outside this instance, so the start went to that copy. Close it "
                             L"there to run it in here, or bring its window in.",
                             WindowOf(outside));
        }
        std::erase_if(m_watches, [&](Watch& watch)
        {
            if (now <= watch.Tick + EscapeWindow) return false;
            // Kept for putting its main window back, a few minutes at most.
            if (!watch.Placed && now <= watch.Tick + 300000) return false;
            if (watch.Process) CloseHandle(watch.Process);
            return true;
        });
    }

    void Instances::SessionEnding()
    {
        if (m_sessionEnding) return;
        m_sessionEnding = true;
        int running = 0;
        for (auto& instance : m_list.Items)
        {
            if (!IsRunning(instance.Id)) continue;
            ++running;
            Resume(instance.Id);
            CapturePlaces(instance.Id);
            if (auto again = m_list.Find(instance.Id)) again->WasRunning = true;
        }
        Save();
        Trace::Log(L"instances: Windows is shutting down - " + std::to_wstring(running) + L" instances running, kept to reopen");
    }

    void Instances::SessionResumed()
    {
        if (!m_sessionEnding) return;
        m_sessionEnding = false;
        for (auto& instance : m_list.Items) instance.WasRunning = false;
        Save();
        Trace::Log(L"instances: Windows didn't shut down");
    }

    void Instances::RestartAfterReboot()
    {
        bool any = false;
        for (auto& instance : m_list.Items)
        {
            if (!instance.WasRunning) continue;
            instance.WasRunning = false;
            any = true;
            if (instance.RestartAfterReboot && !IsRunning(instance.Id) && !instance.Reopen.empty())
            {
                Trace::Log(L"instances: starting " + instance.Id + L" again - it was running when Windows shut down");
                Start(instance.Id);
            }
        }
        if (any) Save();
    }

    void Instances::SetRestartAfterReboot(std::wstring const& id, bool restart)
    {
        auto instance = m_list.Find(id);
        if (!instance || instance->RestartAfterReboot == restart) return;
        instance->RestartAfterReboot = restart;
        Save();
        if (Changed) Changed();
    }

    bool Instances::ForgetClosed()
    {
        // Apps closing because Windows is shutting down weren't closed by
        // the user: they're kept, to reopen.
        if (m_sessionEnding) return false;
        // Only while the instance runs on: an app gone because the instance
        // stopped is one to reopen.
        bool changed = false;
        for (auto& instance : m_list.Items)
        {
            auto state = m_states.find(instance.Id);
            if (state == m_states.end() || state->second.Processes == 0 || state->second.Stopping ||
                state->second.Launching)
                continue;
            // Only what was seen running in this run of the instance: an
            // entry from an earlier run waits for Start, even if the user
            // has started another app in the instance meanwhile.
            auto& seen = m_seenRunning[instance.Id];

            // An app that handed over to another process of its own and quit
            // - a launcher (Edge, started some ways), a restart, a second
            // start passed to the first that was still closing (VS Code) -
            // is still open in it: the process of the same program with a
            // main window here that no other entry stands for. Not "a child
            // of the one that quit": that is often a helper (Chromium's,
            // Electron's), which goes too.
            std::map<unsigned long, unsigned long> parents;
            auto places = PlacesOf ? PlacesOf(instance.Id) : std::vector<WindowPlace>{};
            for (auto& opened : instance.Reopen)
            {
                if (Alive(opened) || !seen.contains({ opened.Process, opened.Started })) continue;
                auto program = opened.Program;
                if (program.empty())
                    for (auto const& pin : instance.Taskbar)
                        if (pin.Name == opened.Pin) program = pin.Path;
                auto name = program.substr(program.find_last_of(L"\\/") + 1);
                if (parents.empty()) parents = Native::Programs::Parents();
                DWORD heir = 0;
                uint64_t heirStarted = UINT64_MAX;
                bool heirIsChild = false;
                for (auto const& place : places)
                {
                    if (!place.Main || name.empty()) continue;
                    auto exe = Native::Windows::ExecutableOf(place.Process);
                    if (_wcsicmp(exe.substr(exe.find_last_of(L"\\/") + 1).c_str(), name.c_str()) != 0) continue;
                    if (std::any_of(instance.Reopen.begin(), instance.Reopen.end(),
                                    [&](auto const& other) { return other.Process == place.Process && Alive(other); }))
                        continue;
                    auto started = Native::Windows::StartTimeOf(place.Process);
                    auto parent = parents.find(place.Process);
                    bool child = parent != parents.end() && parent->second == opened.Process;
                    // Its own child first, then the earliest.
                    if (heir && (heirIsChild && !child || heirIsChild == child && started >= heirStarted)) continue;
                    heir = place.Process;
                    heirStarted = started;
                    heirIsChild = child;
                }
                if (!heir) continue;
                Trace::Log(L"instances: " + opened.Pin + L" in " + instance.Id + L" handed over to its process " +
                           std::to_wstring(heir) + L" - kept to reopen");
                m_goneSince.erase({ opened.Process, opened.Started });
                opened.Process = heir;
                opened.Started = heirStarted;
                seen.insert({ heir, heirStarted });
                changed = true;
            }

            // Gone for 10 s with nothing in its place: the user closed it.
            auto now = GetTickCount64();
            bool forgotten = Core::Instances::Forget(instance, [&](Core::Instances::Opened const& opened)
            {
                auto key = std::make_pair(opened.Process, opened.Started);
                if (Alive(opened))
                {
                    seen.insert(key);
                    return true;
                }
                if (!seen.contains(key)) return true;
                auto gone = m_goneSince.try_emplace(key, now).first;
                if (now - gone->second < 10000) return true;
                m_goneSince.erase(gone);
                return false;
            });
            if (forgotten)
            {
                Trace::Log(L"instances: " + instance.Id + L" will reopen: " + Core::Instances::ReopenText(instance));
                changed = true;
            }
        }
        if (changed) Save();
        return changed;
    }

    std::wstring Instances::InstanceOf(DWORD processId)
    {
        if (!processId) return {};
        auto start = Native::Windows::StartTimeOf(processId);
        if (auto found = m_processes.find(processId); found != m_processes.end() && found->second.first == start)
            return found->second.second;

        std::wstring instance;
        for (auto const& [id, state] : m_states)
            if (state.Contains(processId))
            {
                instance = id;
                break;
            }
        // A process in no instance yet may be one being started: not kept,
        // so it is asked again.
        if (!instance.empty()) m_processes.insert_or_assign(processId, std::make_pair(start, instance));
        return instance;
    }

    void Instances::Stop(std::wstring const& id, bool saveScenes)
    {
        auto found = m_states.find(id);
        if (found == m_states.end() || !found->second.HasJob() || found->second.Stopping) return;
        Resume(id);
        CapturePlaces(id);

        auto instance = m_list.Find(id);
        if (saveScenes && instance && found->second.Job && HasEditor(*found->second.Job))
        {
            // Saved through the editor bridge first, then stopped as usual.
            found->second.Stopping = true;
            if (Changed) Changed();
            std::thread([this, id, port = instance->EditorPort(), dispatcher = m_dispatcher]
            {
                bool saved = Native::UnityBridge::AskToSave(port);
                Trace::Log(L"instances: " + id + L"'s editor " + (saved ? L"saved its scenes" : L"didn't answer the save"));
                dispatcher.TryEnqueue([this, id]
                {
                    if (auto state = m_states.find(id); state != m_states.end()) state->second.Stopping = false;
                    BeginStop(id);
                });
            }).detach();
            return;
        }
        BeginStop(id);
    }

    void Instances::BeginStop(std::wstring const& id)
    {
        auto found = m_states.find(id);
        if (found == m_states.end() || !found->second.HasJob() || found->second.Stopping) return;
        auto& state = found->second;

        // Test runs end at once: nothing of the user's is in them.
        StopTests(id);

        // Not its dialogs: closing one is answering it ("Cancel"), and a
        // dialog standing in the way (unsaved changes, a Save As) is the
        // user's to answer (DESIGN.md section 7).
        auto windows = VisibleWindowsOf(state.ProcessIds());
        std::erase_if(windows, [](HWND hwnd) { return Native::Windows::IsDialog(hwnd); });
        Trace::Log(L"instances: stopping " + id + L", asking " + std::to_wstring(windows.size()) + L" windows to close");
        for (auto hwnd : windows) PostMessageW(hwnd, WM_CLOSE, 0, 0);
        state.Stopping = true;
        if (Changed) Changed();

        // The Unity Editor takes its time to close cleanly, and ended
        // halfway it offers to recover scene backups next time (DESIGN.md
        // section 7).
        bool editor = state.Job && HasEditor(*state.Job);
        auto progress = std::make_shared<StopProgress>();
        progress->Started = GetTickCount64();
        progress->Grace = editor ? EditorStopGrace : StopGrace;
        progress->Editor = editor;

        auto timer = m_dispatcher.CreateTimer();
        timer.Interval(StopTick);
        timer.IsRepeating(true);
        timer.Tick([this, id, progress](auto&&, auto&&) { StopStep(id, *progress); });
        timer.Start();
        m_stopTimers.insert_or_assign(id, timer);
    }

    void Instances::StopStep(std::wstring const& id, StopProgress& progress)
    {
        auto found = m_states.find(id);
        if (found == m_states.end() || !found->second.Stopping || !found->second.HasJob())
        {
            if (auto timer = m_stopTimers.find(id); timer != m_stopTimers.end())
            {
                timer->second.Stop();
                m_stopTimers.erase(timer);
            }
            return;
        }
        auto windows = VisibleWindowsOf(found->second.ProcessIds());
        bool dialog = std::any_of(windows.begin(), windows.end(), [](HWND hwnd) { return Native::Windows::IsDialog(hwnd); });
        auto elapsed = GetTickCount64() - progress.Started;

        // A dialog that stops an app closing (unsaved changes) is the user's
        // to answer, however long that takes: the instance needs attention
        // meanwhile. Nothing is ended under it.
        if (dialog)
        {
            if (!progress.Waiting) Trace::Log(L"instances: " + id + L" is waiting for an answer before it can stop");
            progress.Waiting = true;
            return;
        }
        progress.Waiting = false;

        if (elapsed < progress.Grace)
        {
            // Asked again now and then: an app still starting up - the Unity
            // Editor loading a project - lets the first request go by.
            if (++progress.Asks % 2 == 0)
                for (auto hwnd : windows) PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return;
        }

        // The editor didn't close: asked through its bridge, which quits it
        // cleanly, before anything is ended.
        if (progress.Editor && !progress.QuitAsked)
        {
            progress.QuitAsked = true;
            progress.QuitAt = GetTickCount64();
            auto instance = m_list.Find(id);
            int port = instance ? instance->EditorPort() : 0;
            std::thread([id, port]
            {
                bool taken = port && Native::UnityBridge::AskToQuit(port);
                Trace::Log(L"instances: " + id + L"'s editor " + (taken ? L"asked to quit through its bridge"
                                                                        : L"didn't answer on its bridge"));
            }).detach();
            return;
        }
        if (progress.QuitAsked && GetTickCount64() - progress.QuitAt < EditorQuitGrace) return;

        FinishStop(id);
    }

    void Instances::FinishStop(std::wstring const& id)
    {
        if (auto timer = m_stopTimers.find(id); timer != m_stopTimers.end())
        {
            timer->second.Stop();
            m_stopTimers.erase(timer);
        }
        auto found = m_states.find(id);
        if (found == m_states.end()) return;
        auto& state = found->second;
        if (!state.ProcessIds().empty())
        {
            Trace::Log(L"instances: " + id + L" still has processes after the grace period - ending them");
            state.Terminate();
        }
        state.Stopping = false;
        Refresh();
        if (Changed) Changed();
    }

    void Instances::Refresh()
    {
        CheckWatches();
        // Where the windows are, every 15 s: what Start puts back even when
        // the instance ended without a Stop (Windows shutting down).
        if (++m_refreshes % 15 == 0)
            for (auto const& instance : m_list.Items)
                if (IsRunning(instance.Id)) CapturePlaces(instance.Id);
        for (auto& instance : m_list.Items)
            if (instance.Paused && !IsRunning(instance.Id))
            {
                instance.Paused = false;
                Save();
            }
        bool changed = false;
        for (auto& [id, state] : m_states)
        {
            size_t processes = state.ProcessIds().size();
            // Stopped: its next run starts with nothing seen running.
            if (processes == 0 && !state.Launching) m_seenRunning.erase(id);
            if (processes != state.Processes)
            {
                state.Processes = processes;
                changed = true;
            }
            // Everything closed by itself: stopped, without waiting out the grace.
            if (processes == 0 && state.Stopping)
            {
                state.Stopping = false;
                if (auto timer = m_stopTimers.find(id); timer != m_stopTimers.end())
                {
                    timer->second.Stop();
                    m_stopTimers.erase(timer);
                }
                Trace::Log(L"instances: " + id + L" stopped");
                changed = true;
            }
            // Nothing left and nothing on its way: the job handle goes, and
            // with it - once no process holds a copy - the job.
            if (processes == 0 && !state.Launching && !state.Stopping && state.HasJob())
            {
                state.Job.reset();
                state.Extra.clear();
                changed = true;
            }
            if (processes == 0 && !state.Launching && m_tests.contains(id))
            {
                EndTests(id);
                changed = true;
            }
        }
        changed |= ForgetClosed();
        changed |= RefreshTests();
        if (m_refreshes % 2 == 0) MuteTests();
        if (changed && Changed) Changed();
    }

    // ------------------------------------------------------------ test runs

    HDESK Instances::TestDesktop(std::wstring const& id) const
    {
        auto found = m_tests.find(id);
        return found == m_tests.end() ? nullptr : found->second.Desktop;
    }

    void Instances::SaveTests(std::wstring const& id)
    {
        auto& tests = m_tests[id];
        tests.Runs.DropEnded(20);
        tests.Runs.Save(Core::Instances::TestRunsPath(Core::Paths::DataDirectory(), id));
    }

    void Instances::StartTest(std::wstring const& id, std::wstring const& request, std::wstring const& path,
                              std::wstring const& arguments)
    {
        using Kind = Core::Instances::TestRun::Kind;
        if (!m_list.Find(id)) return;
        auto& tests = m_tests[id];
        Core::Instances::TestRun run;
        run.Id = tests.Runs.NextId();
        run.Request = request;
        run.Path = path;
        run.Arguments = arguments;
        run.Name = FileName(path);
        bool packaged = path.find(L'!') != std::wstring::npos && path.find(L'\\') == std::wstring::npos;
        auto refuse = [&](std::wstring const& why)
        {
            run.Error = why;
            tests.Runs.Items.push_back(run);
            SaveTests(id);
            Trace::Log(L"instances: test run " + run.Id + L" in " + id + L" not started: " + why);
        };

        if (packaged)
        {
            run.What = Kind::Packaged;
            if (Native::Packaged::FullNameOf(path).empty()) return refuse(L"No packaged app " + path + L" is installed.");
            // Windows would hand the start to the copy already running - on
            // the user's desktop.
            auto family = path.substr(0, path.find(L'!'));
            if (!Native::Programs::ProcessesOfPackage(family).empty())
                return refuse(L"It's already running (perhaps the user's own copy). A packaged app runs once per user: "
                              L"close it first, or test an unpackaged build of it.");
        }
        else
        {
            if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
                return refuse(L"There's no program " + path + L".");
            if (Native::Programs::IsUnityPlayer(path))
            {
                run.What = Kind::Player;
                run.Port = tests.Runs.FreePort(Core::Instances::PlayerPortBase(Core::Instances::Instance::PortBase));
            }
        }

        if (!tests.Desktop) tests.Desktop = Native::TestDesktop::Create(id);
        if (!tests.Desktop) return refuse(L"Its test desktop could not be made (" + std::to_wstring(GetLastError()) + L").");
        auto job = JobFor(id);
        if (!job->Valid()) return refuse(L"The instance's job could not be made.");

        // A packaged app goes in an empty job of its own, as in Launch.
        std::wstring extraKey;
        if (packaged)
        {
            for (int n = 1; n <= 64 && extraKey.empty(); ++n)
            {
                auto key = JobKey(id) + L"." + std::to_wstring(n);
                if (!Native::Job::Exists(key)) extraKey = key;
            }
            if (extraKey.empty()) return refuse(L"The instance has too many packaged apps open.");
            m_states[id].Extra.push_back(std::make_shared<Native::Job>(extraKey));
        }

        // Kept at once, still without a process: its id and port are taken.
        tests.Runs.Items.push_back(run);
        SaveTests(id);
        ++m_states[id].Launching;
        auto command = Core::Instances::TestCommandLine(run);
        auto folder = packaged ? std::wstring() : path.substr(0, path.find_last_of(L"\\/"));
        auto desktop = Native::TestDesktop::Name(id);
        Trace::Log(L"instances: test run " + run.Id + L" in " + id + L" on " + desktop + L": " +
                   (packaged ? L"the packaged app " + path : command));
        if (Changed) Changed();

        std::thread([this, id, runId = run.Id, packaged, path, command, folder, desktop, job, extraKey,
                     dispatcher = m_dispatcher]
        {
            auto result = packaged ? Native::Packaged::Activate(path, extraKey, Native::Shell::ExecutablePath(), desktop)
                                   : Native::LaunchOnDesktop(command, folder, *job, desktop);
            dispatcher.TryEnqueue([this, id, runId, result]
            {
                if (auto state = m_states.find(id); state != m_states.end()) --state->second.Launching;
                auto& tests = m_tests[id];
                auto run = tests.Runs.Find(runId);
                if (!run) return;
                bool inside = result.Ok && !result.Outside && m_states.contains(id) && m_states[id].Contains(result.ProcessId);
                if (result.Ok && !inside)
                {
                    // Started, but not in the instance.
                    if (result.Process) CloseHandle(result.Process);
                    run->Error = L"Windows started it, but it didn't go into the instance.";
                }
                else if (!result.Ok)
                {
                    run->Error = result.Error.empty() ? std::wstring(L"It didn't start.") : result.Error;
                }
                else
                {
                    run->Process = result.ProcessId;
                    run->Started = Native::Windows::StartTimeOf(result.ProcessId);
                    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE,
                                                 FALSE, result.ProcessId);
                    if (result.Process) CloseHandle(result.Process);
                    if (process) tests.Processes[runId] = process;
                }
                Trace::Log(L"instances: test run " + runId + L" in " + id + L" " +
                           (run->Error.empty() ? L"started (pid " + std::to_wstring(run->Process) + L")" : L"failed: " + run->Error));
                SaveTests(id);
                Refresh();
                if (Changed) Changed();
            });
        }).detach();
    }

    void Instances::StopTests(std::wstring const& id, std::wstring const& runId)
    {
        auto found = m_tests.find(id);
        if (found == m_tests.end()) return;
        auto& tests = found->second;
        auto parents = Native::Programs::Parents();
        bool any = false;
        for (auto& run : tests.Runs.Items)
        {
            if ((!runId.empty() && run.Id != runId) || run.Ended || !run.Error.empty() || !run.Process) continue;
            auto handle = tests.Processes.find(run.Id);
            if (handle == tests.Processes.end()) continue;
            // It, and whatever it started that is in the instance.
            std::set<unsigned long> tree{ run.Process };
            for (bool grew = true; grew;)
            {
                grew = false;
                for (auto [pid, parent] : parents)
                    if (tree.contains(parent) && !tree.contains(pid)) grew = tree.insert(pid).second;
            }
            auto& state = m_states[id];
            for (auto pid : tree)
            {
                if (pid == run.Process || !state.Contains(pid)) continue;
                if (HANDLE child = OpenProcess(PROCESS_TERMINATE, FALSE, pid))
                {
                    TerminateProcess(child, 1);
                    CloseHandle(child);
                }
            }
            TerminateProcess(handle->second, 1);
            WaitForSingleObject(handle->second, 2000);
            DWORD code = 1;
            GetExitCodeProcess(handle->second, &code);
            CloseHandle(handle->second);
            tests.Processes.erase(handle);
            run.Ended = true;
            run.ExitCode = code;
            any = true;
            Trace::Log(L"instances: test run " + run.Id + L" in " + id + L" ended by test_stop");
        }
        if (any)
        {
            SaveTests(id);
            if (Changed) Changed();
        }
    }

    bool Instances::RefreshTests()
    {
        bool changed = false;
        for (auto& [id, tests] : m_tests)
        {
            bool saved = false;
            for (auto& run : tests.Runs.Items)
            {
                auto handle = tests.Processes.find(run.Id);
                if (handle == tests.Processes.end() || WaitForSingleObject(handle->second, 0) != WAIT_OBJECT_0) continue;
                DWORD code = 0;
                GetExitCodeProcess(handle->second, &code);
                CloseHandle(handle->second);
                tests.Processes.erase(handle);
                run.Ended = true;
                run.ExitCode = code;
                saved = true;
                Trace::Log(L"instances: test run " + run.Id + L" in " + id + L" ended (exit code " + std::to_wstring(code) + L")");
            }
            if (saved) SaveTests(id);
            int windows = static_cast<int>(Native::TestDesktop::Windows(tests.Desktop).size());
            if (windows != tests.Windows)
            {
                tests.Windows = windows;
                saved = true;
            }
            changed |= saved;
        }
        return changed;
    }

    void Instances::EndTests(std::wstring const& id)
    {
        auto found = m_tests.find(id);
        if (found == m_tests.end()) return;
        for (auto& [run, handle] : found->second.Processes) CloseHandle(handle);
        if (found->second.Desktop) CloseDesktop(found->second.Desktop);
        m_tests.erase(found);
        DeleteFileW(Core::Instances::TestRunsPath(Core::Paths::DataDirectory(), id).c_str());
        Trace::Log(L"instances: " + id + L"'s test runs are over; its test desktop let go");
    }

    void Instances::MuteTests()
    {
        std::set<unsigned long> runs;
        for (auto const& [id, tests] : m_tests)
            for (auto const& run : tests.Runs.Items)
                if (!run.Ended && run.Process) runs.insert(run.Process);
        if (runs.empty()) return;
        std::thread([runs]
        {
            // Their children too: a launcher's game, a browser's renderers.
            auto tree = runs;
            auto parents = Native::Programs::Parents();
            for (bool grew = true; grew;)
            {
                grew = false;
                for (auto [pid, parent] : parents)
                    if (tree.contains(parent) && !tree.contains(pid)) grew = tree.insert(pid).second;
            }
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            Native::Audio::Mute(tree);
            CoUninitialize();
        }).detach();
    }
}
