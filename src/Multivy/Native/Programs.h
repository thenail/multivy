#pragma once

#include <map>
#include <string>
#include <vector>

/// What a program on disk is, as far as the launch rules care (DESIGN.md
/// section 11).
namespace Multivy::Native::Programs
{
    /// A console program (its PE header says so): Windows 11 hands its window
    /// to Windows Terminal unless it is started in conhost.exe.
    bool IsConsole(std::wstring const& path);

    /// An Electron app: resources\app.asar (or resources\app) and V8's
    /// snapshot beside the program.
    bool IsElectron(std::wstring const& path);

    /// A Unity player: UnityPlayer.dll, or the game's <name>_Data folder,
    /// beside the program.
    bool IsUnityPlayer(std::wstring const& path);

    /// The processes running from a package family ("Family" of
    /// Family!App): a packaged app already open.
    std::vector<unsigned long> ProcessesOfPackage(std::wstring const& family);

    /// conhost.exe in System32.
    std::wstring ConsoleHost();

    /// The process that started this one, or 0. With start times checked by
    /// the caller: ids are reused.
    unsigned long ParentOf(unsigned long processId);

    /// Every process's parent, from one snapshot: process id -> parent id.
    std::map<unsigned long, unsigned long> Parents();

    /// Hands a process's memory back to Windows (its working set emptied):
    /// what a paused instance's apps don't use comes back only when needed.
    void Trim(unsigned long processId);

    /// Whether the process has a package identity: a Store or other
    /// packaged app.
    bool IsPackaged(unsigned long processId);

    /// The apps in Start that are packaged (Store apps, and the user's own
    /// MSIX apps), by name and AppUserModelID, in name order.
    struct StoreApp
    {
        std::wstring Name;
        std::wstring AppUserModelId;
    };
    std::vector<StoreApp> StoreApps();
}
