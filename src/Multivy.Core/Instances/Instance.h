#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "Json.h"
#include "Layout/Geometry.h"

/// Instances (DESIGN.md section 7): what the user creates in the main window,
/// kept in instances.json by the host, the file's only writer.
namespace Multivy::Core::Instances
{
    /// An app on an instance's taskbar: what a taskbar pin (a .lnk in the
    /// user's User Pinned\TaskBar folder) resolves to.
    struct Pin
    {
        std::wstring Name;
        /// The program; empty for a pin with no file behind it (File
        /// Explorer's, a Store app's), which cannot run in an instance yet.
        std::wstring Path;
        std::wstring Arguments;
        std::wstring WorkingDirectory;
        /// The .lnk it came from, for its icon.
        std::wstring Shortcut;
        /// The shortcut's AppUserModelID: what tells File Explorer's pin,
        /// which has no program, from a Store app's.
        std::wstring AppId;

        bool operator==(Pin const&) const = default;
        Json::Value ToJson() const;
        static Pin FromJson(Json::Value const& value);
    };

    /// What a pin starts, as far as the launch rules of DESIGN.md section 11
    /// go.
    enum class App
    {
        /// Nothing that can run in an instance: a pin with no program and no
        /// app behind it.
        None,
        /// Runs as it is.
        Program,
        /// The instance's own profile, and a folder.
        VsCode,
        /// The Unity Editor, for a project: Unity Hub's pin stands for it.
        Unity,
        /// Multivy's folder view, for File Explorer's pin.
        Folders,
        /// A Store or other packaged app, by its AppUserModelID: Windows
        /// activates it, and Multivy puts it in the instance as it starts.
        Packaged,
        /// A Chromium browser (Chrome, Edge, Brave, Vivaldi): a profile of
        /// the instance's own, or it would hand the start to the user's.
        Browser,
        /// Firefox: likewise, with -profile and -no-remote.
        Firefox,
    };

    App AppOf(Pin const& pin);

    /// A pin as the instance's taskbar shows it: Unity Hub's becomes Unity.
    Pin Normalized(Pin pin);

    /// Something started in an instance that is still open: reopened when
    /// the instance is started again (DESIGN.md section 7).
    struct Opened
    {
        /// The pin's name, and what it was opened with (a folder, a Unity
        /// project), if anything.
        std::wstring Pin;
        std::wstring Target;
        /// The process that was started, by id and start time. It gone while
        /// the instance runs means the user closed the app.
        uint32_t Process{ 0 };
        uint64_t Started{ 0 };
        /// Where its main window was in the view when the instance stopped:
        /// filling it, or at Place, from the view's top-left corner, in
        /// pixels. Put back when it opens again.
        bool Placed{ false };
        bool Fills{ false };
        Layout::Rect Place;
        /// The program that was started, by path: an app that hands over to
        /// a new process of its own (a restart, a second start passed to the
        /// first) is followed by it.
        std::wstring Program;

        bool operator==(Opened const&) const = default;
        Json::Value ToJson() const;
        static Opened FromJson(Json::Value const& value);
        /// The same app with the same target.
        bool SameAs(Opened const& other) const;
    };

    struct Instance
    {
        /// Short, stable and safe in a file or object name: "i1", "i2", ...
        std::wstring Id;
        std::wstring Name;
        /// "#RRGGBB", from Palette.
        std::wstring Color;
        /// The main folder - a Unity project, a repo - or empty.
        std::wstring Folder;
        std::vector<Pin> Taskbar;
        /// Its Unity bridge ports come from this (DESIGN.md section 13).
        int Slot{ 0 };
        /// What was open when it last ran.
        std::vector<Opened> Reopen;
        /// Paused: its windows hidden, its processes held to almost no
        /// processor time (until resumed, or the PC restarts).
        bool Paused{ false };
        /// Started again when Multivy starts after Windows restarted, if it
        /// was running when Windows shut down (the user's choice, per
        /// instance).
        bool RestartAfterReboot{ false };
        /// It was running when Windows shut down; cleared once Multivy has
        /// started again.
        bool WasRunning{ false };

        int EditorPort() const { return PortBase + 2 * Slot; }
        int RuntimePort() const { return PortBase + 1 + 2 * Slot; }

        /// The first instance's editor port (DESIGN.md section 13). A test
        /// run (MULTIVY_DATA) moves it to 48810, so its editors never meet
        /// the user's.
        static inline int PortBase = 47810;

        bool operator==(Instance const&) const = default;
        Json::Value ToJson() const;
        static Instance FromJson(Json::Value const& value);
    };

    /// The colours an instance can have, handed out in turn: the accent
    /// colours Windows offers, picked to tell apart in the nav and the flyout.
    std::vector<std::wstring> const& Palette();

    /// Why a name cannot be used, or nothing: empty once trimmed, longer than
    /// 40 characters, or the name of another instance (any case). except is
    /// the id of the instance being renamed.
    std::optional<std::wstring> NameProblem(std::vector<Instance> const& instances, std::wstring const& name,
                                            std::wstring const& except = {});

