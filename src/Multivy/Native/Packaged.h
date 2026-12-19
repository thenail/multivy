#pragma once

#include <string>
#include "Native/Launcher.h"

/// Store and other packaged apps in an instance (DESIGN.md section 11).
///
/// A packaged app can't be started like a program: Windows activates it, and
/// the process is the system's child, outside the instance's job. So Multivy
/// uses what Windows offers debuggers: with IPackageDebugSettings set for the
/// package, Windows starts the app suspended and runs a "debugger" command
/// first, with the process and thread. Multivy's own exe is that command
/// (--adopt): it puts the process in the instance's job, gives it a copy of
/// the job's handle, and resumes it. The setting is on only for the moment of
/// the start.
namespace Multivy::Native::Packaged
{
    /// "Microsoft.WindowsCalculator_8wekyb3d8bbwe!App" -> the package's full
    /// name as installed for the user, or empty.
    std::wstring FullNameOf(std::wstring const& appUserModelId);

    /// Starts the app in the instance. Blocking, a second or so; call it from
    /// a thread of its own. multivy: this exe, for the --adopt command.
    ///
    /// desktop: a desktop other than the user's to open it on - a test
    /// desktop (DESIGN.md section 12). Windows opens a packaged app on the
    /// user's desktop whoever asks; --adopt points it at this one before its
    /// first thread runs. A classic UWP app can't go there: it fails rather
    /// than start on the user's desktop.
    Launched Activate(std::wstring const& appUserModelId, std::wstring const& instanceId, std::wstring const& multivy,
                      std::wstring const& desktop = {});

    /// Multivy.exe --adopt=<instance> [--desktop=<name>] -p <pid> -tid
    /// <thread>: run by Windows for a packaged app Multivy is starting. The
    /// exit code is 0 when the app went into the instance; it is resumed
    /// either way - except when it was to go to a desktop and couldn't be
    /// pointed there: then it is ended, before it ever shows on the user's.
    int Adopt(std::wstring const& instanceId, std::wstring const& desktop = {});
}
