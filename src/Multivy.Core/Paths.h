#pragma once

#include <string>

/// Where Multivy keeps its files (DESIGN.md section 15).
namespace Multivy::Core::Paths
{
    /// Installed from the Store, the package's own LocalState
    /// (%LOCALAPPDATA%\Packages\<family>\LocalState); empty when not
    /// packaged. Windows would redirect a package's writes to plain
    /// %LOCALAPPDATA% into LocalCache instead, so packaged, Multivy asks.
    std::wstring PackageLocalState();

    /// The folder MULTIVY_DATA names, for a test run that must not touch
    /// the real instances; empty otherwise.
    std::wstring DataOverride();

    /// settings.json, instances.json, instances\<id>\ and the logs:
    /// MULTIVY_DATA, else the package's LocalState, else
    /// %LOCALAPPDATA%\Multivy. No trailing backslash.
    std::wstring DataDirectory();
}