    /// Leading and trailing white space removed.
    std::wstring Trimmed(std::wstring const& text);

    /// All the instances, in the order the user made them. Loading is
    /// forgiving: a missing or broken file is an empty list, an entry without
    /// an id is dropped.
    struct InstanceList
    {
        std::vector<Instance> Items;

        static InstanceList Load(std::wstring const& path);
        bool Save(std::wstring const& path) const;

        Json::Value ToJson() const;
        static InstanceList FromJson(Json::Value const& value);

        Instance const* Find(std::wstring const& id) const;
        Instance* Find(std::wstring const& id);

        /// A new instance with the next id, the next colour and the lowest
        /// free slot, appended. The name is taken as given (trimmed): check
        /// it with NameProblem first.
        Instance& Add(std::wstring const& name, std::wstring const& folder, std::vector<Pin> taskbar);

        bool Remove(std::wstring const& id);
    };

    /// Keeps a newly started app in the instance's reopen list. An entry for
    /// the same app and target stays as it is while its process is alive (a
    /// second start handed on to the first); otherwise it takes the new
    /// process.
    void Remember(Instance& instance, Opened opened, std::function<bool(Opened const&)> const& alive);

    /// While the instance runs: drops the entries whose process is gone - the
    /// user closed the app. True when anything went.
    bool Forget(Instance& instance, std::function<bool(Opened const&)> const& alive);

    /// Where an app's main window goes when it opens again, in a view now at
    /// area: as it was in the view, kept inside it; nothing when its place
    /// wasn't kept.
    std::optional<Layout::Rect> RestoredFrame(Opened const& opened, Layout::Rect const& area);

    /// "Visual Studio Code (Ashen Souls), Unity (Ashen Souls)": what Start
    /// would reopen.
    std::wstring ReopenText(Instance const& instance);

    /// How a pin is started in an instance: the command line and the folder
    /// to start it in, by the rules of DESIGN.md section 11.
    struct Launch
    {
        std::wstring CommandLine;
        std::wstring WorkingDirectory;
        /// What it opens - the folder, the project - for the reopen list.
        std::wstring Target;
        /// A packaged app: activated by this id, not started by a command line.
        std::wstring AppUserModelId;
        /// A profile folder of the instance's own the app uses, which must
        /// exist before it starts (Firefox needs it to); empty for none.
        std::wstring Profile;
    };

    /// What the host knows that a launch may need.
    struct LaunchContext
    {
        /// Paths::DataDirectory().
        std::wstring DataDirectory;
        /// Multivy.exe, which is also the folder view (--folder).
        std::wstring Multivy;
        /// The Unity Editor for the project (Unity pins only).
        std::wstring UnityEditor;
        /// Where the folder view opens when the instance has no folder.
        std::wstring Home;
        /// The program is a console program: started in conhost.exe (this
        /// path), not handed to Windows Terminal, which runs outside the
        /// instance.
        bool Console{ false };
        std::wstring ConsoleHost;
        /// The program is an Electron app: a --user-data-dir of the
        /// instance's own, as VS Code gets.
        bool Electron{ false };
        /// Started again by Start, reopening what was open: a browser
        /// restores its last session.
        bool Reopening{ false };
    };

    /// Nothing for a pin that cannot run in an instance, or a Unity pin
    /// without a project and an editor. target: the folder VS Code or the
    /// folder view opens (the instance's when empty), or the Unity project.
    ///
    /// - VS Code gets the instance's own profile; otherwise it would hand the
    ///   window to the user's own VS Code.
    /// - The Unity Editor gets the instance's bridge ports (section 13), and
    ///   keeps its sound and frame rate: it is a working app here.
    /// - The folder view is Multivy.exe --folder.
    /// - Browsers and Electron apps get a profile of the instance's own:
    ///   instances\<id>\apps\<program>. Each is a single-instance app per
    ///   profile, so they run in the instance even while the user's own copy
    ///   runs.
    /// - Console programs run in conhost.exe: Windows 11 would hand their
    ///   window to Windows Terminal, outside the instance.
    std::optional<Launch> LaunchFor(Pin const& pin, Instance const& instance, LaunchContext const& context,
                                    std::wstring const& target = {});

    /// The user's own VS Code settings folder (settings.json,
    /// keybindings.json, snippets) for this Code.exe - Code\User or
    /// Code - Insiders\User under appData - or empty for another program.
    std::wstring VsCodeUserDirectory(std::wstring const& codeExe, std::wstring const& appData);

    /// The instance's own folder under the data directory, with no trailing
    /// backslash: instances\<id>.
    std::wstring InstanceDirectory(Instance const& instance, std::wstring const& dataDirectory);

    /// A command-line argument, quoted the way CommandLineToArgvW reads it
    /// back: only when it needs to be, with backslashes before quotes doubled.
    std::wstring QuoteArgument(std::wstring const& argument);
}
