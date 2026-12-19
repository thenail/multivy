#pragma once

#include <string>

/// Giving the foreground back after a steal (DESIGN.md section 10).
namespace Multivy::Native::Foreground
{
    /// Registers F24 as a hotkey on this thread - the one GiveBack is called
    /// on. Pressing it makes this process the one that received the last
    /// input, which may set the foreground.
    void Prepare();
    void Release();

    /// Brings target to the foreground. Returns how ("attach", "hotkey",
    /// "switch"), or empty when nothing worked.
    std::wstring GiveBack(HWND target);
}
