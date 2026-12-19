#pragma once

#include <string>

namespace Multivy::Native
{
    class Job;

    struct Launched
    {
        bool Ok{ false };
        DWORD ProcessId{ 0 };
        /// What went wrong, for the log and the user.
        std::wstring Error;
        /// The process, for waiting on (SYNCHRONIZE, PROCESS_QUERY_LIMITED_INFORMATION);
        /// the caller closes it.
        HANDLE Process{};
        /// Started, but outside the instance: a classic UWP app.
        bool Outside{ false };
    };

    /// Starts a program in an instance (DESIGN.md section 11): through WMI's
    /// Win32_Process.Create, suspended, then into the job, then resumed.
    ///
    /// WMI starts it from outside Multivy's process tree. That matters for
    /// the Store build: whatever a packaged process starts itself runs inside
    /// the package, with its AppData redirected and its life tied to the
    /// package's (spike 9, R4). The program gets the user's own environment,
    /// not Multivy's, and lands in the user's session without the foreground.
    ///
    /// Blocking - WMI takes a few hundred milliseconds - so call it from a
    /// thread of its own. It initialises COM there itself.
    Launched Launch(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const* job);

    inline Launched LaunchInJob(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const& job)
    {
        return Launch(commandLine, workingDirectory, &job);
    }

    /// The same on a desktop of Multivy's own - an instance's test desktop
    /// (DESIGN.md section 12): CreateProcess, as WMI can't (see Launch), with
    /// Multivy's environment.
    Launched LaunchOnDesktop(std::wstring const& commandLine, std::wstring const& workingDirectory, Job const& job,
                             std::wstring const& desktop);

    /// The same, outside any instance: Unity Hub, before an editor in an
    /// instance would start it inside (DESIGN.md section 19, R5).
    inline Launched LaunchOutside(std::wstring const& commandLine, std::wstring const& workingDirectory)
    {
        return Launch(commandLine, workingDirectory, nullptr);
    }
}
