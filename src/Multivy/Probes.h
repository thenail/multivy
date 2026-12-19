#pragma once

#include <string>

/// Checks of what Multivy depends on (DESIGN.md section 19), run by hand.
/// Each writes a report to probe.txt in the log folder.
namespace Multivy::Probes
{
    /// R4: run from the packaged build (multivy-mcp.exe --probe-package).
    /// Starts apps three ways - plainly, with the desktop app breakaway
    /// policy, and through a helper started with it - and reports which of
    /// them ran inside the package and where their writes to %LOCALAPPDATA%
    /// went. Also checks a job object, a low-level mouse hook, and the F24
    /// hotkey the focus guard presses for itself.
    int RunPackageProbe();

    /// The other end: reports whether this process has package identity and
    /// writes a file to %LOCALAPPDATA%\Multivy.Probe\<label>.txt. With
    /// --then=<label2>, first starts another --probe-identity, plainly.
    int RunIdentityProbe(std::wstring const& label);

    /// --probe-activate=<AppUserModelID>: a packaged app started into a job
    /// through Native::Packaged; stays running (holding the job) until ended.
    int RunActivateProbe(std::wstring const& appUserModelId);

    /// Runs a command line plainly from this process and waits for it: a
    /// way to try, from inside the package, how something else starts apps.
    int RunCommandProbe(std::wstring const& command);
}
