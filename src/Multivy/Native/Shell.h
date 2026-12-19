#pragma once

#include <string>

/// Small reads against Windows and the package Multivy may run in.
namespace Multivy::Native::Shell
{
    /// This executable's full path.
    std::wstring ExecutablePath();

    /// True when running from an MSIX package - the Microsoft Store build -
    /// rather than from a plain folder.
    bool IsPackaged();

    /// Started by Windows at sign-in: the Run key's --background, or the
    /// package's startup task, which passes no arguments.
    bool StartedAtSignIn();

    /// Where trace.txt and the probes' reports go, with a trailing
    /// backslash: beside the exe, or - packaged, where the install folder is
    /// read-only, or under MULTIVY_DATA - in the data folder.
    std::wstring LogDirectory();

    /// This executable's version, as "0.1.0", from its own VERSIONINFO.
    std::wstring Version();

    /// "Test." when running on a throwaway data folder (MULTIVY_DATA), else
    /// empty: put before the names of the host's lock and the instances'
    /// jobs, so a test run never meets the user's own Multivy or instances.
    std::wstring Realm();

    /// The desktop this thread is on: "Default" for the user's own, the
    /// test harness's otherwise.
    std::wstring DesktopName();
}
