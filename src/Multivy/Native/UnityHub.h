#pragma once

#include <string>
#include <vector>
#include "Unity/Hub.h"

/// Unity Hub's files on this PC (DESIGN.md section 11), read where Hub keeps
/// them: %APPDATA%\UnityHub.
namespace Multivy::Native::UnityHub
{
    /// Hub's project list, the latest first; empty without Hub.
    std::vector<Core::Unity::Project> Projects();

    /// A folder with ProjectSettings\ProjectVersion.txt: a Unity project.
    bool IsProject(std::wstring const& folder);

    /// The project's own title as Hub lists it, or its folder's name.
    std::wstring TitleOf(std::wstring const& folder);

    /// The editor a project needs: its version, and Unity.exe if that
    /// version is installed (empty if not).
    struct Editor
    {
        std::wstring Version;
        std::wstring Path;
    };
    Editor EditorFor(std::wstring const& project);

    /// Unity Hub.exe, or empty when Hub isn't installed.
    std::wstring HubExecutable();

    /// Whether Unity Hub is running (anywhere, for the user).
    bool HubRunning();
}
