#pragma once

#include <string>

/// Multivy's folder view (DESIGN.md section 11): File Explorer for an
/// instance. explorer.exe opens folder windows in a shared process outside the
/// instance's job (spike 8), so the instance's File Explorer pin starts this
/// instead - Multivy.exe --folder=<path>, a small window of its own around
/// the shell's IExplorerBrowser, started in the job like any app. What it
/// opens (a double-click on a file) is its child, and so in the instance too.
namespace Multivy::FolderView
{
    /// The address box's control id: the host reads where the view has got
    /// to from it, for the reopen list.
    inline constexpr int AddressBoxId = 104;

    /// Runs the window until it is closed; the process's exit code.
    int Run(std::wstring const& folder);
}
