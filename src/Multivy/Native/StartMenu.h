#pragma once

#include <string>
#include <windows.h>

/// An instance as an app of its own: a Start menu shortcut that opens it
/// (Multivy.exe --open=<id>), and its window as a taskbar button of its own,
/// pinnable, both under the instance's AppUserModelID.
namespace Multivy::Native::StartMenu
{
    /// The instance's AppUserModelID: "Multivy.Instance.<realm><id>".
    std::wstring AppId(std::wstring const& id);

    /// What opens the instance: the program, quoted, and --open=<id>.
    std::wstring OpenCommand(std::wstring const& id);

    /// Where the shortcuts go: Start's Programs\Multivy; a test run's in its
    /// data folder, never the user's Start menu.
    std::wstring Folder();

    /// The instance's shortcut, wherever it is in Folder(), or empty.
    std::wstring Find(std::wstring const& id);

    /// Puts the instance in the Start menu under its name (again, if it was).
    bool Add(std::wstring const& id, std::wstring const& name);

    /// Takes the instance out of the Start menu.
    void Remove(std::wstring const& id);

    /// The shortcut, if there is one, under the instance's new name.
    void Rename(std::wstring const& id, std::wstring const& name);

    /// The instance's window: its own taskbar button, which pinned opens the
    /// instance. Cleared again (window empty id) before the window goes.
    void SetWindow(HWND window, std::wstring const& id, std::wstring const& name);
}
